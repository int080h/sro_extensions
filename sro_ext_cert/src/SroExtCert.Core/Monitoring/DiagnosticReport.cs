using System.Text.Json;
using System.Text.Json.Nodes;
using SroExtCert.Configuration;
namespace SroExtCert.Monitoring;

internal static class DiagnosticReport
{
    public static JsonNode Create(CertificationDocument document, MonitorSnapshot snapshot, IReadOnlyList<TrafficPoint> history)
    {
        var diagram = TopologyProjection.Create(document, snapshot);
        // Deliberately project diagnostic records; never serialize the configuration document.
        return JsonSerializer.SerializeToNode(new
        {
            FormatVersion = 2,
            CreatedUtc = DateTimeOffset.UtcNow,
            Live = snapshot.Running,
            Scope = "Observed by this local Cert only. TCP reachability is not application health. Player counts are not reported to Cert.",
            Listener = new { snapshot.ListenAddress, snapshot.ListenPort, snapshot.StartedAt },
            Counters = new { snapshot.ReceivedBytes, snapshot.SentBytes, snapshot.ApplicationMessages, snapshot.RejectedConnections, DirectSessions = snapshot.Sessions.Count },
            Nodes = diagram.Nodes,
            Connections = diagram.Edges,
            Sessions = snapshot.Sessions,
            Machines = snapshot.Machines.Values,
            Processes = snapshot.Processes.Values,
            Events = snapshot.Events,
            Traffic = history
        }, new JsonSerializerOptions { WriteIndented = true, PropertyNamingPolicy = JsonNamingPolicy.CamelCase })!;
    }
}
