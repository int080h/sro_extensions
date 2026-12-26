namespace SroExtCert.Monitoring;

internal enum EventSeverity { Information, Warning, Error }
internal sealed record RuntimeEvent(long Sequence, DateTimeOffset Time, EventSeverity Severity, string Kind, short? NodeId, string Message);
internal sealed record SessionObservation(Guid Id, string Address, short? NodeId, DateTimeOffset ConnectedAt);
internal sealed record StateObservation(int State, DateTimeOffset ReceivedAt, short? ReporterNodeId, Guid? SourceSession);
internal sealed record NodeObservation(short Id, StateObservation? Report, bool SourceConnected, bool DirectConnected, bool WasCertified, DateTimeOffset? LastCertified, DateTimeOffset? LastDisconnected);
internal sealed record MonitorSnapshot(bool Running, DateTimeOffset? StartedAt, string? ListenAddress, int? ListenPort,
    long ReceivedBytes, long SentBytes, long ApplicationMessages, long RejectedConnections,
    IReadOnlyList<SessionObservation> Sessions, IReadOnlyDictionary<short, NodeObservation> Nodes,
    IReadOnlyDictionary<int, StateObservation> Cords, IReadOnlyList<RuntimeEvent> Events)
{
    public IReadOnlyDictionary<short, MachineTelemetry> Machines { get; init; } = new Dictionary<short, MachineTelemetry>();
    public IReadOnlyDictionary<short, ProcessTelemetry> Processes { get; init; } = new Dictionary<short, ProcessTelemetry>();
    public static MonitorSnapshot Empty { get; } = new(false, null, null, null, 0, 0, 0, 0, [], new Dictionary<short, NodeObservation>(), new Dictionary<int, StateObservation>(), []);
}

