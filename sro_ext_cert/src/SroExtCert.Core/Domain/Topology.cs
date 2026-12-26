using System.Net;
using System.Text.Json.Nodes;
using SroExtCert.Configuration;
using SroExtCert.Storage;
namespace SroExtCert.Domain;

internal sealed class Topology
{
    public CertificationDocument Configuration { get; }
    public IReadOnlyDictionary<byte, NamedEntry> Modules { get; }
    public IReadOnlyDictionary<byte, FarmSettings> Farms { get; }
    public IReadOnlyDictionary<short, NodeSettings> Nodes { get; }
    public IReadOnlyDictionary<int, MachineSettings> Machines { get; }
    public Dictionary<short, ShardSettings> Shards { get; }
    public Dictionary<short, int> NodeStates { get; }
    public Dictionary<int, int> CordStates { get; }
    public NodeSettings Root { get; }
    private readonly JsonCertificationStore _store;
    private readonly HashSet<IPAddress> _permittedAddresses;

    public Topology(CertificationDocument data, JsonCertificationStore store)
    {
        Configuration = data;
        _store = store;
        Modules = data.Modules.ToDictionary(p => p.Id);
        Farms = data.Farms.ToDictionary(p => p.Id);
        Nodes = data.ServerBodies.ToDictionary(p => p.Id);
        Machines = data.ServerMachines.ToDictionary(p => p.Id);
        Shards = data.Shards.ToDictionary(p => p.Id);
        Root = data.ServerBodies.Single(p => Modules[p.ModuleId].Name == "Certification");
        NodeStates = data.ServerBodies.ToDictionary(p => p.Id, p => p.Id == Root.Id ? 5 : 0);
        CordStates = data.ServerCords.ToDictionary(p => p.Id, _ => 0);
        _permittedAddresses = data.ServerMachines.SelectMany(p => new[] { IPAddress.Parse(p.PublicIp), IPAddress.Parse(p.PrivateIp) }).ToHashSet();
    }

    public bool Permits(IPAddress remote) => _permittedAddresses.Contains(remote);
    public short ManagerFor(string module, int owner) => Configuration.ServerBodies
        .Where(p => Modules[p.ModuleId].Name == module && (module switch
        {
            "GlobalManager" => p.DivisionId == owner,
            "FarmManager" => p.FarmId == owner,
            "SR_ShardManager" => p.ShardId == owner,
            _ => p.MachineId == owner
        })).Select(p => p.Id).FirstOrDefault();

    public NodeSettings? MatchCertificate(string module, string address, ushort port) => Configuration.ServerBodies.FirstOrDefault(p =>
        p.CertifierId == Root.Id && Modules[p.ModuleId].Name == module
        && (Machines[p.MachineId].PublicIp == address || Machines[p.MachineId].PrivateIp == address)
        && (port == 0 || p.ListenerPort == port));

    public bool RenameShard(short id, string value)
    {
        if (!Shards.TryGetValue(id, out var before) || before.Name == value || string.IsNullOrWhiteSpace(value)
            || System.Text.Encoding.UTF8.GetByteCount(value) > 31) return false;
        if (!_store.TryUpdateShard(id, "name", JsonValue.Create(value)!)) return false;
        Shards[id] = before with { Name = value };
        return true;
    }
    public bool ResizeShard(short id, short value)
    {
        if (value <= 0 || !Shards.TryGetValue(id, out var before) || before.MaxUser == value) return false;
        if (!_store.TryUpdateShard(id, "maxUser", JsonValue.Create(value)!)) return false;
        Shards[id] = before with { MaxUser = value };
        return true;
    }
}
