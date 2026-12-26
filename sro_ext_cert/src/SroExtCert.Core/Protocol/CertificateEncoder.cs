using SroExtCert.Domain;
namespace SroExtCert.Protocol;

internal sealed class CertificateEncoder(bool legacy)
{
    internal bool SupportsMachineTelemetry => !legacy;
    public WireMessage Encode(Topology topology, NodeSettings recipient)
    {
        var data = topology.Configuration;
        var visibleFarms = data.Farms.Where(p => p.DivisionId == 0 || p.DivisionId == recipient.DivisionId).Select(p => p.Id).ToHashSet();
        var nodes = new[] { recipient }.Concat(data.ServerBodies.Where(p => p.Id != recipient.Id && (p.DivisionId is null || p.DivisionId == recipient.DivisionId)));
        var machines = data.ServerMachines.Where(p => p.DivisionId is null || p.DivisionId == recipient.DivisionId);
        var cords = data.ServerCords.Where(p => InScope(topology.Nodes[p.OutletId]) || InScope(topology.Nodes[p.InletId]));
        bool InScope(NodeSettings node) => node.DivisionId is null || node.DivisionId == recipient.DivisionId;
        var output = new PayloadWriter().U8(1).U8(3);
        // Compatibility envelope: three opaque four-byte records and a 128-byte security block.
        for (var i = 0; i < 3; i++) output.I32(4).U32(0xDEADC0DE);
        output.I32(128).Bytes(new byte[128]);
        var sections = new Dictionary<string, Action>
        {
            ["modules"] = () => Section(data.Modules, Named),
            ["content"] = () => Section(data.Content, Named),
            ["divisions"] = () => Section(data.Divisions.Where(p => p.Id == recipient.DivisionId), Division),
            ["farms"] = () => Section(data.Farms.Where(p => visibleFarms.Contains(p.Id)), Farm),
            ["farmContent"] = () => Section(data.FarmContent.Where(p => visibleFarms.Contains(p.FarmId)), FarmContent),
            ["shards"] = () => Section(topology.Shards.Values.Where(p => visibleFarms.Contains(p.FarmId)), Shard),
            ["machines"] = () => Section(machines, Machine),
            ["nodes"] = () => Section(nodes, Node),
            ["cords"] = () => Section(cords, Cord)
        };
        string[] order = legacy
            ? ["modules", "content", "divisions", "farms", "farmContent", "shards", "machines", "nodes", "cords"]
            : ["nodes", "modules", "content", "divisions", "farmContent", "farms", "machines", "cords", "shards"];
        foreach (var name in order) sections[name]();
        output.U8(0);
        return output.Message(0xA003, massive: true);

        void Section<T>(IEnumerable<T> rows, Action<T> write)
        {
            output.U8(0);
            foreach (var row in rows) { output.U8(1); write(row); }
            output.U8(2);
        }
        void Text(string? value, int width) => output.Text(value, legacy ? width : null);
        void Named(NamedEntry entry) { output.U8(entry.Id); Text(entry.Name, 64); }
        void Division(DivisionSettings division)
        {
            output.U8(division.Id);
            var manager = topology.ManagerFor("GlobalManager", division.Id);
            if (!legacy) output.I16(manager);
            Text(division.Name, 32); Text(division.DbConfig, 256);
            if (legacy) output.I16(manager);
        }
        void Farm(FarmSettings farm)
        {
            output.U8(farm.Id).U8(farm.DivisionId); Text(farm.Name, 32); Text(farm.DbConfig, 256);
        }
        void FarmContent(FarmContentSettings binding)
        {
            output.U8(binding.FarmId).U8(binding.ContentId);
            if (legacy) output.I32(0);
        }
        void Shard(ShardSettings shard)
        {
            var manager = topology.ManagerFor("SR_ShardManager", shard.Id);
            output.I16(shard.Id);
            if (legacy) output.U8(shard.FarmId).U8(shard.ContentId);
            else output.I16(shard.MaxUser).I16(manager).U8(shard.ContentId);
            Text(shard.Name, 32); Text(shard.DbConfig, 256); Text(shard.LogDbConfig, 256);
            if (legacy) output.I16(shard.MaxUser).I16(manager).I32(0);
            else output.U8(shard.FarmId);
            output.U8(0).I16(0);
        }
        void Machine(MachineSettings machine)
        {
            output.I32(machine.Id).U8(machine.DivisionId ?? 0);
            Text(machine.Name, 32); Text(machine.PublicIp, 16); Text(machine.PrivateIp, 16);
            if (!legacy) output.U16(0);
            output.I16(topology.ManagerFor("MachineManager", machine.Id));
        }
        void Node(NodeSettings node) => WriteNode(output, node, topology.NodeStates[node.Id]);
        void Cord(CordSettings cord)
        {
            output.I32(cord.Id).I16(cord.OutletId);
            if (legacy) output.I16(cord.InletId).U8(cord.BindType).I32(topology.CordStates[cord.Id]).I32(0);
            else output.U8(0).I16(cord.InletId).I32(topology.CordStates[cord.Id]).U8(cord.BindType).I32(0).U8(1);
        }
    }

    internal void WriteNode(PayloadWriter output, NodeSettings node, int state)
    {
        if (legacy)
            output.I16(node.Id).U8(node.DivisionId ?? 0).U8(node.FarmId ?? 0).I16(node.ShardId ?? 0).I32(node.MachineId).U8(node.ModuleId).U8(node.ModuleType);
        else
            output.U8(node.DivisionId ?? 0).U8(node.FarmId ?? 0).U8(0).U8(node.ModuleId).I16(node.Id).U8(node.ModuleType);
        output.I16(node.CertifierId ?? 0).I16(node.ListenerPort);
        if (!legacy) output.I16(node.ShardId ?? 0).I32(node.MachineId);
        output.I32(state);
        if (legacy) output.Bytes(new byte[20]);
    }
}
