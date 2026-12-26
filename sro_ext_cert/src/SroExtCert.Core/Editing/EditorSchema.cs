using System.Text.Json.Nodes;
namespace SroExtCert.Editing;

internal enum FieldKind { Text, Number, Reference, Connection, Choice }
internal sealed record FieldSpec(string Key, string Label, string Help, FieldKind Kind = FieldKind.Text,
    bool Optional = false, int Minimum = 0, int Maximum = 32767, int MaxLength = 31, string? Reference = null);
internal sealed record SectionSpec(string Key, string Title, string Description, FieldSpec[] Fields)
{
    public override string ToString() => Title;
}
internal sealed record ReferenceChoice(int? Id, string Label)
{
    public override string ToString() => Label;
}
internal static class EditorSchema
{
    private static FieldSpec Id(int maximum = 255) => new("id", "ID", "Changing this ID updates all references in this Cert configuration. Matching IDs in external server files must be updated before restart.", FieldKind.Number, Minimum: 1, Maximum: maximum);
    private static FieldSpec Name(int length = 31) => new("name", "Name", "The name sent to server modules.", MaxLength: length);
    private static FieldSpec Ref(string key, string label, string target, bool optional = false) => new(key, label, "Choose an existing " + label.ToLowerInvariant() + ".", FieldKind.Reference, optional, Reference: target);
    private static FieldSpec Db(string key = "dbConfig", string label = "Database connection") => new(key, label, "Connection settings passed to the Joymax module. Cert itself does not connect to this database.", FieldKind.Connection, true, MaxLength: 255);
    public static readonly SectionSpec[] Sections = [
        new("shards","Shards","Set shard names, capacity, farm membership, and downstream database settings.",
            [Id(32767),Name(),Ref("farmId","Farm","farms"),Ref("contentId","Content","content"),new("maxUser","Player limit","Maximum concurrent players for this shard.",FieldKind.Number,Minimum:1,Maximum:32767),Db(),Db("logDbConfig","Log database connection")]),
        new("serverMachines","Machines","Define the public and private IPv4 addresses of each server machine.",
            [Id(int.MaxValue),Ref("divisionId","Division","divisions",true),Name(),new("publicIp","Public IPv4","The public or externally advertised IPv4 address.",MaxLength:15),new("privateIp","Private IPv4","The address used for internal server connections.",MaxLength:15)]),
        new("serverBodies","Server nodes","Assign modules to machines and select their parent certifier.",
            [Id(32767),Ref("moduleId","Module","modules"),Ref("machineId","Machine","serverMachines"),Ref("certifierId","Parent certifier","serverBodies",true),Ref("divisionId","Division","divisions",true),Ref("farmId","Farm","farms",true),Ref("shardId","Shard","shards",true),new("moduleType","Module type","Keep 0 unless your server configuration requires another module type.",FieldKind.Number,Maximum:255),new("listenerPort","Listener port","The port advertised to other modules (1–32767).",FieldKind.Number,Minimum:1,Maximum:32767)]),
        new("serverCords","Connections","Define which server nodes connect and which machine address they use.",
            [Id(int.MaxValue),Ref("outletId","Connecting node","serverBodies"),Ref("inletId","Listening node","serverBodies"),new("bindType","Address to use","Public uses the machine's public IPv4. Private uses its private IPv4.",FieldKind.Choice,Maximum:1)]),
        new("divisions","Divisions","Group server farms and configure the division database connection.",[Id(),Name(),Db()]),
        new("farms","Farms","Assign farms to divisions and set the connection settings for farm modules.",[Id(),Ref("divisionId","Division","divisions"),Name(),Db()]),
        new("farmContent","Farm content","Enable a content type within a farm.",[Id(int.MaxValue),Ref("farmId","Farm","farms"),Ref("contentId","Content","content")]),
        new("modules","Modules","Protocol module names identify the server executables. Keep existing names unless you know the server requires a change.",[Id(),Name(63)]),
        new("content","Content","Define the content identifiers shared by farms and shards.",[Id(),Name(63)])
    ];
    public static SectionSpec Section(string key) => Sections.Single(p => p.Key == key);
    public static string Label(JsonObject document, string section, JsonObject row)
    {
        var id = row["id"]!.GetValue<int>();
        if (section == "shards") return id + " · " + row["name"]!.GetValue<string>() + " · " + row["maxUser"] + " slots";
        if (row["name"] is JsonNode name) return id + " · " + name.GetValue<string>();
        if (section == "serverBodies")
        {
            var module = document["modules"]!.AsArray().OfType<JsonObject>().SingleOrDefault(p => p["id"]!.GetValue<int>() == row["moduleId"]!.GetValue<int>());
            var owner = row["shardId"] is JsonNode shard ? " · " + Lookup(document, "shards", shard.GetValue<int>()) : row["farmId"] is JsonNode farm ? " · shared farm #" + farm : " · shared";
            return id + " · " + (module?["name"]?.GetValue<string>() ?? "Unknown module") + owner;
        }
        if (section == "serverCords") return id + " · " + Lookup(document, "serverBodies", row["outletId"]!.GetValue<int>()) + " → " + Lookup(document, "serverBodies", row["inletId"]!.GetValue<int>());
        return id + " · " + Lookup(document, "farms", row["farmId"]!.GetValue<int>()) + " / " + Lookup(document, "content", row["contentId"]!.GetValue<int>());
    }
    public static string Lookup(JsonObject document, string section, int id)
    {
        var row = document[section]!.AsArray().OfType<JsonObject>().FirstOrDefault(p => p["id"]!.GetValue<int>() == id);
        return row is null ? "Missing #" + id : Label(document, section, row);
    }
    public static string Display(JsonObject document, FieldSpec field, JsonNode? value)
    {
        if (value is null) return "Not set";
        if (field.Kind == FieldKind.Connection) return string.IsNullOrEmpty(value.GetValue<string>()) ? "Not set" : "Configured";
        if (field.Reference is not null) return Lookup(document, field.Reference, value.GetValue<int>());
        if (field.Kind == FieldKind.Choice) return value.GetValue<int>() == 0 ? "Public" : "Private";
        return value.ToString();
    }
}

