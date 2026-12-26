using SroExtCert.Domain;
using SroExtCert.Monitoring;
using SroExtCert.Protocol;
namespace SroExtCert.Runtime;

// Verified against the installed ISROR MachineManager and framework relay handlers.
internal sealed class MachineTelemetryProtocol(Topology topology, bool enabled)
{
    private int _token = 0x40000000;
    internal void Refresh(ConnectionSession session, HashSet<short> scope, DateTimeOffset now, RuntimeMonitor monitor)
    {
        if (!enabled || now < session.NextMachineQuery) return;
        session.NextMachineQuery = now.AddSeconds(5);
        foreach (var pending in session.MachineQueries.Where(p => now - p.Value.SentAt > TimeSpan.FromSeconds(10)).ToArray())
        {
            session.MachineQueries.Remove(pending.Key);
            monitor.Issue(session.Id, "Machine statistics request timed out for node #" + pending.Value.Node + ".");
        }
        foreach (var node in topology.Nodes.Values.Where(n => scope.Contains(n.Id) && topology.Modules[n.ModuleId].Name == "MachineManager"))
        {
            if (topology.NodeStates[node.Id] != 5 || session.MachineQueries.Values.Any(p => p.Node == node.Id) || session.MachineQueries.Count >= 32) continue;
            if (!topology.Configuration.ServerCords.Any(c => (c.OutletId == node.Id || c.InletId == node.Id) && topology.CordStates[c.Id] == 2)) continue;
            var token = _token = _token == int.MaxValue ? 0x40000000 : _token + 1;
            session.MachineQueries[token] = (node.Id, now);
            session.Channel.Send(new PayloadWriter().I32(token).I16(node.Id).U16(0x6304).Message(0x6008));
        }
    }
    internal void Receive(ConnectionSession session, PayloadReader input, RuntimeMonitor monitor)
    {
        var result = input.U8(); var token = input.I32(); var opcode = input.U16();
        if (!session.MachineQueries.Remove(token, out var pending)) return;
        if (result != 1 || opcode != 0xA304)
        {
            monitor.Issue(session.Id, "Machine statistics relay failed for node #" + pending.Node + "."); return;
        }
        try
        {
            if (input.U8() != 1) { monitor.Issue(session.Id, "Machine statistics unavailable for node #" + pending.Node + "."); return; }
            var cpu = PercentSample.Read(input); var memory = PercentSample.Read(input);
            var processors = input.U32();
            // Native sender reports the physical count but emits at most 32 per-core rows.
            if (processors > 4096) throw new InvalidDataException("Invalid processor count.");
            var cores = Enumerable.Range(0, (int)Math.Min(processors, 32)).Select(_ => PercentSample.Read(input)).ToArray();
            input.End();
            monitor.MachineReported(new(pending.Node, DateTimeOffset.UtcNow, session.Id, session.CertifiedNode, cpu, memory, processors, Array.AsReadOnly(cores)));
        }
        catch (InvalidDataException) { monitor.Issue(session.Id, "Invalid machine statistics reply for node #" + pending.Node + "."); }
    }
}
