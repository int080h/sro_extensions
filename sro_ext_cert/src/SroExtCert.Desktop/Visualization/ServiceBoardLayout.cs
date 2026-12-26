using System.Text.Json;
using System.Windows;
using SroExtCert.Monitoring;
namespace SroExtCert.Desktop.Visualization;

internal sealed class ServiceBoardLayout
{
    private sealed record Offset(double X, double Y);
    private Dictionary<string, Offset> _offsets = [];
    private string? _path;
    private string? _priorityKey;
    private byte? _priorityDivision;
    private Dictionary<string, Offset> _resolved = [];
    internal void Load(string? configuration)
    {
        _path = configuration is null ? null : configuration + ".board-layout.json"; Clear();
        if (_path is not null && File.Exists(_path)) _offsets = JsonSerializer.Deserialize<Dictionary<string, Offset>>(File.ReadAllText(_path)) ?? [];
        _offsets = _offsets.Where(p => p.Value is not null && double.IsFinite(p.Value.X) && double.IsFinite(p.Value.Y)).ToDictionary(p => p.Key, p => p.Value);
    }
    internal void Clear() { _offsets.Clear(); _resolved.Clear(); _priorityKey = null; _priorityDivision = null; }
    internal void Move(string key, double x, double y)
    {
        if (!double.IsFinite(x) || !double.IsFinite(y)) return;
        _offsets[key] = new(Math.Clamp(x, -20000, 20000), Math.Clamp(y, -20000, 20000)); _priorityKey = key; _priorityDivision = null;
    }
    internal void MoveDivision(DiagramModel basis, DiagramModel current, byte id, double x, double y)
    {
        var heading = current.Divisions.Single(d => d.Id == id);
        var dx = x - heading.X; var dy = y - heading.Y;
        if (!double.IsFinite(dx) || !double.IsFinite(dy)) return;
        foreach (var panel in current.Panels.Where(p => p.Division == id))
        {
            var original = basis.Panels.Single(p => p.Key == panel.Key);
            _offsets[panel.Key] = new(panel.X + dx - original.X, panel.Y + dy - original.Y);
        }
        _priorityKey = null; _priorityDivision = id;
    }
    private static Rect Bounds(ServicePanel panel) => new(panel.X, panel.Y, panel.Width, panel.Height);
    private static Rect Place(Rect desired, IReadOnlyList<Rect> obstacles, double minimumY)
    {
        desired.X = Math.Max(12, desired.X); desired.Y = Math.Max(minimumY, desired.Y);
        bool Free(Rect candidate) => candidate.X >= 12 && candidate.Y >= minimumY && obstacles.All(o =>
            candidate.Right + ServiceBoardGeometry.PanelGap <= o.Left || candidate.Left >= o.Right + ServiceBoardGeometry.PanelGap ||
            candidate.Bottom + ServiceBoardGeometry.PanelGap <= o.Top || candidate.Top >= o.Bottom + ServiceBoardGeometry.PanelGap);
        if (Free(desired)) return desired;
        var candidates = new List<Rect>();
        foreach (var obstacle in obstacles)
        {
            candidates.Add(new(obstacle.Right + ServiceBoardGeometry.PanelGap, desired.Y, desired.Width, desired.Height));
            candidates.Add(new(obstacle.Left - ServiceBoardGeometry.PanelGap - desired.Width, desired.Y, desired.Width, desired.Height));
            candidates.Add(new(desired.X, obstacle.Bottom + ServiceBoardGeometry.PanelGap, desired.Width, desired.Height));
            candidates.Add(new(desired.X, obstacle.Top - ServiceBoardGeometry.PanelGap - desired.Height, desired.Width, desired.Height));
        }
        return candidates.Where(Free).OrderBy(c => Math.Pow(c.X - desired.X, 2) + Math.Pow(c.Y - desired.Y, 2)).ThenBy(c => c.Y).ThenBy(c => c.X).First();
    }
    internal DiagramModel Apply(DiagramModel model)
    {
        var panels = new List<ServicePanel>();
        var requested = model.Panels.Select(panel =>
        {
            var offset = _offsets.GetValueOrDefault(panel.Key) ?? new(0, 0);
            return panel with { X = Math.Max(12, panel.X + offset.X), Y = Math.Max(50, panel.Y + offset.Y) };
        }).ToArray();
        // First pack siblings, keeping the actively dragged panel under the pointer.
        foreach (var group in requested.GroupBy(p => p.Division))
        {
            var occupied = new List<Rect>();
            foreach (var panel in group.OrderBy(p => p.Key == _priorityKey ? 0 : 1))
            {
                var placed = Place(Bounds(panel), occupied, 50); occupied.Add(placed);
                panels.Add(panel with { X = placed.X, Y = placed.Y });
            }
        }
        // Reserve each division's heading and frame as part of the collision region.
        var clusters = panels.GroupBy(p => p.Division is byte id ? "division:" + id : "infrastructure").ToArray();
        var occupiedClusters = new List<Rect>(); var finalPanels = new List<ServicePanel>();
        var prioritizedDivision = _priorityDivision ?? requested.FirstOrDefault(p => p.Key == _priorityKey)?.Division;
        foreach (var cluster in clusters.OrderBy(g => (prioritizedDivision.HasValue && g.First().Division == prioritizedDivision) || g.Any(p => p.Key == _priorityKey) ? 0 : 1))
        {
            var division = cluster.First().Division;
            var left = cluster.Min(p => p.X); var top = cluster.Min(p => p.Y); var right = cluster.Max(p => p.X + p.Width); var bottom = cluster.Max(p => p.Y + p.Height);
            var padding = division.HasValue ? 12 : 0; var headroom = division.HasValue ? 38 : 0;
            var desired = new Rect(left - padding, top - headroom, right - left + padding * 2, bottom - top + headroom + padding);
            var placed = Place(desired, occupiedClusters, 12); occupiedClusters.Add(placed);
            foreach (var panel in cluster) finalPanels.Add(panel with { X = panel.X + placed.X - desired.X, Y = panel.Y + placed.Y - desired.Y });
        }
        var positions = model.Nodes.ToDictionary(n => n.Id); _resolved = [];
        foreach (var panel in finalPanels)
        {
            var original = model.Panels.Single(p => p.Key == panel.Key); var dx = panel.X - original.X; var dy = panel.Y - original.Y;
            _resolved[panel.Key] = new(dx, dy);
            foreach (var id in panel.NodeIds) positions[id] = positions[id] with { X = positions[id].X + dx, Y = positions[id].Y + dy };
        }
        var headings = model.Divisions.Select(d =>
        {
            var owned = finalPanels.Where(p => p.Division == d.Id).ToArray();
            return owned.Length == 0 ? d : d with { X = owned.Min(p => p.X), Y = owned.Min(p => p.Y) - 30, Width = owned.Max(p => p.X + p.Width) - owned.Min(p => p.X), Height = owned.Max(p => p.Y + p.Height) - owned.Min(p => p.Y) + 42 };
        }).ToArray();
        return model with { Nodes = model.Nodes.Select(n => positions[n.Id]).ToArray(), Panels = finalPanels, Divisions = headings, Width = occupiedClusters.Select(r => r.Right + 24).DefaultIfEmpty(model.Width).Max(), Height = occupiedClusters.Select(r => r.Bottom + 24).DefaultIfEmpty(model.Height).Max() };
    }
    internal void Save()
    {
        if (_path is null) return;
        var temporary = _path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        var saved = new Dictionary<string, Offset>(_offsets);
        foreach (var position in _resolved) saved[position.Key] = position.Value;
        try { File.WriteAllText(temporary, JsonSerializer.Serialize(saved)); File.Move(temporary, _path, true); _offsets = saved; _priorityKey = null; _priorityDivision = null; }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }
}
