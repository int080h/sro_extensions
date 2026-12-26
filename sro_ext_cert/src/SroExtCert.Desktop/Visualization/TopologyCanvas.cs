using System.Globalization;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using SroExtCert.Monitoring;

namespace SroExtCert.Desktop.Visualization;

internal sealed class TopologyCanvas : FrameworkElement
{
    public const double CardWidth = 184, CardHeight = 72;
    private DiagramModel? _model;
    public DiagramModel? Model
    {
        get => _model;
        set
        {
            _model = value;
            Width = value?.Width ?? 900;
            Height = value?.Height ?? 360;
            InvalidateVisual();
        }
    }
    public short? SelectedId { get; set; }
    public string Search { get; set; } = "";
    public bool ShowCertifiers { get; set; } = true;
    public bool ShowConnections { get; set; }
    public event Action<short>? Selected;
    public event Action<short>? EditRequested;
    private DiagramNode? _pressed;
    private ServicePanel? _pressedPanel;
    private DivisionHeading? _pressedDivision;
    private Point _pressWorld, _pressScreen;
    internal bool Dragging { get; private set; }
    public event Action? DragStarted;
    public event Action<short, double, double>? NodeMoved;
    public event Action<string, double, double>? PanelMoved;
    public event Action<byte, double, double>? DivisionMoved;
    public event Action? LayoutDropped;

    internal void BeginNodeGesture(short id, Point world, Point screen)
    {
        _pressedDivision = null;
        _pressed = _model?.Nodes.FirstOrDefault(n => n.Id == id);
        _pressedPanel = _model?.Panels.FirstOrDefault(p => p.NodeIds.Contains(id));
        _pressWorld = world;
        _pressScreen = screen;
        Dragging = false;
    }

    internal void BeginDivisionGesture(byte id, Point world, Point screen)
    {
        _pressed = null;
        _pressedPanel = null;
        _pressedDivision = _model?.Divisions.Single(d => d.Id == id);
        _pressWorld = world;
        _pressScreen = screen;
        Dragging = false;
    }

    internal void MoveNodeGesture(Point world, Point screen)
    {
        if (_pressed is null && _pressedPanel is null && _pressedDivision is null) return;
        if (!Dragging && Math.Abs(screen.X - _pressScreen.X) < SystemParameters.MinimumHorizontalDragDistance && Math.Abs(screen.Y - _pressScreen.Y) < SystemParameters.MinimumVerticalDragDistance) return;
        if (!Dragging) { Dragging = true; DragStarted?.Invoke(); }
        if (_pressedDivision is { } division) DivisionMoved?.Invoke(division.Id, division.X + world.X - _pressWorld.X, division.Y + world.Y - _pressWorld.Y);
        else if (_pressedPanel is { } panel) PanelMoved?.Invoke(panel.Key, panel.X + world.X - _pressWorld.X, panel.Y + world.Y - _pressWorld.Y);
        else if (_pressed is not null) NodeMoved?.Invoke(_pressed.Id, _pressed.X + world.X - _pressWorld.X, _pressed.Y + world.Y - _pressWorld.Y);
    }

    internal void EndNodeGesture(bool cancel = false)
    {
        var node = _pressed; var panel = _pressedPanel; var division = _pressedDivision; var moved = Dragging;
        _pressed = null; _pressedPanel = null; _pressedDivision = null; Dragging = false;
        if (node is null && panel is null && division is null) return;
        if (cancel && moved)
        {
            if (division is not null) DivisionMoved?.Invoke(division.Id, division.X, division.Y);
            else if (panel is not null) PanelMoved?.Invoke(panel.Key, panel.X, panel.Y);
            else if (node is not null) NodeMoved?.Invoke(node.Id, node.X, node.Y);
        }
        if (moved) LayoutDropped?.Invoke();
        else if (!cancel && node is not null) { SelectedId = node.Id; Selected?.Invoke(node.Id); }
        InvalidateVisual();
    }

    public TopologyCanvas() { Focusable = true; }

