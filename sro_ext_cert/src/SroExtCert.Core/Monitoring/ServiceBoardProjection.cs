using SroExtCert.Configuration;
namespace SroExtCert.Monitoring;

internal enum ServicePanelKind { Infrastructure, Common, Shard, Machine }
internal sealed record ServicePanel(string Key, ServicePanelKind Kind, byte? Division, string Title, IReadOnlyList<string> Metrics,
    IReadOnlyList<string> Footer, IReadOnlyList<short> NodeIds, double X, double Y, double Width, double Height);
internal sealed record DivisionHeading(byte Id, string Name, double X, double Y, double Width = 0, double Height = 0);
internal static class ServiceBoardGeometry
{
    internal const double PanelGap = 20;
    internal static double CardHeight(string module) => module == "MachineManager" ? 72 : 88;
    internal static double RowPitch(string module) => CardHeight(module) + 16;
}
internal static class ServiceBoardProjection
{
    public static bool Fresh(MonitorSnapshot snapshot, Guid session, DateTimeOffset time) => snapshot.Running && snapshot.Sessions.Any(s => s.Id == session) && DateTimeOffset.UtcNow - time < TimeSpan.FromSeconds(15);
    public static DiagramModel Create(CertificationDocument document, MonitorSnapshot snapshot)
    {
        var seed = TopologyProjection.Create(document, snapshot);
        var bodies = document.ServerBodies.ToDictionary(n => n.Id);
        var farms = document.Farms.ToDictionary(f => f.Id); var shards = document.Shards.ToDictionary(s => s.Id);
        byte? Division(DiagramNode node) => node.Shard is short shard ? farms[shards[shard].FarmId].DivisionId : node.Farm is byte farm ? farms[farm].DivisionId : node.Division;
        var nodes = seed.Nodes.ToDictionary(n => n.Id);
        foreach (var node in seed.Nodes)
        {
            var cords = seed.Edges.Where(e => !e.Certifier && (e.From == node.Id || e.To == node.Id)).ToArray();
            var probe = snapshot.Processes.GetValueOrDefault(node.Id);
            var live = probe is not null && Fresh(snapshot, probe.SourceSession, probe.ReceivedAt);
            nodes[node.Id] = node with { ConnectionSummary = "Cords: " + cords.Count(c => c.Health == HealthKind.Running) + " / " + cords.Length + " stable",
                ProbeSummary = node.Module == "Certification" ? "Local certification listener" : live ? "RTT " + probe!.RoundTripMilliseconds.ToString("0") + " ms · jobs " + probe.OverlapJobs + (probe.ReportedUserCount >= 0 ? " · " + (node.Module == "GatewayServer" ? "wait " : "users ") + probe.ReportedUserCount : "") : "RTT: not reported" };
        }
        var panels = new List<ServicePanel>(); var headings = new List<DivisionHeading>();
        const double panelWidth = 248, step = 272;
        ServicePanel Add(string key, ServicePanelKind kind, byte? division, string title, IEnumerable<DiagramNode> members, IEnumerable<string> metrics, IEnumerable<string>? footer, double x, double y)
        {
            var items = members.OrderBy(n => n.Id).ToArray(); var labels = metrics.ToArray(); var tail = footer?.ToArray() ?? [];
            var header = 38 + labels.Length * 16;
            var rowsHeight = 0d;
            foreach (var item in items)
            {
                nodes[item.Id] = nodes[item.Id] with { X = x + 32, Y = y + header + rowsHeight };
                rowsHeight += ServiceBoardGeometry.RowPitch(item.Module);
            }
            var height = header + rowsHeight + tail.Length * 15 + 18;
            var panel = new ServicePanel(key, kind, division, title, labels, tail, items.Select(n => n.Id).ToArray(), x, y, panelWidth, Math.Max(130, height)); panels.Add(panel); return panel;
        }
        var infrastructure = seed.Nodes.Where(n => Division(n) is null).ToArray();
        if (infrastructure.Length > 0) Add("global", ServicePanelKind.Infrastructure, null, "Certification / infrastructure", infrastructure, [infrastructure.Length + " server(s)"], null, 24, 54);
        var startX = infrastructure.Length > 0 ? 24 + step : 24;
        var nextY = 54d;
        foreach (var division in document.Divisions.OrderBy(d => d.Id))
        {
            headings.Add(new(division.Id, division.Name, startX, nextY - 30));
            var members = seed.Nodes.Where(n => Division(n) == division.Id).ToArray();
            var x = startX; var row = new List<ServicePanel>();
            var common = members.Where(n => n.Shard is null && n.Module != "MachineManager").ToArray();
            var commonProbes = common.Select(n => snapshot.Processes.GetValueOrDefault(n.Id)).Where(p => p is not null && Fresh(snapshot, p.SourceSession, p.ReceivedAt)).ToArray();
            row.Add(Add("common:" + division.Id, ServicePanelKind.Common, division.Id, "Common · " + division.Name, common,
                ["Division #" + division.Id + " · " + common.Count(n => n.Health == HealthKind.Running) + " / " + common.Length + " running", "RTT max: " + (commonProbes.Length == 0 ? "not reported" : commonProbes.Max(p => p!.RoundTripMilliseconds).ToString("0") + " ms")], null, x, nextY)); x += step;
            foreach (var shard in document.Shards.Where(s => farms[s.FarmId].DivisionId == division.Id).OrderBy(s => s.Id))
            {
                var shardMembers = members.Where(n => n.Shard == shard.Id).ToArray();
                row.Add(Add("shard:" + shard.Id, ServicePanelKind.Shard, division.Id, "Shard #" + shard.Id + " · " + shard.Name, shardMembers,
                    ["Farm #" + shard.FarmId + " · " + shard.MaxUser + " player slots", "Service type: not reported", "Shard users / wait users: not collected", "Servers: " + shardMembers.Count(n => n.Health == HealthKind.Running) + " / " + shardMembers.Length + " running"], null, x, nextY)); x += step;
            }
            foreach (var machine in document.ServerMachines.Where(m => members.Any(n => bodies[n.Id].MachineId == m.Id)).OrderBy(m => m.Id))
            {
                var managers = members.Where(n => n.Module == "MachineManager" && bodies[n.Id].MachineId == machine.Id).ToArray();
                var sample = managers.Select(n => snapshot.Machines.GetValueOrDefault(n.Id)).FirstOrDefault(s => s is not null);
                var fresh = sample is not null && Fresh(snapshot, sample.SourceSession, sample.ReceivedAt);
                string Value(int? value) => value is null or < 0 ? "-" : value + "%";
                var metrics = sample is null ? new[] { "Host CPU / RAM: not reported", "Processes: " + members.Count(n => bodies[n.Id].MachineId == machine.Id) } : new[] { (fresh ? "Live" : "Stale / historical") + " · " + Math.Max(0, (DateTimeOffset.UtcNow - sample.ReceivedAt).TotalSeconds).ToString("0.0") + "s ago", "Host CPU " + Value(sample.Cpu.Current) + " · RAM " + Value(sample.Memory.Current), "Logical processors: " + sample.ProcessorCount };
                var cores = sample?.Cores.Select((c, i) => "CPU " + i.ToString("00") + "   " + Value(c.Current) + "   (" + Value(c.Minimum) + " / " + Value(c.Maximum) + " / " + Value(c.Mean) + ")").ToArray();
                row.Add(Add("machine:" + division.Id + ":" + machine.Id, ServicePanelKind.Machine, division.Id, "Machine #" + machine.Id + " · " + machine.Name, managers, metrics, cores, x, nextY)); x += step;
            }
            nextY += row.Select(p => p.Height).DefaultIfEmpty(130).Max() + 64;
        }
        return seed with { Nodes = seed.Nodes.Select(n => nodes[n.Id]).ToArray(), Width = panels.Select(p => p.X + p.Width + 24).DefaultIfEmpty(600).Max(), Height = panels.Select(p => p.Y + p.Height + 24).DefaultIfEmpty(300).Max(), Panels = panels, Divisions = headings };
    }
}
