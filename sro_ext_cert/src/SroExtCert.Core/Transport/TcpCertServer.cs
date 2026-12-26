using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using Microsoft.Extensions.Logging;
using SroExtCert.Runtime;
namespace SroExtCert.Transport;

internal sealed class TcpCertServer(ILogger<TcpCertServer> logger) : IDisposable
{
    private TcpListener? _listener;
    private readonly object _dispatch = new();
    private readonly ConcurrentDictionary<Guid, Task> _sessions = new();
    public int Port => ((IPEndPoint)_listener!.LocalEndpoint).Port;
    public void Start(string address, int port) { _listener = new TcpListener(IPAddress.Parse(address), port); _listener.Start(128); }

    public async Task RunAsync(CertificationProtocol protocol, int limit, TimeSpan timeout, CancellationToken stop)
    {
        var endpoint = (IPEndPoint)_listener!.LocalEndpoint;
        protocol.Monitor.Started(protocol.RootId, endpoint.Address.ToString(), endpoint.Port);
        try
        {
            while (!stop.IsCancellationRequested)
            {
                var client = await _listener!.AcceptTcpClientAsync(stop);
                if (_sessions.Count >= limit) { protocol.Monitor.Rejected("Direct connection limit reached."); client.Dispose(); continue; }
                var id = Guid.NewGuid();
                var done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
                _sessions[id] = done.Task;
                _ = HandleAsync(id, client, done);
            }
        }
        catch (OperationCanceledException) when (stop.IsCancellationRequested) { }
        finally { _listener!.Stop(); await Task.WhenAll(_sessions.Values); protocol.Monitor.Stopped(); }

        async Task HandleAsync(Guid id, TcpClient client, TaskCompletionSource done)
        {
            try { await ServeAsync(client, protocol, timeout, stop); }
            catch (Exception ex) { logger.LogDebug("Session closed: {ErrorType}", ex.GetType().Name); }
            finally { client.Dispose(); done.TrySetResult(); _sessions.TryRemove(id, out _); }
        }
    }
    private async Task ServeAsync(TcpClient client, CertificationProtocol protocol, TimeSpan timeout, CancellationToken stop)
    {
        client.NoDelay = true;
        var session = new ConnectionSession((IPEndPoint)client.Client.RemoteEndPoint!);
        if (!protocol.Accept(session)) { protocol.Monitor.Rejected("Source address is not a configured server machine: " + session.Remote.Address); logger.LogWarning("Rejected source address {Address}", session.Remote.Address); return; }
        protocol.Monitor.Opened(session.Id, session.Remote.Address.ToString());
        using var lifetime = CancellationTokenSource.CreateLinkedTokenSource(stop);
        var writes = new ConcurrentQueue<byte[]>();
        var queued = 0;
        var stream = client.GetStream();
        var deadline = DateTime.UtcNow + timeout;
        logger.LogInformation("Connected {Connection} from {Address}", session.Id, session.Remote.Address);
        var read = ReadAsync(); var send = SendAsync();
        try { await Task.WhenAny(read, send); }
        finally
        {
            lifetime.Cancel();
            try { await Task.WhenAll(read, send); }
            catch (Exception ex) when (ex is OperationCanceledException or IOException or SocketException or InvalidDataException)
            { if (ex is InvalidDataException) protocol.Monitor.Issue(session.Id, "Invalid protocol frame or request was rejected."); logger.LogDebug("Connection {Connection} ended: {ErrorType}", session.Id, ex.GetType().Name); }
            protocol.Monitor.Closed(session.Id);
            logger.LogInformation("Disconnected {Connection}", session.Id);
        }
        async Task ReadAsync()
        {
            var buffer = new byte[8192];
            while (!lifetime.IsCancellationRequested)
            {
                var count = await stream.ReadAsync(buffer, lifetime.Token);
                if (count == 0) return;
                protocol.Monitor.Traffic(received: count);
                lock (_dispatch)
                {
                    var messages = session.Channel.Receive(buffer.AsSpan(0, count));
                    protocol.Monitor.Traffic(messages: messages.Count);
                    foreach (var message in messages) protocol.Process(session, message);
                    Drain();
                }
            }
        }
        void Drain()
        {
            foreach (var bytes in session.Channel.Drain())
            {
                if (Interlocked.Add(ref queued, bytes.Length) > 4 * 1024 * 1024) throw new IOException("Send queue exceeded.");
                writes.Enqueue(bytes);
            }
        }
        async Task SendAsync()
        {
            using var tick = new PeriodicTimer(TimeSpan.FromMilliseconds(5));
            while (await tick.WaitForNextTickAsync(lifetime.Token))
            {
                lock (_dispatch)
                {
                    if (session.CertifiedNode is null && DateTime.UtcNow > deadline) { protocol.Monitor.Issue(session.Id, "Direct connection timed out before certification."); return; }
                    protocol.RefreshStatus(session, DateTimeOffset.UtcNow);
                    Drain();
                }
                while (writes.TryDequeue(out var bytes))
                {
                    using var writeTimeout = CancellationTokenSource.CreateLinkedTokenSource(lifetime.Token);
                    writeTimeout.CancelAfter(TimeSpan.FromSeconds(15));
                    await stream.WriteAsync(bytes, writeTimeout.Token);
                    protocol.Monitor.Traffic(sent: bytes.Length);
                    Interlocked.Add(ref queued, -bytes.Length);
                }
            }
        }
    }
    public void Dispose() => _listener?.Stop();
}