    public static Brush HealthBrush(HealthKind health) => new SolidColorBrush(health switch
    {
        HealthKind.Running => Color.FromRgb(5, 150, 105),
        HealthKind.Progress => Color.FromRgb(37, 99, 235),
        HealthKind.Warning => Color.FromRgb(217, 119, 6),
        HealthKind.Error => Color.FromRgb(225, 29, 72),
        HealthKind.Historical => Color.FromRgb(124, 58, 237),
        _ => Color.FromRgb(100, 116, 139)
    });

    private static Brush HealthSoftBrush(HealthKind health) => new SolidColorBrush(health switch
    {
        HealthKind.Running => Color.FromRgb(236, 253, 245),
        HealthKind.Progress => Color.FromRgb(239, 246, 255),
        HealthKind.Warning => Color.FromRgb(255, 251, 235),
        HealthKind.Error => Color.FromRgb(255, 241, 242),
        HealthKind.Historical => Color.FromRgb(245, 243, 255),
        _ => Color.FromRgb(241, 245, 249)
    });

    private static void Text(DrawingContext dc, string value, double x, double y, double size, Brush brush, double width = 1000, bool bold = false)
    {
        var text = new FormattedText(
            value,
            CultureInfo.InvariantCulture,
            FlowDirection.LeftToRight,
            new Typeface(new FontFamily("Segoe UI"), FontStyles.Normal, bold ? FontWeights.SemiBold : FontWeights.Normal, FontStretches.Normal),
            size,
            brush,
            1)
        {
            MaxTextWidth = Math.Max(1, width),
            MaxLineCount = 1,
            Trimming = TextTrimming.CharacterEllipsis
        };
        dc.DrawText(text, new Point(x, y));
    }

    private bool Matches(DiagramNode node) =>
        string.IsNullOrWhiteSpace(Search) ||
        ("#" + node.Id + " " + node.Module + " " + node.Machine + " " + node.PublicIp + " " + node.PrivateIp + " " + node.Ownership).Contains(Search, StringComparison.OrdinalIgnoreCase);

    protected override void OnRender(DrawingContext drawingContext) => Paint(drawingContext);

    public DrawingVisual CreateDrawing()
    {
        var visual = new DrawingVisual();
        using (var dc = visual.RenderOpen()) Paint(dc);
        return visual;
    }

