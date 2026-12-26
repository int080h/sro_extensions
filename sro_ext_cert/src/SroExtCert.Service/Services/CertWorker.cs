using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using SroExtCert.Configuration;
using SroExtCert.Domain;
using SroExtCert.Runtime;
using SroExtCert.Transport;
namespace SroExtCert.Services;

internal sealed class CertWorker(Topology topology, TcpCertServer server, CertificationProtocol protocol, ServiceOptions options, ILogger<CertWorker> logger) : BackgroundService
{
    public override async Task StartAsync(CancellationToken cancellationToken)
    {
        var address = options.ListenAddress ?? topology.Machines[topology.Root.MachineId].PublicIp;
        server.Start(address, options.ListenPort ?? topology.Root.ListenerPort);
        logger.LogInformation("sro_ext_cert listening on {Address}:{Port}; protocol {Protocol}; local JSON", address, server.Port, options.Protocol);
        await base.StartAsync(cancellationToken);
    }
    protected override Task ExecuteAsync(CancellationToken stoppingToken) => server.RunAsync(protocol, options.MaxConnections, TimeSpan.FromSeconds(options.HandshakeTimeoutSeconds), stoppingToken);
}
