using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.Extensions.Logging.Abstractions;
using SroExtCert.Configuration;
using SroExtCert.Storage;
namespace SroExtCert.Editing;

internal sealed class ConfigurationEditor
{
    private JsonObject _baseline = null!;
    private byte[] _digest = [];
    public JsonObject Document { get; private set; } = null!;
    public string Path { get; private set; } = "";
    public bool IsDirty => !JsonNode.DeepEquals(Document, _baseline);
    public static ConfigurationEditor Open(string path)
    {
        var editor = new ConfigurationEditor { Path = System.IO.Path.GetFullPath(path) };
        editor.Reload();
        return editor;
    }
    public void Reload()
    {
        var bytes = File.ReadAllBytes(Path);
        using var text = new StreamReader(new MemoryStream(bytes), detectEncodingFromByteOrderMarks: true);
        var node = JsonNode.Parse(text.ReadToEnd(), new JsonNodeOptions { PropertyNameCaseInsensitive = true }) as JsonObject
            ?? throw new InvalidDataException("Configuration must be a JSON object.");
        Validate(node);
        Document = node; _baseline = (JsonObject)node.DeepClone(); _digest = SHA256.HashData(bytes);
    }
    public static void Validate(JsonObject node)
    {
        var data = node.Deserialize<CertificationDocument>(JsonCertificationStore.JsonOptions)
            ?? throw new InvalidDataException("Configuration is empty.");
        ConfigurationValidator.Validate(data);
    }
    public JsonObject NewRow(SectionSpec section)
    {
        var next = ConfigurationPlanner.FreeId(Document, section.Key);
        var row = new JsonObject();
        foreach (var field in section.Fields)
        {
            if (field.Key == "id") row[field.Key] = next;
            else if (field.Kind == FieldKind.Reference) row[field.Key] = field.Optional ? null : Document[field.Reference!]!.AsArray().OfType<JsonObject>().FirstOrDefault()?["id"]?.DeepClone();
            else if (field.Kind == FieldKind.Number || field.Kind == FieldKind.Choice) row[field.Key] = field.Key switch { "maxUser" => 1000, "listenerPort" => 15880, _ => field.Minimum };
            else if (field.Kind == FieldKind.Connection) row[field.Key] = null;
            else row[field.Key] = field.Key.Contains("Ip") ? "127.0.0.1" : "New " + section.Title.TrimEnd('s').ToLowerInvariant();
        }
        if (section.Key == "serverBodies")
        {
            var modules = Document["modules"]!.AsArray().OfType<JsonObject>().ToDictionary(p => p["id"]!.GetValue<int>(), p => p["name"]!.GetValue<string>());
            var recommended = new[] { "AgentServer", "SR_GameServer", "DownloadServer", "GlobalManager" }.FirstOrDefault(name => modules.Values.Contains(name));
            if (recommended is not null)
            {
                row["moduleId"] = modules.Single(p => p.Value == recommended).Key;
                var parentModule = recommended == "GlobalManager" ? "Certification" : recommended is "AgentServer" or "SR_GameServer" ? "FarmManager" : "GlobalManager";
                var parent = Document["serverBodies"]!.AsArray().OfType<JsonObject>().FirstOrDefault(p => modules[p["moduleId"]!.GetValue<int>()] == parentModule);
                if (parent is not null)
                {
                    row["certifierId"] = parent["id"]!.DeepClone(); row["machineId"] = parent["machineId"]!.DeepClone();
                    row["divisionId"] = parent["divisionId"]?.DeepClone(); row["farmId"] = parent["farmId"]?.DeepClone();
                    row["shardId"] = Document["shards"]!.AsArray().OfType<JsonObject>().FirstOrDefault(p => p["farmId"]?.GetValue<int>() == row["farmId"]?.GetValue<int>())?["id"]?.DeepClone();
                }
            }
            var occupied = Document["serverBodies"]!.AsArray().OfType<JsonObject>().Select(p => p["listenerPort"]!.GetValue<int>()).ToHashSet();
            row["listenerPort"] = Enumerable.Range(15880, 32768 - 15880).FirstOrDefault(p => !occupied.Contains(p));
        }
        return row;
    }
    public void Apply(SectionSpec section, int? originalId, JsonObject row)
    {
        foreach (var field in section.Fields)
        {
            var value = row[field.Key];
            if (value is null)
            {
                if (!field.Optional) throw new InvalidDataException(field.Label + " is required.");
                continue;
            }
            if (field.Kind is FieldKind.Number or FieldKind.Reference or FieldKind.Choice)
            {
                var number = value.GetValue<int>();
                if (field.Kind != FieldKind.Reference && (number < field.Minimum || number > field.Maximum))
                    throw new InvalidDataException(field.Label + " is outside its allowed range.");
            }
            else if (System.Text.Encoding.UTF8.GetByteCount(value.GetValue<string>()) > field.MaxLength)
                throw new InvalidDataException(field.Label + " exceeds " + field.MaxLength + " bytes.");
        }
        var id = row["id"]!.GetValue<int>();
        var candidate = (JsonObject)Document.DeepClone(); var array = candidate[section.Key]!.AsArray();
        var existing = array.OfType<JsonObject>().SingleOrDefault(p => p["id"]!.GetValue<int>() == (originalId ?? id));
        if (originalId.HasValue && existing is null) throw new InvalidDataException("The selected record no longer exists.");
        if (!originalId.HasValue && existing is not null) throw new InvalidDataException("That ID already exists.");
        if (originalId != id && array.OfType<JsonObject>().Any(p => p["id"]!.GetValue<int>() == id)) throw new InvalidDataException("That ID already exists.");
        if (existing is not null) array[array.IndexOf(existing)] = row.DeepClone(); else array.Add(row.DeepClone());
        if (originalId.HasValue && originalId.Value != id)
            foreach (var owner in EditorSchema.Sections)
                foreach (var reference in owner.Fields.Where(f => f.Reference == section.Key))
                    foreach (var dependent in candidate[owner.Key]!.AsArray().OfType<JsonObject>())
                        if (dependent[reference.Key]?.GetValue<int>() == originalId.Value) dependent[reference.Key] = id;
        Validate(candidate); Document = candidate;
    }
    public void ApplyPlan(ConfigurationPlan plan)
    {
        if (!JsonNode.DeepEquals(Document, plan.Baseline)) throw new InvalidDataException("The draft changed. Rebuild this preview before applying it.");
        Validate(plan.Proposed); Document = (JsonObject)plan.Proposed.DeepClone();
    }
    public void Delete(SectionSpec section, int id)
    {
        var candidate = (JsonObject)Document.DeepClone(); var array = candidate[section.Key]!.AsArray();
        var row = array.OfType<JsonObject>().Single(p => p["id"]!.GetValue<int>() == id);
        array.Remove(row); Validate(candidate); Document = candidate;
    }
    public IReadOnlyList<string> Changes()
        => DescribeChanges(_baseline, Document);
    public static IReadOnlyList<string> DescribeChanges(JsonObject baseline, JsonObject document)
    {
        var changes = new List<string>();
        foreach (var section in EditorSchema.Sections)
        {
            var before = baseline[section.Key]!.AsArray().OfType<JsonObject>().ToDictionary(p => p["id"]!.GetValue<int>());
            var after = document[section.Key]!.AsArray().OfType<JsonObject>().ToDictionary(p => p["id"]!.GetValue<int>());
            foreach (var id in before.Keys.Union(after.Keys).Order())
            {
                if (!before.ContainsKey(id))
                {
                    var label = EditorSchema.Label(document, section.Key, after[id]);
                    if (section.Key == "serverBodies") label += " · machine #" + after[id]["machineId"] + " · port " + after[id]["listenerPort"] + " · certifier #" + after[id]["certifierId"];
                    changes.Add(section.Title + " #" + id + ": added · " + label); continue;
                }
                if (!after.ContainsKey(id)) { changes.Add(section.Title + " #" + id + ": removed"); continue; }
                foreach (var field in section.Fields)
                    if (!JsonNode.DeepEquals(before[id][field.Key], after[id][field.Key]))
                        changes.Add(section.Title + " #" + id + " · " + field.Label + ": " + (field.Kind == FieldKind.Connection ? "connection settings changed" : EditorSchema.Display(baseline, field, before[id][field.Key]) + " → " + EditorSchema.Display(document, field, after[id][field.Key])));
            }
        }
        return changes;
    }
    public async Task SaveAsync()
    {
        Validate(Document);
        using var store = new JsonCertificationStore(Path, NullLogger<JsonCertificationStore>.Instance);
        try { await store.LoadAsync(); }
        catch (IOException) { throw new IOException("Configuration is in use by another Cert or cannot be read. Stop that service before saving."); }
        if (!store.TryReplaceDocument(Document, _digest)) throw new IOException(store.LastSaveError ?? "Configuration could not be saved.");
        Reload();
    }
}