    private void Paint(DrawingContext dc)
    {
        dc.DrawRectangle(new SolidColorBrush(Color.FromRgb(248, 250, 252)), null, new Rect(0, 0, Width, Height));

        // Subtle blueprint grid
        var gridPen = new Pen(new SolidColorBrush(Color.FromRgb(238, 242, 246)), 1);
        for (var gx = 32d; gx < Width; gx += 32) dc.DrawLine(gridPen, new Point(gx, 0), new Point(gx, Height));
        for (var gy = 32d; gy < Height; gy += 32) dc.DrawLine(gridPen, new Point(0, gy), new Point(Width, gy));

        if (_model is null) return;
        var nodes = _model.Nodes.ToDictionary(p => p.Id);

        // Division containers
        foreach (var division in _model.Divisions)
        {
            if (division.Width > 0)
            {
                dc.DrawRoundedRectangle(
                    new SolidColorBrush(Color.FromArgb(180, 255, 255, 255)),
                    new Pen(new SolidColorBrush(Color.FromRgb(203, 213, 225)), 1.2),
                    new Rect(division.X - 12, division.Y - 8, division.Width + 24, division.Height + 8),
                    12, 12);
            }
            var pillWidth = Math.Min(Math.Max(180, division.Name.Length * 7.5 + 110), Math.Max(220, division.Width));
            dc.DrawRoundedRectangle(
                new SolidColorBrush(Color.FromRgb(30, 41, 59)),
                null,
                new Rect(division.X - 4, division.Y - 3, pillWidth, 22),
                6, 6);
            Text(dc, "DIVISION #" + division.Id + "  ·  " + division.Name, division.X + 6, division.Y, 11, Brushes.White, Math.Max(200, division.Width), true);
        }

        // Service Board category panels
        foreach (var panel in _model.Panels)
        {
            var (surface, border, accent) = panel.Kind switch
            {
                ServicePanelKind.Shard => (Color.FromRgb(250, 250, 255), Color.FromRgb(199, 210, 254), Color.FromRgb(79, 70, 229)),
                ServicePanelKind.Machine => (Color.FromRgb(246, 253, 249), Color.FromRgb(167, 243, 208), Color.FromRgb(5, 150, 105)),
                ServicePanelKind.Common => (Color.FromRgb(248, 250, 255), Color.FromRgb(191, 219, 254), Color.FromRgb(37, 99, 235)),
                _ => (Color.FromRgb(248, 250, 252), Color.FromRgb(203, 213, 225), Color.FromRgb(71, 85, 105))
            };

            dc.DrawRoundedRectangle(
                new SolidColorBrush(surface),
                new Pen(new SolidColorBrush(border), 1.2),
                new Rect(panel.X, panel.Y, panel.Width, panel.Height),
                11, 11);

            // Top accent strip
            dc.DrawRoundedRectangle(
                new SolidColorBrush(accent),
                null,
                new Rect(panel.X + 1, panel.Y + 1, panel.Width - 2, 4),
                3, 3);

            Text(dc, panel.Title, panel.X + 12, panel.Y + 11, 12, new SolidColorBrush(Color.FromRgb(15, 23, 42)), panel.Width - 24, true);

            for (var i = 0; i < panel.Metrics.Count; i++)
                Text(dc, panel.Metrics[i], panel.X + 12, panel.Y + 32 + i * 16, 10, new SolidColorBrush(Color.FromRgb(71, 85, 105)), panel.Width - 24);

            var footer = panel.Y + 38 + panel.Metrics.Count * 16 + panel.NodeIds.Sum(id => ServiceBoardGeometry.RowPitch(nodes[id].Module));
            for (var i = 0; i < panel.Footer.Count; i++)
            {
                dc.DrawRoundedRectangle(
                    new SolidColorBrush(Color.FromRgb(236, 253, 245)),
                    null,
                    new Rect(panel.X + 12, footer + i * 15, panel.Width - 24, 13),
                    3, 3);
                Text(dc, panel.Footer[i], panel.X + 16, footer + i * 15, 9.5, new SolidColorBrush(Color.FromRgb(6, 95, 70)), panel.Width - 32, true);
            }
        }

        // Topology View Shard Groups
        foreach (var group in _model.Panels.Count > 0 ? [] : _model.Groups)
        {
            var members = group.NodeIds.Where(nodes.ContainsKey).Select(id => nodes[id]).ToArray();
            if (members.Length == 0) continue;
            var tint = (group.ShardId % 3) switch
            {
                0 => Color.FromRgb(245, 247, 255),
                1 => Color.FromRgb(242, 252, 247),
                _ => Color.FromRgb(250, 245, 255)
            };
            var left = Math.Max(0, members.Min(n => n.X) - 14);
            var top = Math.Max(0, members.Min(n => n.Y) - 42);
            var right = members.Max(n => n.X) + CardWidth + 14;
            var bottom = members.Max(n => n.Y) + CardHeight + 12;
            dc.DrawRoundedRectangle(
                new SolidColorBrush(tint),
                new Pen(new SolidColorBrush(Color.FromRgb(199, 210, 254)), 1.2),
                new Rect(left, top, right - left, bottom - top),
                10, 10);
            Text(dc, "SHARD #" + group.ShardId + " · " + group.Name, left + 12, top + 7, 11, new SolidColorBrush(Color.FromRgb(49, 46, 129)), right - left - 24, true);
            Text(dc, group.Capacity + " player slots", left + 12, top + 22, 9.5, new SolidColorBrush(Color.FromRgb(100, 116, 139)), right - left - 24);
        }

        // Topology Edges
        foreach (var edge in _model.Edges.Where(p => _model.Panels.Count == 0 && (p.Certifier ? ShowCertifiers : ShowConnections)))
        {
            var from = nodes[edge.From];
            var to = nodes[edge.To];
            var sameColumn = Math.Abs(to.X - from.X) < 1;
            var forward = to.X >= from.X;
            var start = new Point(from.X + (sameColumn || forward ? CardWidth : 0), from.Y + CardHeight / 2);
            var end = new Point(to.X + (sameColumn || !forward ? CardWidth : 0), to.Y + CardHeight / 2 + (edge.Certifier ? 0 : 8));
            var selected = SelectedId == from.Id || SelectedId == to.Id;
            var brush = edge.Health == HealthKind.Unknown
                ? new SolidColorBrush(selected ? Color.FromRgb(79, 70, 229) : Color.FromRgb(148, 163, 184))
                : HealthBrush(edge.Health);
            var pen = new Pen(brush, selected ? 2.4 : 1.4);
            if (edge.Health is HealthKind.Unknown or HealthKind.Historical) pen.DashStyle = DashStyles.Dash;
            var bend = Math.Max(22, Math.Abs(end.X - start.X) / 2);
            var geometry = new StreamGeometry();
            using (var path = geometry.Open())
            {
                path.BeginFigure(start, false, false);
                path.BezierTo(
                    new(start.X + (sameColumn ? 42 : forward ? bend : -bend), start.Y),
                    new(end.X + (sameColumn ? 42 : forward ? -bend : bend), end.Y),
                    end, true, false);
            }
            dc.PushOpacity(SelectedId.HasValue && !selected ? 0.42 : 1);
            dc.DrawGeometry(null, pen, geometry);
            var direction = sameColumn ? -1 : forward ? 1 : -1;
            var arrow = new StreamGeometry();
            using (var path = arrow.Open())
            {
                path.BeginFigure(end, true, true);
                path.LineTo(new(end.X - direction * 7, end.Y - 4), true, false);
                path.LineTo(new(end.X - direction * 7, end.Y + 4), true, false);
            }
            dc.DrawGeometry(brush, null, arrow);
            dc.Pop();
        }

        // Server Node Cards
        foreach (var node in _model.Nodes)
        {
            var selected = node.Id == SelectedId;
            var cardHeight = NodeHeight(node);
            dc.PushOpacity(Matches(node) ? 1 : 0.22);
            var color = HealthBrush(node.Health);
            var soft = HealthSoftBrush(node.Health);

            // Card Shell
            dc.DrawRoundedRectangle(
                selected ? new SolidColorBrush(Color.FromRgb(238, 242, 255)) : Brushes.White,
                new Pen(selected ? new SolidColorBrush(Color.FromRgb(79, 70, 229)) : new SolidColorBrush(Color.FromRgb(203, 213, 225)), selected ? 2.4 : 1),
                new Rect(node.X, node.Y, CardWidth, cardHeight),
                8, 8);

            // Left Health Bar
            dc.DrawRoundedRectangle(color, null, new Rect(node.X, node.Y, 5, cardHeight), 3, 3);

            // Module Icon Badge
            dc.DrawRoundedRectangle(soft, new Pen(color, 0.8), new Rect(node.X + 12, node.Y + 14, 28, 28), 6, 6);
            dc.DrawRectangle(color, null, new Rect(node.X + 18, node.Y + 20, 16, 10));
            dc.DrawLine(new Pen(color, 1.8), new(node.X + 26, node.Y + 31), new(node.X + 26, node.Y + 36));
            dc.DrawLine(new Pen(color, 1.8), new(node.X + 21, node.Y + 36), new(node.X + 31, node.Y + 36));

            // Title & Status
            Text(dc, "#" + node.Id + "  " + node.Module, node.X + 47, node.Y + 10, 11.5, new SolidColorBrush(Color.FromRgb(15, 23, 42)), CardWidth - 54, true);
            Text(dc, node.Status, node.X + 47, node.Y + (_model.Panels.Count > 0 ? 28 : 31), 10.5, color, CardWidth - 54, true);
            Text(dc, _model.Panels.Count > 0 ? node.ConnectionSummary : node.Ownership, node.X + 47, node.Y + (_model.Panels.Count > 0 ? 45 : 50), 9.5, new SolidColorBrush(Color.FromRgb(100, 116, 139)), CardWidth - 54);
            if (_model.Panels.Count > 0 && node.Module != "MachineManager")
                Text(dc, node.ProbeSummary, node.X + 47, node.Y + 63, 9.5, new SolidColorBrush(Color.FromRgb(71, 85, 105)), CardWidth - 54);

            dc.Pop();
        }
    }

