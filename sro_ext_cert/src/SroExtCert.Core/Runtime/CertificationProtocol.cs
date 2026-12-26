using Microsoft.Extensions.Logging;
using SroExtCert.Domain;
using SroExtCert.Protocol;
using SroExtCert.Monitoring;
namespace SroExtCert.Runtime;

internal sealed class CertificationProtocol(Topology topology, CertificateEncoder certificates, ILogger<CertificationProtocol> logger, RuntimeMonitor? monitor = null)
{
    private readonly MachineTelemetryProtocol _machineTelemetry = new(topology, certificates.SupportsMachineTelemetry);
    private readonly ProcessTelemetryProtocol _processTelemetry = new(topology, certificates.SupportsMachineTelemetry);
    public RuntimeMonitor Monitor { get; } = monitor ?? new();
    public short RootId => topology.Root.Id;
    public bool Accept(ConnectionSession session) => topology.Permits(session.Remote.Address);

    public void Process(ConnectionSession session, WireMessage message) => Dispatch(session, message, -1, false);
    private void Dispatch(ConnectionSession session, WireMessage message, int relayId, bool nested)
    {
        if (session.CertifiedNode is null && message.Opcode is not (0x2001 or 0x2002 or 0x6003))
            throw new InvalidDataException("Uncertified session request.");
        var input = message.Open();
        switch (message.Opcode)
        {
            case 0x2001:
                _ = input.Text(); _ = input.U8(); input.End();
                session.Channel.Trusted = true;
                session.Channel.Send(new PayloadWriter().Text("Certification").U8(0).Message(0x2001));
                break;
            case 0x6003:
                var module = input.Text(); var address = input.Text();
                var port = module is "AgentServer" or "GameServer" or "SR_GameServer" ? input.U16() : (ushort)0;
                input.End();
                var recipient = topology.MatchCertificate(module, address, port);
                if (recipient is null)
                {
                    Monitor.Issue(session.Id, "Certificate request did not match a configured node. Check module name, machine address, listener port, and parent certifier.");
                    throw new InvalidDataException("No eligible server matches the certificate request.");
                }
                session.CertifiedNode = recipient.Id;
                Monitor.Certified(session.Id, recipient.Id);
                session.Channel.Send(certificates.Encode(topology, recipient));
                session.NextStatusQuery = DateTimeOffset.UtcNow.AddMilliseconds(500);
                logger.LogInformation("Certified node {Node} ({Module}) for connection {Connection}", recipient.Id, module, session.Id);
                break;
            case 0x6008:
                if (nested) throw new InvalidDataException("Nested relay is unsupported.");
                var route = input.I32(); var target = input.I16(); var opcode = input.U16();
                if (target != topology.Root.Id) throw new InvalidDataException("Relay is not addressed to this Cert.");
                Dispatch(session, new WireMessage(opcode, input.Bytes(input.Remaining), message.Encrypted, message.Massive), route, true);
                break;
            case 0x6310:
                var shard = input.I16(); var field = input.U8();
                var changed = false;
                var reply = new PayloadWriter();
                if (field == 0)
                {
                    var value = input.Text(); input.End();
                    changed = topology.RenameShard(shard, value);
                    if (changed) reply.U8(1).I16(shard).U8(field).Text(value);
                }
                else if (field == 1)
                {
                    var value = input.I16(); input.End();
                    changed = topology.ResizeShard(shard, value);
                    if (changed) reply.U8(1).I16(shard).U8(field).I16(value);
                }
                if (!changed) reply.U8(2);
                session.Channel.Send(new PayloadWriter().U8(1).I32(relayId).U16(0xA310).Bytes(reply.ToArray()).Message(0xA008));
                if (changed) { Monitor.ShardSaved(shard, field == 0 ? "name" : "capacity"); logger.LogInformation("Saved shard {Shard} field {Field} to local JSON", shard, field); }
                break;
            case 0x2005:
                UpdateStates(input, session);
                break;
            case 0xA008:
                _processTelemetry.Receive(session, message.Open(), Monitor);
                _machineTelemetry.Receive(session, input, Monitor);
                break;
            case 0x6005:
                session.Channel.Send(QueryStates(input));
                break;
                // Keepalive and unhandled extensions retain the existing ignore behavior.
        }
    }
    // Called under the transport's dispatch lock, like all channel operations.
    // Native GlobalManager OnFRAMEWORKMSG_NOTIFY_REQ answers 0x6005 with 0x2005.
    internal void RefreshStatus(ConnectionSession session, DateTimeOffset now)
    {
        if (session.CertifiedNode is not short manager || !session.Channel.Established || now < session.NextStatusQuery) return;
        if (topology.Modules[topology.Nodes[manager].ModuleId].Name != "GlobalManager") return;
        session.NextStatusQuery = now.AddSeconds(1);
        var scope = new HashSet<short> { manager };
        bool added;
        do
        {
            added = false;
            foreach (var node in topology.Nodes.Values)
                if (node.CertifierId is short parent && scope.Contains(parent)) added |= scope.Add(node.Id);
        } while (added);
        var request = new PayloadWriter().U8(3).U8(0);
        foreach (var id in scope.Order()) request.U8(1).I16(id);
        request.U8(2).U8(0);
        foreach (var cord in topology.Configuration.ServerCords.Where(c =>
                     (scope.Contains(c.OutletId) && scope.Contains(c.InletId)) ||
                     (c.OutletId == manager && c.InletId == topology.Root.Id) ||
                     (c.InletId == manager && c.OutletId == topology.Root.Id)).OrderBy(c => c.Id))
            request.U8(1).I32(cord.Id);
        request.U8(2);
        session.Channel.Send(request.Message(0x6005, massive: true));
        _machineTelemetry.Refresh(session, scope, now, Monitor);
        _processTelemetry.Refresh(session, scope, now);
    }
    private void UpdateStates(PayloadReader input, ConnectionSession session)
    {
        var flags = input.U8();
        if (flags > 3) throw new InvalidDataException("Unknown status flags.");
        var nodes = new List<(short Id, int State)>();
        var cords = new List<(int Id, int State)>();
        if ((flags & 1) != 0) ReadRows(input, () => nodes.Add((input.I16(), input.I32())));
        if ((flags & 2) != 0) ReadRows(input, () => cords.Add((input.I32(), input.I32())));
        input.End();
        foreach (var item in nodes) if (topology.NodeStates.ContainsKey(item.Id)) { topology.NodeStates[item.Id] = item.State; Monitor.NodeReported(item.Id, item.State, session.Id, session.CertifiedNode); }
        foreach (var item in cords) if (topology.CordStates.ContainsKey(item.Id)) { topology.CordStates[item.Id] = item.State; Monitor.CordReported(item.Id, item.State, session.Id, session.CertifiedNode); }
    }
    private WireMessage QueryStates(PayloadReader input)
    {
        var flags = input.U8();
        if (flags > 3) throw new InvalidDataException("Unknown status flags.");
        var output = new PayloadWriter().U8(flags);
        if ((flags & 1) != 0)
        {
            output.U8(0);
            ReadRows(input, () => { var id = input.I16(); if (topology.NodeStates.TryGetValue(id, out var state)) output.U8(1).I16(id).I32(state); });
            output.U8(2);
        }
        if ((flags & 2) != 0)
        {
            output.U8(0);
            ReadRows(input, () => { var id = input.I32(); if (topology.CordStates.TryGetValue(id, out var state)) output.U8(1).I32(id).I32(state); });
            output.U8(2);
        }
        input.End();
        return output.Message(0x2005, massive: true);
    }
    private static void ReadRows(PayloadReader input, Action row)
    {
        if (input.U8() != 0) throw new InvalidDataException("Expected status section.");
        byte marker;
        while ((marker = input.U8()) == 1) row();
        if (marker != 2) throw new InvalidDataException("Invalid status terminator.");
    }
}
