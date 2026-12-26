using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Microsoft.Win32;
using SroExtCert.Configuration;
using SroExtCert.Monitoring;
namespace SroExtCert.Desktop.Visualization;

public partial class TopologyView : UserControl
{
    private CertificationDocument? _document;
    private RuntimeMonitor? _monitor;
    private MonitorSnapshot _snapshot = MonitorSnapshot.Empty;
    private readonly TrafficSampler _sampler = new();
    private readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromMilliseconds(500) };
    private DiagramModel? _diagram;
    private readonly TopologyLayout _layout = new();
    private readonly ServiceBoardLayout _boardLayout = new();
    internal bool IsServiceBoard => ViewMode.SelectedIndex == 0;
    private string? _configurationPath;
    private short? _selected;
    private bool _hostRunning, _autoFit = true, _panning, _panMoved;
    private Point _panStart;
    private double _panX, _panY;
    private CancellationTokenSource? _probe;
    public event Action? SetupRequested;
    public event Action? OptimizeRequested;
    private MachineHealthWindow? _hostHealth;
    public event Action? StartRequested;
    public event Action? StopRequested;
    public event Action<string, int>? EditRequested;
    internal DiagramModel? Diagram => _diagram;
    internal MonitorSnapshot Snapshot => _snapshot;
    public TopologyView()
    {
        InitializeComponent();
        SelectedOnly.IsEnabled = false;
        Graph.Selected += SelectNode;
        Graph.DragStarted += () => { _autoFit = false; DetailsPopup.IsOpen = false; };
        Graph.NodeMoved += MoveNode;
        Graph.PanelMoved += MovePanel;
        Graph.DivisionMoved += MoveDivision;
        Graph.LayoutDropped += SaveLayout;
        Graph.EditRequested += id => EditRequested?.Invoke("serverBodies", id);
        _timer.Tick += (_, _) => RefreshNow();
        SizeChanged += (_, _) =>
        {
            TelemetryPanel.Height = ActualHeight < 570 ? 158 : 190;
            EventPanel.Height = ActualHeight < 570 ? 114 : 144;
        };
        Loaded += (_, _) => _timer.Start();
        Unloaded += (_, _) => { _timer.Stop(); _probe?.Cancel(); };
    }
    internal void SetConfiguration(CertificationDocument document, string? configurationPath = null)
    {
        if (!IsServiceBoard && _configurationPath == configurationPath && _document is not null && _diagram is not null && document.Shards.Any(s => !_document.Shards.Any(old => old.Id == s.Id)))
        {
            var oldIds = _document.ServerBodies.Select(n => n.Id).ToHashSet();
            var additions = document.ServerBodies.Where(n => !oldIds.Contains(n.Id)).ToArray();
            if (additions.Length > 0)
            {
                foreach (var node in _diagram.Nodes) _layout.Move(node.Id, node.X, node.Y);
                var projected = TopologyProjection.Create(document, _snapshot);
                var nextY = _diagram.Nodes.Select(n => n.Y + TopologyCanvas.CardHeight).DefaultIfEmpty().Max() + 100;
                foreach (var group in additions.GroupBy(n => n.ShardId))
                {
                    foreach (var node in group) { var position = projected.Nodes.Single(n => n.Id == node.Id); _layout.Move(node.Id, position.X, nextY); nextY += 94; }
                    nextY += 60;
                }
            }
        }
        if (_configurationPath != configurationPath)
        {
            _hiddenPanels.Clear();
            _configurationPath = configurationPath;
            try { _layout.Load(configurationPath); _boardLayout.Load(configurationPath); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or ArgumentException) { CanvasNotice("Layout could not be loaded: " + ex.GetType().Name); }
        }
        _document = document; _autoFit = true;
        _probe?.Cancel(); ProbeResult.Text = "";
        if (_selected.HasValue && !document.ServerBodies.Any(p => p.Id == _selected)) HideDetails();
        RefreshNow(true);
    }
    internal void AttachMonitor(RuntimeMonitor? monitor)
    {
        _monitor = monitor; _sampler.Reset(); RefreshNow(true);
    }
    internal void SetHostRunning(bool running)
    {
        _hostRunning = running;
        VisualStart.IsEnabled = _document is not null && !running; VisualStop.IsEnabled = running;
        EditNodeButton.IsEnabled = EditMachineButton.IsEnabled = AddShardButton.IsEnabled = OptimizeButton.IsEnabled = _document is not null && !running;
        AddShardButton.ToolTip = running ? "Stop Cert before changing the setup." : "Create a shard with its server definitions and connections.";
        OptimizeButton.ToolTip = running ? "Stop Cert before changing the setup." : "Preview topology and binding improvements.";
    }
    internal void RefreshNow(bool force = false)
    {
        if (_document is null) { SetHostRunning(_hostRunning); return; }
        if (Paused.IsChecked == true && !force) return;
        _snapshot = _monitor?.Capture() ?? MonitorSnapshot.Empty;
        var sample = _sampler.Sample(_snapshot, DateTimeOffset.UtcNow);
        _diagram = Project();
        Graph.Model = _diagram; Graph.SelectedId = _selected;
        Chart.Points = _sampler.Points; Chart.EmptyText = _snapshot.Running ? "Waiting for a measured sample interval." : "Start Cert to collect observed metrics."; Chart.InvalidateVisual();
        var uptime = _snapshot.StartedAt.HasValue ? DateTimeOffset.UtcNow - _snapshot.StartedAt.Value : TimeSpan.Zero;
        ObservationMode.Text = Paused.IsChecked == true ? "DISPLAY PAUSED" : _snapshot.Running ? "LIVE · UPTIME " + uptime.ToString(@"hh\:mm\:ss") : "CONFIGURATION / LAST SESSION";
        var known = _diagram.Nodes.Count(p => p.Health == HealthKind.Running);
        var unknown = _diagram.Nodes.Count(p => p.Health is HealthKind.Unknown or HealthKind.Historical);
        Metrics.Text = _snapshot.Running ? $"{_snapshot.Sessions.Count} direct session(s) · {known} running · {unknown} unknown/stale" : "No live listener in this window.";
        Rates.Text = sample is null ? "IN 0.0 / OUT 0.0 KiB/s" : $"IN {sample.ReceivedKiB:0.0} / OUT {sample.SentKiB:0.0} KiB/s · {_snapshot.ApplicationMessages} app messages";
        var activeMachines = _snapshot.Machines.Values.Where(MachineFresh).ToArray();
        TelemetrySummary.Text = activeMachines.Length == 0 ? "Machine telemetry: not received" : $"{activeMachines.Length} host(s) | CPU max {Percent(activeMachines.Max(m => m.Cpu.Current))} | RAM max {Percent(activeMachines.Max(m => m.Memory.Current))}";
        RefreshDetails(); RefreshEvents(); UpdateSearch(); SetHostRunning(_hostRunning);
        if (_autoFit && !Graph.Dragging) Fit();
    }
    private DiagramModel Project()
    {
        if (!IsServiceBoard) return _layout.Apply(TopologyProjection.Create(_document!, _snapshot));
        var model = ServiceBoardProjection.Create(_document!, _snapshot);
        var panels = model.Panels.Where(p => !_hiddenPanels.Contains(p.Key)).ToArray();
        var ids = panels.SelectMany(p => p.NodeIds).ToHashSet();
        return _boardLayout.Apply(model with { Panels = panels, Nodes = model.Nodes.Where(n => ids.Contains(n.Id)).ToArray(), Edges = model.Edges.Where(e => ids.Contains(e.From) && ids.Contains(e.To)).ToArray(), Divisions = model.Divisions.Where(d => panels.Any(p => p.Division == d.Id)).ToArray() });
    }
    private void ViewChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!IsInitialized) return;
        Graph.EndNodeGesture(true); DetailsPopup.IsOpen = false; _autoFit = true; RefreshNow(true);
    }
    internal void MovePanel(string key, double x, double y)
    {
        if (_document is null) return;
        var original = ServiceBoardProjection.Create(_document, _snapshot).Panels.Single(p => p.Key == key);
        _autoFit = false; _boardLayout.Move(key, x - original.X, y - original.Y); _diagram = Project(); Graph.Model = _diagram;
    }
    internal void MoveDivision(byte id, double x, double y)
    {
        if (_document is null || _diagram is null) return;
        _autoFit = false;
        _boardLayout.MoveDivision(ServiceBoardProjection.Create(_document, _snapshot), _diagram, id, x, y);
        _diagram = Project(); Graph.Model = _diagram;
    }
    internal void MoveNode(short id, double x, double y)
    {
        if (_document is null) return;
        _autoFit = false; _layout.Move(id, x, y);
        _diagram = Project(); Graph.Model = _diagram;
    }
    internal void SaveLayout()
    {
        try { _layout.Save(); _boardLayout.Save(); LayoutStatus.Visibility = Visibility.Collapsed; }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { CanvasNotice("Layout save failed: " + ex.GetType().Name); }
    }
    internal void ResetLayout()
    {
        Graph.EndNodeGesture(true); if (IsServiceBoard) _boardLayout.Clear(); else _layout.Clear(); SaveLayout(); _autoFit = true; RefreshNow(true); CenterDiagram();
    }
    private void ResetLayoutClicked(object sender, RoutedEventArgs e) => ResetLayout();
    internal void SelectNode(short id)
    {
        if (_diagram?.Nodes.Any(p => p.Id == id) != true) return;
        if (_selected != id) { _probe?.Cancel(); ProbeResult.Text = ""; }
        _selected = id; Graph.SelectedId = id; Graph.InvalidateVisual();
        SelectedOnly.IsEnabled = true;
        PositionPopover(true);
        RefreshDetails(); RefreshEvents();
        if (_autoFit && !Graph.Dragging) Fit();
    }
    private bool MachineFresh(MachineTelemetry sample) => _snapshot.Running && _snapshot.Sessions.Any(s => s.Id == sample.SourceSession) && DateTimeOffset.UtcNow - sample.ReceivedAt < TimeSpan.FromSeconds(15);
    private static string Percent(int value) => value < 0 ? "Unavailable" : value + "%";
    internal void RemapNodeId(short oldId, short newId)
    {
        _layout.Remap(oldId, newId); if (_selected == oldId) _selected = newId;
    }
    private void SetupClicked(object sender, RoutedEventArgs e) => SetupRequested?.Invoke();
    private void OptimizeClicked(object sender, RoutedEventArgs e) => OptimizeRequested?.Invoke();
    private void HostHealthClicked(object sender, RoutedEventArgs e)
    {
        DetailsPopup.IsOpen = false;
        if (_hostHealth is not null) { _hostHealth.Activate(); return; }
        _hostHealth = new(() => (_document, _snapshot)) { Owner = Window.GetWindow(this) };
        _hostHealth.Closed += (_, _) => _hostHealth = null; _hostHealth.Show();
    }
    internal void PositionPopover(bool open = false)
    {
        var node = _diagram?.Nodes.FirstOrDefault(n => n.Id == _selected);
        if (node is null) return;
        var left = GraphPan.X + node.X * GraphScale.ScaleX;
        var top = GraphPan.Y + node.Y * GraphScale.ScaleY;
        var right = left + TopologyCanvas.CardWidth * GraphScale.ScaleX;
        if (right < 0 || left > GraphScroll.ActualWidth || top + Graph.NodeHeight(node) * GraphScale.ScaleY < 0 || top > GraphScroll.ActualHeight) { DetailsPopup.IsOpen = false; return; }
        DetailsPopup.HorizontalOffset = right + 344 < GraphScroll.ActualWidth ? right + 8 : Math.Max(0, left - 342);
        DetailsPopup.VerticalOffset = Math.Clamp(top, 0, Math.Max(0, GraphScroll.ActualHeight - 410));
        if (open && PresentationSource.FromVisual(GraphScroll) is not null) DetailsPopup.IsOpen = true;
    }
    private void RefreshDetails()
    {
        var node = _diagram?.Nodes.FirstOrDefault(p => p.Id == _selected);
        if (node is null) return;
        PositionPopover();
        SelectedTitle.Text = "#" + node.Id + " " + node.Module;
        SelectedStatus.Text = node.Status; SelectedStatus.Foreground = TopologyCanvas.HealthBrush(node.Health); Evidence.Text = node.Evidence;
        var parent = _diagram!.Nodes.FirstOrDefault(p => p.Id == node.Parent);
        var local = node.Parent is null && _snapshot.Running ? $"\nLocal listener: {_snapshot.ListenAddress}:{_snapshot.ListenPort}" : "";
        var report = node.ReportedAt.HasValue ? node.ReportedAt.Value.ToLocalTime().ToString("yyyy-MM-dd HH:mm:ss") + " (" + Math.Max(0, (DateTimeOffset.UtcNow - node.ReportedAt.Value).TotalSeconds).ToString("0.0") + "s ago)" : "Not received";
        NodeDetails.Text = $"{node.Ownership}\nMachine: {node.Machine}\nPublic: {node.PublicIp}:{node.Port}\nPrivate: {node.PrivateIp}:{node.Port}{local}\nCertifier: {(parent is null ? "Root" : "#" + parent.Id + " " + parent.Module)}\nReport: {report}\nReporter: {(node.Reporter.HasValue ? "#" + node.Reporter : "Local / not observed")}";
        if (_snapshot.Processes.TryGetValue(node.Id, out var native))
        {
            var fresh = ServiceBoardProjection.Fresh(_snapshot, native.SourceSession, native.ReceivedAt);
            NodeDetails.Text += "\n" + (fresh ? "Native probe" : "Historical probe") + $": {native.RoundTripMilliseconds:0.0} ms\nOverlap jobs: {native.OverlapJobs}";
            if (native.ReportedUserCount >= 0) NodeDetails.Text += "\n" + (node.Module == "GatewayServer" ? "Reported wait users: " : "Reported process users: ") + native.ReportedUserCount;
        }
        NodeLinks.ItemsSource = _diagram.Edges.Where(p => p.From == node.Id || p.To == node.Id)
            .Select(p => (p.Certifier ? "Certifier" : "Cord #" + p.CordId) + " · #" + p.From + " → #" + p.To + " · " + p.Status + (p.BindType.HasValue ? " · " + (p.BindType == 0 ? "public" : "private") : "")).ToArray();
        ProbeButton.IsEnabled = _probe is null;
        if (node.Health == HealthKind.Unknown && node.Parent.HasValue) Evidence.Text += " Check its parent certifier (#" + node.Parent + ") if reports are missing.";
    }
    private sealed record EventRow(string Time, string Severity, string Node, string Message);
    private void RefreshEvents()
    {
        Events.ItemsSource = _snapshot.Events.Where(p => SeverityFilter.SelectedIndex switch { 1 => p.Severity >= EventSeverity.Warning, 2 => p.Severity == EventSeverity.Error, _ => true })
            .Where(p => SelectedOnly.IsChecked != true || p.NodeId == _selected).Reverse()
            .Select(p => new EventRow(p.Time.ToLocalTime().ToString("HH:mm:ss"), p.Severity.ToString(), p.NodeId?.ToString() ?? "—", p.Message)).ToArray();
    }
    private void UpdateSearch()
    {
        Graph.Search = FindBox.Text.Trim(); Graph.InvalidateVisual();
        SearchStatus.Text = string.IsNullOrWhiteSpace(Graph.Search) ? "" : (_diagram?.Nodes.Count(Matches) ?? 0) + " match(es)";
    }
    private bool Matches(DiagramNode node) => ("#" + node.Id + " " + node.Module + " " + node.Machine + " " + node.PublicIp + " " + node.PrivateIp + " " + node.Ownership).Contains(FindBox.Text.Trim(), StringComparison.OrdinalIgnoreCase);
    private void SearchChanged(object sender, TextChangedEventArgs e) { if (IsInitialized) UpdateSearch(); }
    private void SearchKey(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.Enter || _diagram is null) return;
        var matches = _diagram.Nodes.Where(Matches).OrderBy(p => p.Id).ToArray();
        if (matches.Length == 0) return;
        var index = Array.FindIndex(matches, p => p.Id == _selected);
        var target = matches[(index + 1) % matches.Length]; SelectNode(target.Id);
        _autoFit = false; GraphPan.X = GraphScroll.ActualWidth / 2 - (target.X + TopologyCanvas.CardWidth / 2) * GraphScale.ScaleX; GraphPan.Y = GraphScroll.ActualHeight / 2 - (target.Y + TopologyCanvas.CardHeight / 2) * GraphScale.ScaleY;
    }
    private void LinesChanged(object sender, RoutedEventArgs e)
    {
        if (!IsInitialized) return;
        Graph.ShowCertifiers = CertifierLines.IsChecked == true; Graph.ShowConnections = CordLines.IsChecked == true; Graph.InvalidateVisual();
    }
    private void FilterEvents(object sender, RoutedEventArgs e) { if (IsInitialized) RefreshEvents(); }
    private void MetricChanged(object sender, SelectionChangedEventArgs e) { if (IsInitialized) { Chart.Metric = (ChartMetric)ChartMode.SelectedIndex; Chart.InvalidateVisual(); } }
    private void EventsSizeChanged(object sender, SizeChangedEventArgs e) { if (EventMessageColumn is not null) EventMessageColumn.Width = new DataGridLength(Math.Max(120, e.NewSize.Width - 220)); }
    private void PauseChanged(object sender, RoutedEventArgs e) { if (IsInitialized) { ObservationMode.Text = Paused.IsChecked == true ? "DISPLAY PAUSED · COLLECTION CONTINUES" : "LIVE / CONFIGURATION"; if (Paused.IsChecked != true) RefreshNow(true); } }
    private void StartClicked(object sender, RoutedEventArgs e) => StartRequested?.Invoke();
    private void StopClicked(object sender, RoutedEventArgs e) => StopRequested?.Invoke();
    private void EditNode(object sender, RoutedEventArgs e) { if (_selected.HasValue) EditRequested?.Invoke("serverBodies", _selected.Value); }
    private void EditMachine(object sender, RoutedEventArgs e)
    {
        var node = _document?.ServerBodies.FirstOrDefault(p => p.Id == _selected);
        if (node is not null) EditRequested?.Invoke("serverMachines", node.MachineId);
    }
    private void HideDetails()
    {
        _selected = null; Graph.SelectedId = null; SelectedOnly.IsChecked = false; SelectedOnly.IsEnabled = false; DetailsPopup.IsOpen = false; Graph.InvalidateVisual();
    }
    private void CloseDetails(object sender, RoutedEventArgs e) { HideDetails(); if (_autoFit) Fit(); }
    private void FitClicked(object sender, RoutedEventArgs e) { _autoFit = true; Fit(); CenterDiagram(); }
    private void GraphSizeChanged(object sender, SizeChangedEventArgs e) { if (_autoFit) Fit(); }
    private void FocusChanged(object sender, RoutedEventArgs e)
    {
        if (!IsInitialized) return;
        DetailsPopup.IsOpen = false; _autoFit = true;
        Dispatcher.BeginInvoke(() => { Fit(); CenterDiagram(); }, DispatcherPriority.Loaded);
    }
    private void Fit()
    {
        if (_diagram is null || GraphScroll.ActualWidth < 10 || GraphScroll.ActualHeight < 10) return;
        var zoom = Math.Clamp(Math.Min((GraphScroll.ActualWidth - 22) / _diagram.Width, (GraphScroll.ActualHeight - 22) / _diagram.Height), .2, 1.4);
        ApplyZoom(zoom); CenterDiagram();
    }
    private void CanvasNotice(string message) { LayoutStatus.Text = message; LayoutStatus.Visibility = Visibility.Visible; }
    private void CenterDiagram()
    {
        if (_diagram is null) return;
        GraphPan.X = (GraphScroll.ActualWidth - _diagram.Width * GraphScale.ScaleX) / 2;
        GraphPan.Y = (GraphScroll.ActualHeight - _diagram.Height * GraphScale.ScaleY) / 2;
    }
    private void ApplyZoom(double zoom) { GraphScale.ScaleX = GraphScale.ScaleY = Math.Clamp(zoom, .2, 2.5); ZoomLabel.Header = "View - " + (GraphScale.ScaleX * 100).ToString("0") + "%"; }
    internal void ZoomAt(double zoom, Point anchor)
    {
        _autoFit = false;
        var old = GraphScale.ScaleX;
        ApplyZoom(zoom);
        var ratio = GraphScale.ScaleX / old;
        GraphPan.X = anchor.X - (anchor.X - GraphPan.X) * ratio;
        GraphPan.Y = anchor.Y - (anchor.Y - GraphPan.Y) * ratio; PositionPopover();
    }
    private Point ViewCenter => new(GraphScroll.ActualWidth / 2, GraphScroll.ActualHeight / 2);
    private void ZoomOut(object sender, RoutedEventArgs e) => ZoomAt(GraphScale.ScaleX / 1.2, ViewCenter);
    private void ZoomIn(object sender, RoutedEventArgs e) => ZoomAt(GraphScale.ScaleX * 1.2, ViewCenter);
    private void ActualSizeClicked(object sender, RoutedEventArgs e) => ZoomAt(1, ViewCenter);
    private void GraphWheel(object sender, MouseWheelEventArgs e)
    {
        if (_panning || Graph.Dragging) return;
        ZoomAt(GraphScale.ScaleX * (e.Delta > 0 ? 1.12 : 1 / 1.12), e.GetPosition(GraphScroll)); e.Handled = true;
    }
    internal bool CanOpenCanvasMenu(Point world) => Graph.NodeAt(world) is null;
    private void CanvasMenuOpening(object sender, ContextMenuEventArgs e)
    {
        if (_panning || Graph.Dragging) { e.Handled = true; return; }
        DetailsPopup.IsOpen = false;
        var world = e.CursorLeft >= 0 ? Mouse.GetPosition(Graph) : _diagram?.Nodes.FirstOrDefault(n => n.Id == _selected) is { } selected ? new Point(selected.X + 20, selected.Y + 20) : new Point(-20, -20);
        var contextual = BuildFigureMenu(world);
        if (contextual is not null) { e.Handled = true; contextual.PlacementTarget = GraphScroll; contextual.IsOpen = true; }
        else RefreshFigureMenu();
    }
    internal void BeginPan(Point point)
    {
        DetailsPopup.IsOpen = false; _panning = true; _panMoved = false; _panStart = point; _panX = GraphPan.X; _panY = GraphPan.Y;
    }
    internal void MovePan(Point point)
    {
        if (!_panning) return;
        var delta = point - _panStart;
        if (!_panMoved && Math.Abs(delta.X) < SystemParameters.MinimumHorizontalDragDistance && Math.Abs(delta.Y) < SystemParameters.MinimumVerticalDragDistance) return;
        _panMoved = true; _autoFit = false;
        GraphPan.X = _panX + delta.X; GraphPan.Y = _panY + delta.Y;
        GraphScroll.Cursor = Cursors.SizeAll;
    }
    internal void EndPan(bool cancel = false)
    {
        if (!_panning) return;
        _panning = false;
        if (cancel) { GraphPan.X = _panX; GraphPan.Y = _panY; }
        else if (!_panMoved) HideDetails();
        GraphScroll.Cursor = Cursors.Arrow;
    }
    private void PanStarted(object sender, MouseButtonEventArgs e)
    {
        if (e.Handled || Graph.NodeAt(e.GetPosition(Graph)) is not null) return;
        GraphScroll.Focus();
        if (GraphScroll.CaptureMouse()) { BeginPan(e.GetPosition(GraphScroll)); e.Handled = true; }
    }
    private void PanMoved(object sender, MouseEventArgs e)
    {
        if (!_panning) return;
        if (e.LeftButton != MouseButtonState.Pressed) { EndPan(true); GraphScroll.ReleaseMouseCapture(); return; }
        MovePan(e.GetPosition(GraphScroll)); e.Handled = true;
    }
    private void PanEnded(object sender, MouseButtonEventArgs e)
    {
        if (!_panning) return;
        EndPan(); GraphScroll.ReleaseMouseCapture(); e.Handled = true;
    }
    private void PanCaptureLost(object sender, MouseEventArgs e) => EndPan(true);
    private void CanvasKey(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape && _panning) { EndPan(true); GraphScroll.ReleaseMouseCapture(); e.Handled = true; return; }
        if (_panning || Graph.Dragging) return;
        if (e.Key == Key.Home) { FitClicked(sender, e); e.Handled = true; }
        if ((Keyboard.Modifiers & ModifierKeys.Control) == 0) return;
        if (e.Key is Key.Add or Key.OemPlus) { ZoomIn(sender, e); e.Handled = true; }
        if (e.Key is Key.Subtract or Key.OemMinus) { ZoomOut(sender, e); e.Handled = true; }
        if (e.Key is Key.D0 or Key.NumPad0) { ActualSizeClicked(sender, e); e.Handled = true; }
    }
    private void CopyStartup(object sender, RoutedEventArgs e)
    {
        if (_diagram is null) return;
        try { Clipboard.SetText(TopologyProjection.StartupOrder(_diagram)); SearchStatus.Text = "Configuration startup order copied."; } catch { SearchStatus.Text = "Clipboard is busy. Try again."; }
    }
    private async void Probe(object sender, RoutedEventArgs e)
    {
        var node = _diagram?.Nodes.FirstOrDefault(p => p.Id == _selected); if (node is null) return;
        _probe?.Cancel(); var cancellation = new CancellationTokenSource(TimeSpan.FromSeconds(2)); _probe = cancellation; ProbeButton.IsEnabled = false; ProbeResult.Text = "Connecting…";
        var address = node.Parent is null && _snapshot.Running ? _snapshot.ListenAddress! : node.PublicIp;
        var port = node.Parent is null && _snapshot.Running ? _snapshot.ListenPort!.Value : node.Port;
        if (address == "0.0.0.0") address = "127.0.0.1";
        var watch = Stopwatch.StartNew();
        try
        {
            using var client = new TcpClient(AddressFamily.InterNetwork);
            await client.ConnectAsync(IPAddress.Parse(address), port, cancellation.Token);
            if (_selected == node.Id && !cancellation.IsCancellationRequested) ProbeResult.Text = $"TCP reachable in {watch.ElapsedMilliseconds} ms. This checks reachability, not module health.";
        }
        catch (OperationCanceledException) { if (_selected == node.Id) ProbeResult.Text = "TCP check timed out or was cancelled. Node status is unchanged."; }
        catch (SocketException ex) { if (_selected == node.Id) ProbeResult.Text = "TCP check: " + ex.SocketErrorCode + ". Node status is unchanged."; }
        finally { cancellation.Dispose(); if (ReferenceEquals(_probe, cancellation)) _probe = null; ProbeButton.IsEnabled = true; }
    }
    internal void ExportDiagram(string path)
    {
        if (_diagram is null) return;
        var width = (int)Math.Ceiling(_diagram.Width); var height = (int)Math.Ceiling(_diagram.Height);
        if ((long)width * height > 40000000) throw new InvalidOperationException("Diagram is too large to export at full resolution.");
        var bitmap = new RenderTargetBitmap(width, height, 96, 96, System.Windows.Media.PixelFormats.Pbgra32); bitmap.Render(Graph.CreateDrawing());
        var encoder = new PngBitmapEncoder(); encoder.Frames.Add(BitmapFrame.Create(bitmap)); using var file = File.Create(path); encoder.Save(file);
    }
    private void SavePng(object sender, RoutedEventArgs e)
    {
        if (_diagram is null) return;
        var dialog = new SaveFileDialog { Title = "Export topology image", Filter = "PNG image|*.png", FileName = "cert-topology.png" };
        if (dialog.ShowDialog() == true) { try { ExportDiagram(dialog.FileName); SearchStatus.Text = "Topology image exported."; } catch (Exception ex) { SearchStatus.Text = "Export failed: " + ex.GetType().Name; } }
    }
    private void SaveDiagnostics(object sender, RoutedEventArgs e)
    {
        if (_document is null) return;
        var dialog = new SaveFileDialog { Title = "Save diagnostic snapshot", Filter = "JSON diagnostics|*.json", FileName = "cert-diagnostics.json" };
        if (dialog.ShowDialog() == true) { try { File.WriteAllText(dialog.FileName, DiagnosticReport.Create(_document, _snapshot, _sampler.Points).ToJsonString(new JsonSerializerOptions { WriteIndented = true })); SearchStatus.Text = "Diagnostic snapshot saved without database connection settings."; } catch (Exception ex) { SearchStatus.Text = "Export failed: " + ex.GetType().Name; } }
    }
}
