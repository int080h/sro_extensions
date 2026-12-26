using System.Net;
using System.Net.Sockets;
using System.Text;

namespace SroExtCert.Configuration;

internal static class ConfigurationValidator
{
    public static void Validate(CertificationDocument data)
    {
        Require(data.SchemaVersion == 1, "Unsupported schemaVersion; expected 1.");
        var content = Index(data.Content, p => p.Id, "content");
        var modules = Index(data.Modules, p => p.Id, "modules");
        var divisions = Index(data.Divisions, p => p.Id, "divisions");
        var farms = Index(data.Farms, p => p.Id, "farms");
        var farmContent = Index(data.FarmContent, p => p.Id, "farmContent");
        var shards = Index(data.Shards, p => p.Id, "shards");
        var machines = Index(data.ServerMachines, p => p.Id, "serverMachines");
        var bodies = Index(data.ServerBodies, p => p.Id, "serverBodies");
        _ = Index(data.ServerCords, p => p.Id, "serverCords");
        Require(modules.Values.Select(p => p.Name).Distinct(StringComparer.Ordinal).Count() == modules.Count, "Duplicate module names.");
        foreach (var p in content.Values) Name(p.Name, 63, "content", p.Id);
        foreach (var p in modules.Values) Name(p.Name, 63, "module", p.Id);
        foreach (var p in divisions.Values) { Name(p.Name, 31, "division", p.Id); Db(p.DbConfig); }
        foreach (var p in farms.Values)
        {
            Require(divisions.ContainsKey(p.DivisionId), $"Farm {p.Id} references missing division.");
            Name(p.Name, 31, "farm", p.Id); Db(p.DbConfig);
        }
        foreach (var p in farmContent.Values)
            Require(farms.ContainsKey(p.FarmId) && content.ContainsKey(p.ContentId), $"FarmContent {p.Id} has a missing reference.");
        foreach (var p in shards.Values)
        {
            Require(farms.ContainsKey(p.FarmId) && content.ContainsKey(p.ContentId), $"Shard {p.Id} has a missing reference.");
            Require(p.MaxUser > 0, $"Shard {p.Id} maxUser must be positive.");
            Name(p.Name, 31, "shard", p.Id); Db(p.DbConfig); Db(p.LogDbConfig);
        }
        foreach (var p in machines.Values)
        {
            Require(!p.DivisionId.HasValue || divisions.ContainsKey(p.DivisionId.Value), $"Machine {p.Id} references missing division.");
            Name(p.Name, 31, "machine", p.Id);
            Require(IsIPv4(p.PublicIp) && IsIPv4(p.PrivateIp), $"Machine {p.Id} requires valid IPv4 addresses.");
        }
        foreach (var p in bodies.Values)
        {
            Require(machines.ContainsKey(p.MachineId) && modules.ContainsKey(p.ModuleId), $"Body {p.Id} references missing machine or module.");
            Require(!p.DivisionId.HasValue || divisions.ContainsKey(p.DivisionId.Value), $"Body {p.Id} references missing division.");
            Require(!p.FarmId.HasValue || farms.ContainsKey(p.FarmId.Value), $"Body {p.Id} references missing farm.");
            Require(!p.ShardId.HasValue || shards.ContainsKey(p.ShardId.Value), $"Body {p.Id} references missing shard.");
            Require(!p.CertifierId.HasValue || bodies.ContainsKey(p.CertifierId.Value), $"Body {p.Id} references missing certifier.");
            Require(p.ListenerPort > 0, $"Body {p.Id} requires a positive listenerPort within signed 16-bit range.");
            var module = modules[p.ModuleId].Name;
            Require(module != "GlobalManager" || p.DivisionId.HasValue, $"GlobalManager {p.Id} requires divisionId.");
            Require(module != "FarmManager" || p.FarmId.HasValue, $"FarmManager {p.Id} requires farmId.");
            Require(module != "SR_ShardManager" || p.ShardId.HasValue, $"ShardManager {p.Id} requires shardId.");
            var visited = new HashSet<short> { p.Id };
            var parent = p.CertifierId;
            while (parent.HasValue)
            {
                Require(visited.Add(parent.Value), $"Certifier cycle at body {p.Id}.");
                Require(bodies.TryGetValue(parent.Value, out var ancestor), $"Missing certifier for body {p.Id}.");
                parent = ancestor!.CertifierId;
            }
        }
        foreach (var p in data.ServerCords)
        {
            Require(bodies.ContainsKey(p.OutletId) && bodies.ContainsKey(p.InletId), $"Cord {p.Id} references missing body.");
            Require(p.BindType <= 1, $"Cord {p.Id} has invalid bindType.");
        }
        foreach (var name in new[] { "Certification", "GlobalManager", "MachineManager", "FarmManager", "SR_ShardManager" })
            Require(modules.Values.Any(p => p.Name == name), $"Missing required module {name}.");
        var identity = bodies.Values.Where(p => modules[p.ModuleId].Name == "Certification").ToArray();
        Require(identity.Length == 1 && identity[0].CertifierId is null, "Exactly one root Certification body is required.");
        Require(bodies.Values.All(p => p == identity[0] || p.CertifierId.HasValue), "Every non-Certification body requires a certifier.");
        Require(bodies.Values.GroupBy(p => (machines[p.MachineId].PublicIp, p.ListenerPort)).All(p => p.Count() == 1), "Two server nodes advertise the same public address and listener port.");
        foreach (var group in bodies.Values.Where(p => modules[p.ModuleId].Name is "GlobalManager" or "MachineManager" or "FarmManager" or "SR_ShardManager")
                     .GroupBy(p => (p.ModuleId, Owner: modules[p.ModuleId].Name switch { "GlobalManager" => p.DivisionId, "FarmManager" => p.FarmId, "SR_ShardManager" => p.ShardId, _ => (int?)p.MachineId })))
            Require(group.Count() == 1, "Multiple manager bodies assigned to the same owner.");
    }

    private static Dictionary<int, T> Index<T>(List<T>? values, Func<T, int> key, string name)
    {
        Require(values is not null, $"Missing collection {name}.");
        var result = new Dictionary<int, T>();
        foreach (var value in values!)
        {
            Require(value is not null, $"Null entry in {name}.");
            var id = key(value!);
            Require(id > 0 && result.TryAdd(id, value!), $"Invalid or duplicate ID in {name}.");
        }
        return result;
    }

    private static bool IsIPv4(string? value) => IPAddress.TryParse(value, out var ip) && ip.AddressFamily == AddressFamily.InterNetwork;
    private static void Name(string? name, int limit, string type, int id) => Require(!string.IsNullOrWhiteSpace(name) && Encoding.UTF8.GetByteCount(name) <= limit, $"Invalid {type} name for ID {id} (maximum {limit} UTF-8 bytes).");
    private static void Db(string? value) => Require(value is null || Encoding.UTF8.GetByteCount(value) <= 255, "Database configuration exceeds protocol field capacity.");
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidDataException(message); }
}
