using SroExtCert.Configuration;
namespace SroExtCert.Monitoring;

internal enum HealthKind { Unknown, Progress, Running, Warning, Error, Historical }
internal sealed record DiagramNode(short Id, string Module, string Machine, string PublicIp, string PrivateIp, short Port, short? Parent,
    byte? Division, byte? Farm, short? Shard, int Depth, double X, double Y, string Status, HealthKind Health, string Evidence,
    DateTimeOffset? ReportedAt, short? Reporter)
{
    public string Ownership { get; init; } = "Shared services";
    public string ConnectionSummary { get; init; } = "";
    public string ProbeSummary { get; init; } = "";
}
internal sealed record DiagramGroup(short ShardId, string Name, int Capacity, IReadOnlyList<short> NodeIds);
internal sealed record DiagramEdge(int? CordId, short From, short To, bool Certifier, string Status, HealthKind Health, byte? BindType);
internal sealed record DiagramModel(IReadOnlyList<DiagramNode> Nodes, IReadOnlyList<DiagramEdge> Edges, double Width, double Height)
{
    public IReadOnlyList<DiagramGroup> Groups { get; init; } = [];
    public IReadOnlyList<ServicePanel> Panels { get; init; } = [];
    public IReadOnlyList<DivisionHeading> Divisions { get; init; } = [];
}
internal static class TopologyProjection
{
    public static DiagramModel Create(CertificationDocument document, MonitorSnapshot snapshot)
    {
        var modules = document.Modules.ToDictionary(p => p.Id, p => p.Name);
        var machines = document.ServerMachines.ToDictionary(p => p.Id);
        var shards = document.Shards.ToDictionary(p => p.Id);
        var settings = document.ServerBodies.ToDictionary(p => p.Id);
        int Depth(short id) => settings[id].CertifierId is short parent ? Depth(parent) + 1 : 0;
        var levels = settings.Values.GroupBy(p => Depth(p.Id)).OrderBy(p => p.Key).ToArray();
        double LevelHeight(IEnumerable<SroExtCert.Domain.NodeSettings> items) => items.Count() * 94 + items.Where(n => n.ShardId.HasValue).Select(n => n.ShardId).Distinct().Count() * 56 + 72;
        var height = Math.Max(250, levels.Select(LevelHeight).DefaultIfEmpty(250).Max());
        var nodes = new List<DiagramNode>();
        foreach (var level in levels)
        {
            var ordered = level.OrderBy(p => p.ShardId ?? -1).ThenBy(p => p.Id).ToArray();
            var cursor = (height - LevelHeight(ordered)) / 2 + 48;
            for (var row = 0; row < ordered.Length; row++)
            {
                var node = ordered[row]; var machine = machines[node.MachineId];
                if (node.ShardId.HasValue && (row == 0 || node.ShardId != ordered[row - 1].ShardId)) cursor += 40;
                var observation = snapshot.Nodes.GetValueOrDefault(node.Id);
                var (status, health, evidence) = Describe(snapshot, observation);
                nodes.Add(new(node.Id, modules[node.ModuleId], machine.Name, machine.PublicIp, machine.PrivateIp, node.ListenerPort, node.CertifierId,
                    node.DivisionId, node.FarmId, node.ShardId, level.Key, 32 + level.Key * 246, cursor,
                    status, health, evidence, observation?.Report?.ReceivedAt, observation?.Report?.ReporterNodeId)
                { Ownership = node.ShardId is short shardId ? "Shard #" + shardId + " · " + shards[shardId].Name : node.FarmId is byte farmId ? "Shared farm #" + farmId : "Shared services" });
                cursor += 94;
                if (node.ShardId.HasValue && (row == ordered.Length - 1 || node.ShardId != ordered[row + 1].ShardId)) cursor += 16;
            }
        }
        var edges = new List<DiagramEdge>();
        foreach (var node in nodes.Where(p => p.Parent.HasValue))
        {
            var direct = snapshot.Running && snapshot.Nodes.GetValueOrDefault(node.Id)?.DirectConnected == true;
            edges.Add(new(null, node.Parent!.Value, node.Id, true, direct ? "Direct Cert session" : "Configured certifier", direct ? HealthKind.Running : HealthKind.Unknown, null));
        }
        foreach (var cord in document.ServerCords)
        {
            var report = snapshot.Cords.GetValueOrDefault(cord.Id);
            var active = report is not null && snapshot.Running && DateTimeOffset.UtcNow - report.ReceivedAt < TimeSpan.FromSeconds(5) && (report.SourceSession is null || snapshot.Sessions.Any(p => p.Id == report.SourceSession));
            edges.Add(new(cord.Id, cord.OutletId, cord.InletId, false, report is null ? "No connection report" : StateNames.Cord(report.State) + (active ? "" : " (historical)"),
                !active ? HealthKind.Unknown : report!.State switch { 2=>HealthKind.Running,3 or 4 or 5=>HealthKind.Warning,1=>HealthKind.Progress,_=>HealthKind.Unknown }, cord.BindType));
        }
        return new(nodes, edges, levels.Length * 246 + 64, height)
        {
            Groups = shards.Values.Select(s => new DiagramGroup(s.Id, s.Name, s.MaxUser, nodes.Where(n => n.Shard == s.Id).Select(n => n.Id).ToArray())).ToArray()
        };
    }
    private static (string, HealthKind, string) Describe(MonitorSnapshot snapshot, NodeObservation? observation)
    {
        if (!snapshot.Running)
            return observation?.Report is { } previous ? ("Last: " + StateNames.Node(previous.State), HealthKind.Historical, "Historical report from the previous session. The local Cert is stopped.")
                : ("Not observed", HealthKind.Unknown, "Configuration view. Start this Cert to collect live observations.");
        if (observation?.Report is { } report)
        {
            if (!observation.SourceConnected || (report.SourceSession is not null && DateTimeOffset.UtcNow - report.ReceivedAt > TimeSpan.FromSeconds(5))) return (StateNames.Node(report.State) + " · stale", HealthKind.Historical, "The reporting connection closed or its snapshot is overdue. Current node health is unknown.");
            return (StateNames.Node(report.State), report.State switch { 5 => HealthKind.Running, 6 or 7 => HealthKind.Warning, 8 => HealthKind.Error, 1 or 2 or 3 or 4=>HealthKind.Progress, _=>HealthKind.Unknown },
                report.SourceSession is null ? "State of this local Cert instance." : "Reported through " + (report.ReporterNodeId.HasValue ? "node #" + report.ReporterNodeId : "a connected manager") + ".");
        }
        if (observation?.DirectConnected == true) return ("Certified", HealthKind.Progress, "A direct Cert connection exists. No operational state has been reported.");
        if (observation?.WasCertified == true) return ("Disconnected", HealthKind.Error, "The direct Cert connection closed. This does not prove that the server process exited.");
        return ("No report", HealthKind.Unknown, "No state has reached Cert for this node. Unknown is not the same as offline.");
    }
    public static string StartupOrder(DiagramModel diagram) => string.Join(Environment.NewLine, diagram.Nodes.OrderBy(p => p.Depth).ThenBy(p => p.Id).Select(p => "#" + p.Id + " " + p.Module + " · " + p.PublicIp + ":" + p.Port + (p.Parent.HasValue ? " · certifier #" + p.Parent : "")));
}
