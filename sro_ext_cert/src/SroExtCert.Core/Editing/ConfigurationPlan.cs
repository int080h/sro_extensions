using System.Text.Json.Nodes;
namespace SroExtCert.Editing;

internal sealed record ConfigurationPlan(JsonObject Baseline, JsonObject Proposed, IReadOnlyList<string> Changes, IReadOnlyList<string> Notes)
{
    internal static ConfigurationPlan Create(JsonObject baseline, JsonObject candidate, params string[] notes)
    {
        ConfigurationEditor.Validate(candidate);
        return new((JsonObject)baseline.DeepClone(), candidate, ConfigurationEditor.DescribeChanges(baseline, candidate), notes);
    }
}
internal sealed record ShardSetup(int TemplateId, int Id, string Name, int Capacity, int FarmId, int MachineId, int FirstPort,
    bool CopyDatabaseSettings = false, string? Database = null, string? LogDatabase = null);

internal static class ConfigurationPlanner
{
    private static IEnumerable<JsonObject> Rows(JsonObject doc, string key) => doc[key]!.AsArray().OfType<JsonObject>();
    private static int Id(JsonObject row) => row["id"]!.GetValue<int>();
    private static int Number(JsonObject row, string key) => row[key]!.GetValue<int>();
    private static JsonObject Find(JsonObject doc, string section, int id) => Rows(doc, section).SingleOrDefault(r => Id(r) == id) ?? throw new InvalidDataException("Missing " + section + " #" + id + ".");
    internal static int FreeId(JsonObject doc, string section)
    {
        var occupied = Rows(doc, section).Select(Id).ToHashSet();
        var maximum = EditorSchema.Section(section).Fields[0].Maximum;
        for (var id = 1; id <= maximum; id++) { if (!occupied.Contains(id)) return id; if (id == int.MaxValue) break; }
        throw new InvalidDataException("No IDs remain in " + section + ".");
    }
    internal static int SuggestedId(JsonObject doc, string section)
    {
        var next = (long)Rows(doc, section).Select(Id).DefaultIfEmpty().Max() + 1;
        return next <= EditorSchema.Section(section).Fields[0].Maximum ? (int)next : FreeId(doc, section);
    }
    private static string Module(JsonObject doc, JsonObject node) => Find(doc, "modules", Number(node, "moduleId"))["name"]!.GetValue<string>();
    private static JsonObject Manager(JsonObject doc, string module, string ownerKey, int owner) => Rows(doc, "serverBodies").SingleOrDefault(r => Module(doc, r) == module && r[ownerKey]?.GetValue<int>() == owner)
        ?? throw new InvalidDataException("Configure a " + module + " for " + ownerKey + " #" + owner + " first.");
    internal static ConfigurationPlan AddShard(JsonObject document, ShardSetup setup)
    {
        if (setup.Id is < 1 or > 32767 || setup.Capacity is < 1 or > 32767 || setup.FirstPort is < 1 or > 32767) throw new InvalidDataException("Shard ID, capacity and starting port must be between 1 and 32767.");
        if (Rows(document, "shards").Any(r => Id(r) == setup.Id)) throw new InvalidDataException("That shard ID already exists.");
        var candidate = (JsonObject)document.DeepClone();
        var source = Find(candidate, "shards", setup.TemplateId); var farm = Find(candidate, "farms", setup.FarmId);
        var oldFarm = Find(candidate, "farms", Number(source, "farmId")); var machine = Find(candidate, "serverMachines", setup.MachineId);
        var division = Number(farm, "divisionId");
        if (division != Number(oldFarm, "divisionId")) throw new InvalidDataException("Choose a farm in the template's division. A separate division needs its own shared managers.");
        if (machine["divisionId"] is JsonNode machineDivision && machineDivision.GetValue<int>() != division) throw new InvalidDataException("The target machine belongs to another division.");
        var parent = Manager(candidate, "FarmManager", "farmId", setup.FarmId);
        var templates = Rows(candidate, "serverBodies").Where(n => n["shardId"]?.GetValue<int>() == setup.TemplateId).ToArray();
        if (!templates.Any(n => Module(candidate, n) == "SR_ShardManager")) throw new InvalidDataException("The template needs a configured SR_ShardManager.");
        if (templates.Any(n => Module(candidate, n) is not ("SR_ShardManager" or "AgentServer" or "SR_GameServer" or "GameServer"))) throw new InvalidDataException("The template contains a shared server assigned to a shard. Optimize its ownership before cloning.");
        var shard = (JsonObject)source.DeepClone(); shard["id"] = setup.Id; shard["name"] = setup.Name.Trim(); shard["maxUser"] = setup.Capacity; shard["farmId"] = setup.FarmId;
        if (!setup.CopyDatabaseSettings) { shard["dbConfig"] = setup.Database; shard["logDbConfig"] = setup.LogDatabase; }
        candidate["shards"]!.AsArray().Add(shard);
        var map = new Dictionary<int, int>(); var added = new List<JsonObject>();
        var nextPort = setup.FirstPort;
        var occupiedPorts = Rows(candidate, "serverBodies").Where(n => Find(candidate, "serverMachines", Number(n, "machineId"))["publicIp"]!.GetValue<string>() == machine["publicIp"]!.GetValue<string>()).Select(n => Number(n, "listenerPort")).ToHashSet();
        foreach (var template in templates.OrderBy(Id))
        {
            while (nextPort <= 32767 && occupiedPorts.Contains(nextPort)) nextPort++;
            if (nextPort > 32767) throw new InvalidDataException("Not enough free listener ports. Choose a lower starting port or another machine.");
            var node = (JsonObject)template.DeepClone(); var newId = FreeId(candidate, "serverBodies"); map[Id(template)] = newId;
            node["id"] = newId; node["shardId"] = setup.Id; node["farmId"] = setup.FarmId; node["divisionId"] = division; node["machineId"] = setup.MachineId; node["listenerPort"] = nextPort++;
            candidate["serverBodies"]!.AsArray().Add(node); added.Add(node);
        }
        int Remap(int nodeId)
        {
            if (map.TryGetValue(nodeId, out var mapped)) return mapped;
            var original = Find(candidate, "serverBodies", nodeId);
            if (Module(candidate, original) == "FarmManager") return Id(parent);
            if (Module(candidate, original) == "MachineManager") return Id(Manager(candidate, "MachineManager", "machineId", setup.MachineId));
            return nodeId;
        }
        foreach (var node in added) node["certifierId"] = node["certifierId"] is JsonNode certifier ? Remap(certifier.GetValue<int>()) : Id(parent);
        foreach (var cord in Rows(document, "serverCords").Where(c => map.ContainsKey(Number(c, "outletId")) || map.ContainsKey(Number(c, "inletId"))))
        {
            var clone = (JsonObject)cord.DeepClone(); clone["id"] = FreeId(candidate, "serverCords"); clone["outletId"] = Remap(Number(cord, "outletId")); clone["inletId"] = Remap(Number(cord, "inletId")); candidate["serverCords"]!.AsArray().Add(clone);
        }
        foreach (var node in added) EnsureCord(candidate, Id(node), Number(node, "certifierId"));
        EnsureFarmContent(candidate, setup.FarmId, Number(shard, "contentId"));
        return ConfigurationPlan.Create(document, candidate,
            "Adds shard #" + setup.Id + " with " + setup.Capacity + " player slots and " + added.Count + " server process definitions.",
            "Reuses shared farm managers; clones the template's shard servers and connection pattern with free node IDs and listener ports.",
            "" + (setup.CopyDatabaseSettings ? "Database connection settings are shared with the template. Verify this is intentional for your server deployment." : "Configure the new shard's database connections and matching server launch files before starting its processes."));
    }
    internal static ConfigurationPlan Optimize(JsonObject document)
    {
        var candidate = (JsonObject)document.DeepClone();
        foreach (var node in Rows(candidate, "serverBodies"))
        {
            var module = Module(candidate, node);
            if (module is "Certification" or "GlobalManager" or "MachineManager" or "DownloadServer" or "GatewayServer" or "FarmManager") node["shardId"] = null;
            if (node["shardId"] is JsonNode shardId && module is "SR_ShardManager" or "AgentServer" or "SR_GameServer" or "GameServer")
            {
                var shard = Find(candidate, "shards", shardId.GetValue<int>()); node["farmId"] = shard["farmId"]!.DeepClone();
                var farm = Find(candidate, "farms", Number(shard, "farmId")); node["divisionId"] = farm["divisionId"]!.DeepClone();
                var manager = Manager(candidate, "FarmManager", "farmId", Id(farm));
                var certifier = node["certifierId"] is JsonNode cert ? Find(candidate, "serverBodies", cert.GetValue<int>()) : null;
                if (certifier is null || (certifier["shardId"]?.GetValue<int>() != Id(shard) && Id(certifier) != Id(manager))) node["certifierId"] = Id(manager);
            }
            else if (module == "FarmManager" && node["farmId"] is JsonNode farmId) node["divisionId"] = Find(candidate, "farms", farmId.GetValue<int>())["divisionId"]!.DeepClone();
            if (node["certifierId"] is JsonNode parent) EnsureCord(candidate, Id(node), parent.GetValue<int>());
        }
        foreach (var shard in Rows(candidate, "shards"))
        {
            EnsureFarmContent(candidate, Number(shard, "farmId"), Number(shard, "contentId"));
            var members = Rows(candidate, "serverBodies").Where(n => n["shardId"]?.GetValue<int>() == Id(shard)).ToArray();
            var manager = members.SingleOrDefault(n => Module(candidate, n) == "SR_ShardManager");
            if (manager is null) continue;
            var agents = members.Where(n => Module(candidate, n) == "AgentServer").ToArray(); var games = members.Where(n => Module(candidate, n) is "SR_GameServer" or "GameServer").ToArray();
            foreach (var member in agents.Concat(games)) EnsureCord(candidate, Id(member), Id(manager));
            foreach (var agent in agents) foreach (var game in games) EnsureCord(candidate, Id(agent), Id(game));
        }
        var seen = new List<JsonObject>();
        foreach (var cord in Rows(candidate, "serverCords").OrderBy(Id).ToArray())
        {
            var comparable = (JsonObject)cord.DeepClone(); comparable.Remove("id");
            if (seen.Any(s => JsonNode.DeepEquals(s, comparable))) candidate["serverCords"]!.AsArray().Remove(cord); else seen.Add(comparable);
        }
        return ConfigurationPlan.Create(document, candidate, "Aligns shard/farm/division ownership, restores missing certifier and shard role links, and removes exact duplicate connections.", "Existing IDs, listener ports, player limits and database settings are preserved. This checks topology consistency; it does not measure hardware capacity.");
    }
    private static void EnsureFarmContent(JsonObject doc, int farm, int content)
    {
        if (Rows(doc, "farmContent").Any(r => Number(r, "farmId") == farm && Number(r, "contentId") == content)) return;
        doc["farmContent"]!.AsArray().Add(new JsonObject { ["id"] = FreeId(doc, "farmContent"), ["farmId"] = farm, ["contentId"] = content });
    }
    private static void EnsureCord(JsonObject doc, int outlet, int inlet)
    {
        if (Rows(doc, "serverCords").Any(c => (Number(c, "outletId") == outlet && Number(c, "inletId") == inlet) || (Number(c, "outletId") == inlet && Number(c, "inletId") == outlet))) return;
        doc["serverCords"]!.AsArray().Add(new JsonObject { ["id"] = FreeId(doc, "serverCords"), ["outletId"] = outlet, ["inletId"] = inlet, ["bindType"] = 1 });
    }
}