    internal double NodeHeight(DiagramNode node) => _model?.Panels.Count > 0 ? ServiceBoardGeometry.CardHeight(node.Module) : CardHeight;

    internal DiagramNode? NodeAt(Point point) => _model?.Nodes.LastOrDefault(p => new Rect(p.X, p.Y, CardWidth, NodeHeight(p)).Contains(point));

    private DivisionHeading? DivisionAt(Point point) => _model?.Divisions.LastOrDefault(d => new Rect(d.X - 8, d.Y - 6, Math.Max(200, d.Width) + 16, 28).Contains(point));

    protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
    {
        base.OnMouseLeftButtonDown(e);
        Focus();
        var point = e.GetPosition(this);
        var node = NodeAt(point);
        if (node is null)
        {
            var division = DivisionAt(point);
            if (division is not null && CaptureMouse()) { BeginDivisionGesture(division.Id, point, PointToScreen(point)); e.Handled = true; return; }
            var panel = _model?.Panels.LastOrDefault(p => new Rect(p.X, p.Y, p.Width, 38 + p.Metrics.Count * 16).Contains(point));
            if (panel is not null && CaptureMouse()) { _pressedPanel = panel; _pressWorld = point; _pressScreen = PointToScreen(point); Dragging = false; e.Handled = true; }
            return;
        }
        if (e.ClickCount == 2) { EndNodeGesture(true); SelectedId = node.Id; Selected?.Invoke(node.Id); EditRequested?.Invoke(node.Id); }
        else if (CaptureMouse()) BeginNodeGesture(node.Id, point, PointToScreen(point));
        e.Handled = true;
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        base.OnMouseMove(e);
        if (_pressed is not null || _pressedPanel is not null || _pressedDivision is not null)
        {
            if (e.LeftButton != MouseButtonState.Pressed) { EndNodeGesture(); ReleaseMouseCapture(); return; }
            var world = e.GetPosition(this);
            MoveNodeGesture(world, PointToScreen(world));
            Cursor = Cursors.SizeAll;
            e.Handled = true;
            return;
        }
        var point = e.GetPosition(this);
        var node = NodeAt(point);
        Cursor = node is null ? DivisionAt(point) is null ? Cursors.Arrow : Cursors.SizeAll : Cursors.Hand;
        ToolTip = node is null ? null : "#" + node.Id + " " + node.Module + "\n" + node.Status + "\n" + node.Ownership;
    }

