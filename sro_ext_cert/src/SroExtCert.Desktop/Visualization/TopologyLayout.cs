using System.Text.Json;
using SroExtCert.Monitoring;
namespace SroExtCert.Desktop.Visualization;

// Presentation-only sidecar; never touches certification settings or the service lease.
internal sealed class TopologyLayout
{
    internal sealed record Position(double X, double Y);
    private Dictionary<short, Position> _positions = [];
    internal string? Path { get; private set; }
    internal void Load(string? configurationPath)
    {
        Path = configurationPath is null ? null : System.IO.Path.GetFullPath(configurationPath) + ".layout.json";
        _positions = [];
        if (Path is not null && File.Exists(Path))
            _positions = JsonSerializer.Deserialize<Dictionary<short, Position>>(File.ReadAllText(Path)) ?? [];
        _positions = _positions.Where(p => p.Value is not null && double.IsFinite(p.Value.X) && double.IsFinite(p.Value.Y)).ToDictionary(p => p.Key, p => Clamp(p.Value.X, p.Value.Y));
    }
    private static Position Clamp(double x, double y) => new(Math.Clamp(x, 12, 20000), Math.Clamp(y, 12, 20000));
    internal void Move(short id, double x, double y) { if (double.IsFinite(x) && double.IsFinite(y)) _positions[id] = Clamp(x, y); }
    internal void Remap(short oldId, short newId)
    {
        _positions.Remove(newId);
        if (_positions.Remove(oldId, out var position)) _positions[newId] = position;
    }
    internal void Clear() => _positions.Clear();
    internal DiagramModel Apply(DiagramModel model)
    {
        var nodes = model.Nodes.Select(n => _positions.TryGetValue(n.Id, out var p) ? n with { X = p.X, Y = p.Y } : n).ToArray();
        return model with { Nodes = nodes, Width = Math.Max(model.Width, nodes.Select(n => n.X + TopologyCanvas.CardWidth + 80).DefaultIfEmpty().Max()), Height = Math.Max(model.Height, nodes.Select(n => n.Y + TopologyCanvas.CardHeight + 32).DefaultIfEmpty().Max()) };
    }
    internal void Save()
    {
        if (Path is null) return;
        var temporary = Path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try { File.WriteAllText(temporary, JsonSerializer.Serialize(_positions, new JsonSerializerOptions { WriteIndented = true })); File.Move(temporary, Path, true); }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }
}