internal sealed class RuntimeMonitor
{
    private readonly object _gate = new();
    private bool _running;
    private DateTimeOffset? _started;
    private string? _address;
    private int? _port;
    private short? _localRoot;
    private long _received, _sent, _messages, _rejected, _sequence;
    private readonly Dictionary<Guid, SessionObservation> _sessions = [];
    private readonly Dictionary<short, StateObservation> _nodes = [];
    private readonly Dictionary<short, MachineTelemetry> _machines = [];
    private readonly Dictionary<short, ProcessTelemetry> _processes = [];
    private readonly Dictionary<int, StateObservation> _cords = [];
    private readonly Dictionary<short, DateTimeOffset> _certificates = [], _disconnections = [];
    private readonly Queue<RuntimeEvent> _events = new();
    public void Started(short root, string address, int port)
    {
        lock (_gate)
        {
            _running = true; _started = DateTimeOffset.UtcNow; _address = address; _port = port; _localRoot=root;
            _received = _sent = _messages = _rejected = _sequence = 0;
            _processes.Clear(); _machines.Clear(); _sessions.Clear(); _nodes.Clear(); _cords.Clear(); _certificates.Clear(); _disconnections.Clear(); _events.Clear();
            _nodes[root] = new(5, _started.Value, null, null);
            Add(EventSeverity.Information, "Service", root, "Local Cert listener started.");
        }
    }
    public void Stopped()
    {
        lock (_gate) { _running = false; Add(EventSeverity.Information, "Service", null, "Local Cert listener stopped. Reports below are historical."); }
    }
    public void Opened(Guid session, string address)
    {
        lock (_gate) { _sessions[session] = new(session, address, null, DateTimeOffset.UtcNow); Add(EventSeverity.Information, "Connection", null, "Accepted direct connection from " + address + "."); }
    }
    public void Certified(Guid session, short node)
    {
        lock (_gate)
        {
            if (!_sessions.TryGetValue(session, out var peer)) return;
            _sessions[session] = peer with { NodeId = node }; _certificates[node] = DateTimeOffset.UtcNow;
            Add(EventSeverity.Information, "Certificate", node, "Issued certificate to node #" + node + ".");
        }
    }
    public void Closed(Guid session)
    {
        lock (_gate)
        {
            if (!_sessions.Remove(session, out var peer)) return;
            if (peer.NodeId.HasValue) _disconnections[peer.NodeId.Value] = DateTimeOffset.UtcNow;
            Add(peer.NodeId.HasValue ? EventSeverity.Warning : EventSeverity.Information, "Disconnect", peer.NodeId, "Direct connection closed" + (peer.NodeId.HasValue ? " for node #" + peer.NodeId : "."));
        }
    }
    public void Rejected(string reason)
    {
        lock (_gate) { _rejected++; Add(EventSeverity.Warning, "Rejected", null, reason); }
    }
    public void Issue(Guid session, string reason)
    {
        lock (_gate) { Add(EventSeverity.Warning, "Protocol", _sessions.GetValueOrDefault(session)?.NodeId, reason); }
    }
    public void Traffic(int received = 0, int sent = 0, int messages = 0)
    {
        lock (_gate) { _received += received; _sent += sent; _messages += messages; }
    }
    public void NodeReported(short node, int state, Guid session, short? reporter)
    {
        lock (_gate)
        {
            // The local listener is observed directly rather than through a remote report.
            if(node==_localRoot) return;
            var changed = !_nodes.TryGetValue(node, out var previous) || previous.State != state;
            _nodes[node] = new(state, DateTimeOffset.UtcNow, reporter, session);
            if (changed) Add(state is 6 or 7 or <0 or >8 ? EventSeverity.Warning : state == 8 ? EventSeverity.Error : EventSeverity.Information, "Node state", node, "Node #" + node + " reported " + StateNames.Node(state) + ".");
        }
    }
    public void CordReported(int cord, int state, Guid session, short? reporter)
    {
        lock (_gate)
        {
            var changed = !_cords.TryGetValue(cord, out var previous) || previous.State != state;
            _cords[cord] = new(state, DateTimeOffset.UtcNow, reporter, session);
            if (changed) Add(state >= 3 ? EventSeverity.Warning : EventSeverity.Information, "Connection state", null, "Connection #" + cord + " reported " + StateNames.Cord(state) + ".");
        }
    }
    public void MachineReported(MachineTelemetry sample)
    {
        lock (_gate)
        {
            var first = !_machines.ContainsKey(sample.NodeId);
            _machines[sample.NodeId] = sample with { Cores = Array.AsReadOnly(sample.Cores.ToArray()) };
            if (first) Add(EventSeverity.Information, "Machine statistics", sample.NodeId, "Receiving CPU, memory and per-core usage from MachineManager #" + sample.NodeId + ".");
        }
    }
    public void ProcessReported(ProcessTelemetry sample)
    {
        lock (_gate) _processes[sample.NodeId] = sample;
    }
    public void ShardSaved(short shard, string field)
    {
        lock (_gate) Add(EventSeverity.Information, "Saved", null, "Shard #" + shard + " " + field + " saved to JSON.");
    }
    public MonitorSnapshot Capture()
    {
        lock (_gate)
        {
            var observations = new Dictionary<short, NodeObservation>();
            foreach (var id in _nodes.Keys.Concat(_certificates.Keys).Distinct())
            {
                var state = _nodes.GetValueOrDefault(id);
                var sourceActive = state is not null && _running && (state.SourceSession is null || _sessions.ContainsKey(state.SourceSession.Value));
                observations[id] = new(id, state, sourceActive, _sessions.Values.Any(p => p.NodeId == id), _certificates.ContainsKey(id),
                    _certificates.TryGetValue(id, out var issued) ? issued : null, _disconnections.TryGetValue(id, out var closed) ? closed : null);
            }
            return new(_running, _started, _address, _port, _received, _sent, _messages, _rejected, _sessions.Values.ToArray(), observations,
                new Dictionary<int, StateObservation>(_cords), _events.ToArray()) { Machines = new Dictionary<short, MachineTelemetry>(_machines), Processes = new Dictionary<short, ProcessTelemetry>(_processes) };
        }
    }
    private void Add(EventSeverity severity, string kind, short? node, string message)
    {
        _events.Enqueue(new(++_sequence, DateTimeOffset.UtcNow, severity, kind, node, message));
        while (_events.Count > 1000) _events.Dequeue();
    }
}
internal static class StateNames
{
    public static string Node(int state) => state switch { 0 => "Blind", 1 => "Startup", 2 => "Loading", 3 => "Certifying", 4 => "Service pending", 5 => "Running", 6 => "Overloaded", 7 => "Exiting", 8 => "Exited", _ => "State " + state };
    public static string Cord(int state) => state switch { 0 => "Blind", 1 => "Establishing", 2 => "Stable", 3 => "Overloaded", 4 => "Sleeping", 5 => "Closing", _ => "State " + state };
}