    protected override void OnMouseLeftButtonUp(MouseButtonEventArgs e)
    {
        base.OnMouseLeftButtonUp(e);
        if (_pressed is null && _pressedPanel is null && _pressedDivision is null) return;
        EndNodeGesture();
        ReleaseMouseCapture();
        e.Handled = true;
    }

    protected override void OnLostMouseCapture(MouseEventArgs e) { base.OnLostMouseCapture(e); EndNodeGesture(true); }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        if (e.Key == Key.Escape && (_pressed is not null || _pressedPanel is not null || _pressedDivision is not null)) { EndNodeGesture(true); ReleaseMouseCapture(); e.Handled = true; return; }
        if (_model is null || _model.Nodes.Count == 0) return;
        var current = _model.Nodes.FirstOrDefault(p => p.Id == SelectedId) ?? _model.Nodes[0];
        if (e.Key == Key.Enter) { EditRequested?.Invoke(current.Id); e.Handled = true; return; }
        var candidates = e.Key switch
        {
            Key.Right => _model.Nodes.Where(p => p.X > current.X),
            Key.Left => _model.Nodes.Where(p => p.X < current.X),
            Key.Down => _model.Nodes.Where(p => p.Y > current.Y),
            Key.Up => _model.Nodes.Where(p => p.Y < current.Y),
            _ => []
        };
        var target = candidates.OrderBy(p => Math.Abs(p.X - current.X) + Math.Abs(p.Y - current.Y)).FirstOrDefault();
        if (target is null) return;
        SelectedId = target.Id;
        Selected?.Invoke(target.Id);
        InvalidateVisual();
        e.Handled = true;
    }
}
