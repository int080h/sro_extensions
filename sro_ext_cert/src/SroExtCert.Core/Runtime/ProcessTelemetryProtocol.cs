using System.Diagnostics;
using SroExtCert.Domain;
using SroExtCert.Monitoring;
using SroExtCert.Protocol;
namespace SroExtCert.Runtime;

// Read-only FRAMEWORKMSG_FACULTY_TEST, as used by SMC ServerControl.
internal sealed class ProcessTelemetryProtocol(Topology topology, bool enabled)
{
    private int _token = 0x20000000;
    internal void Refresh(ConnectionSession session, HashSet<short> scope, DateTimeOffset now)
    {
        if (!enabled || now < session.NextProcessQuery) return;
        session.NextProcessQuery = now.AddSeconds(5);
        foreach (var pending in session.ProcessQueries.Where(p => now - p.Value.SentAt > TimeSpan.FromSeconds(10)).ToArray()) session.ProcessQueries.Remove(pending.Key);
        foreach (var id in scope.Order())
        {
            if (session.ProcessQueries.Count >= 128) break;
            if (topology.NodeStates[id] is not (4 or 5) || topology.Modules[topology.Nodes[id].ModuleId].Name == "MachineManager" || session.ProcessQueries.Values.Any(p => p.Node == id)) continue;
            var token = _token = _token == 0x2fffffff ? 0x20000001 : _token + 1;
            session.ProcessQueries[token] = (id, now, Stopwatch.GetTimestamp());
            session.Channel.Send(new PayloadWriter().I32(token).I16(id).U16(0x6300).Message(0x6008));
        }
    }
    internal void Receive(ConnectionSession session, PayloadReader input, RuntimeMonitor monitor)
    {
        var result = input.U8(); var token = input.I32(); var opcode = input.U16();
        if (!session.ProcessQueries.Remove(token, out var pending)) return;
        if (result != 1 || opcode != 0xA300) return;
        try
        {
            if (input.U8() != 1) return;
            var overlap = input.U32(); var users = input.I32(); input.End();
            if (users < -1) throw new InvalidDataException("Invalid process user count.");
            monitor.ProcessReported(new(pending.Node, DateTimeOffset.UtcNow, session.Id, session.CertifiedNode,
                Stopwatch.GetElapsedTime(pending.Ticks).TotalMilliseconds, overlap, users));
        }
        catch (InvalidDataException) { monitor.Issue(session.Id, "Invalid native process probe reply for node #" + pending.Node + "."); }
    }
}
