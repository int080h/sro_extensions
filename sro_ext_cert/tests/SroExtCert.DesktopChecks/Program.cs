using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text.Json.Nodes;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using System.Windows.Input;
using SroExtCert.Configuration;
using SroExtCert.Storage;
using SroExtCert.Desktop;
using SroExtCert.Desktop.Editing;
using SroExtCert.Desktop.Services;
using SroExtCert.Editing;
using SroExtCert.Monitoring;

internal static class DesktopChecks
{
    private static int _checks;
    [STAThread]
    private static int Main(string[] args)
    {
        if (args.Length is not (2 or 3)) { Console.Error.WriteLine("Usage: UI checks <example-json> <render-directory> [preview-config]"); return 2; }
        var scratch = Path.Combine(Path.GetTempPath(), "sro-cert-ui-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(scratch); Directory.CreateDirectory(args[1]);
        try
        {
            SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
            var app = new App(); app.InitializeComponent();
            var path = Path.Combine(scratch, "certification.json"); File.Copy(args[0], path);
            var dialogs = new TestDialogs();
            var window = new MainWindow(path, dialogs);
            window.RaiseEvent(new RoutedEventArgs(FrameworkElement.LoadedEvent));
            window.Visual.RefreshNow(true);
            Render((FrameworkElement)window.Content, Path.Combine(args[1], "visualizer-config.png"), 1340, 900);
            Assert(window.Visual.Diagram?.Nodes.Count == 5 && window.Visual.Diagram.Nodes.All(p => p.Health == HealthKind.Unknown), "Visualizer opens with honest configuration-only states");
            Assert(window.Visual.IsServiceBoard && window.Visual.Diagram!.Panels.Count > 0, "Overview starts with categorized service panels");
            var commonPanel = window.Visual.Diagram!.Panels.Single(p => p.Kind == ServicePanelKind.Common);
            var originalMemberPositions = window.Visual.Diagram.Nodes.Where(n => commonPanel.NodeIds.Contains(n.Id)).ToDictionary(n => n.Id, n => (n.X, n.Y));
            var groupNode = window.Visual.Diagram.Nodes.First(n => commonPanel.NodeIds.Contains(n.Id));
            window.Visual.Graph.BeginNodeGesture(groupNode.Id, new Point(groupNode.X, groupNode.Y), new Point(100,100));
            window.Visual.Graph.MoveNodeGesture(new Point(groupNode.X + 80, groupNode.Y + 40), new Point(180,140)); window.Visual.Graph.EndNodeGesture();
            Assert(window.Visual.Diagram.Nodes.Where(n => originalMemberPositions.ContainsKey(n.Id)).All(n => n.X == originalMemberPositions[n.Id].X + 80 && n.Y == originalMemberPositions[n.Id].Y + 40), "Service panel drag moves all its members together");
            Assert(File.Exists(path + ".board-layout.json"), "Service board arrangement is saved independently of topology positions");
            var restoredBoard = new SroExtCert.Desktop.Visualization.ServiceBoardLayout(); restoredBoard.Load(path);
            var restoredModel = restoredBoard.Apply(ServiceBoardProjection.Create(JsonSerializer.Deserialize<CertificationDocument>(File.ReadAllText(path), JsonCertificationStore.JsonOptions)!, MonitorSnapshot.Empty));
            Assert(restoredModel.Panels.Single(p => p.Key == commonPanel.Key).X == commonPanel.X + 80, "Service category positions reload from their sidecar");
            window.Visual.RefreshNow(true); Assert(window.Visual.Diagram.Panels.Single(p => p.Key == commonPanel.Key).X == commonPanel.X + 80, "Live refresh preserves a moved service panel");
            var divisionHeading = window.Visual.Diagram.Divisions.Single();
            var divisionPanels = window.Visual.Diagram.Panels.Where(p => p.Division == divisionHeading.Id).ToArray();
            Assert(divisionHeading.X == divisionPanels.Min(p => p.X) && divisionHeading.Y == divisionPanels.Min(p => p.Y) - 30, "Division heading follows the current panel bounds");
            window.Visual.Graph.BeginDivisionGesture(divisionHeading.Id, new Point(divisionHeading.X, divisionHeading.Y), new Point(100,100));
            window.Visual.Graph.MoveNodeGesture(new Point(divisionHeading.X + 120, divisionHeading.Y + 90), new Point(220,190)); window.Visual.Graph.EndNodeGesture();
            Assert(divisionPanels.All(p => window.Visual.Diagram.Panels.Single(n => n.Key == p.Key) is var moved && moved.X == p.X + 120 && moved.Y == p.Y + 90), "Dragging the division heading moves all category panels together");
            var boardBasis = ServiceBoardProjection.Create(JsonSerializer.Deserialize<CertificationDocument>(File.ReadAllText(path), JsonCertificationStore.JsonOptions)!, MonitorSnapshot.Empty);
            var collisionLayout = new SroExtCert.Desktop.Visualization.ServiceBoardLayout();
            foreach (var category in boardBasis.Panels) collisionLayout.Move(category.Key, 300 - category.X, 80 - category.Y);
            var repairedBoard = collisionLayout.Apply(boardBasis);
            Assert(repairedBoard.Panels.All(p => repairedBoard.Panels.Where(q => p.Key != q.Key).All(q => !new Rect(p.X - 9, p.Y - 9, p.Width + 18, p.Height + 18).IntersectsWith(new Rect(q.X, q.Y, q.Width, q.Height)))), "Overlapping saved panel positions are repaired with a gap");
            Assert(repairedBoard.Panels.All(p => p.NodeIds.All(id => repairedBoard.Nodes.Single(n => n.Id == id) is var member && member.Y + ServiceBoardGeometry.CardHeight(member.Module) <= p.Y + p.Height - 18)), "Taller RTT cards remain fully inside their category panel");
            window.Visual.Graph.Model = repairedBoard;
            Render(window.Visual.Graph, Path.Combine(args[1], "service-board-repaired.png"), (int)repairedBoard.Width, (int)repairedBoard.Height);
            window.Visual.ResetLayout();
            var shardFigure = window.Visual.Diagram!.Panels.Single(p => p.Kind == ServicePanelKind.Shard);
            var shardMenu = window.Visual.BuildFigureMenu(new Point(shardFigure.X + 10, shardFigure.Y + 10))!;
            Assert(shardMenu.Items.OfType<MenuItem>().Any(i => (string?)i.Header == "Change name / maximum users…"), "Shard figure context menu exposes its guided editor");
            Assert(shardMenu.Items.OfType<MenuItem>().Any(i => ((string?)i.Header)?.StartsWith("Launch processes") == true && !i.IsEnabled && i.ToolTip is string), "Unverified management commands are disabled with a reason");
            var serverFigure = window.Visual.Diagram.Nodes.First(n => shardFigure.NodeIds.Contains(n.Id));
            var serverMenu = window.Visual.BuildFigureMenu(new Point(serverFigure.X + 10, serverFigure.Y + 10))!;
            Assert(serverMenu.Items.OfType<MenuItem>().Any(i => (string?)i.Header == "Probe endpoint"), "Right-clicking a server exposes endpoint and details actions");
            Assert(window.Visual.BuildFigureMenu(new Point(-20, -20)) is null, "Empty space keeps the view context menu");
            var machineFigure = window.Visual.Diagram.Panels.First(p => p.Kind == ServicePanelKind.Machine);
            Assert(window.Visual.BuildFigureMenu(new Point(machineFigure.X + 10, machineFigure.Y + 10))!.Items.OfType<MenuItem>().Any(i => (string?)i.Header == "Edit machine…"), "Machine header menu opens its machine editor");
            window.Visual.SetHostRunning(true);
            Assert(window.Visual.BuildFigureMenu(new Point(shardFigure.X + 10, shardFigure.Y + 10))!.Items.OfType<MenuItem>().Any(i => (string?)i.Header == "Change name / maximum users…" && !i.IsEnabled), "Context editing respects the running Cert lock");
            window.Visual.SetHostRunning(false);
            Render(shardMenu, Path.Combine(args[1], "shard-context-menu.png"), 360, 570);
            window.Visual.HideFigure(shardFigure.Key);
            Assert(window.Visual.Diagram!.Panels.All(p => p.Key != shardFigure.Key) && window.Visual.Diagram.Nodes.All(n => !shardFigure.NodeIds.Contains(n.Id)), "Hide figure removes only its visual panel and cards");
            window.Visual.ShowAllFigures();
            Assert(window.Visual.Diagram!.Panels.Any(p => p.Key == shardFigure.Key), "Show all restores hidden figures without editing configuration");
            window.Visual.Chart.ToggleSeries("Overlap jobs"); Assert(window.Visual.Chart.HiddenSeries.Contains("Overlap jobs"), "Metric legend can disable an individual series"); window.Visual.Chart.ToggleSeries("Overlap jobs");
            window.Visual.ViewMode.SelectedIndex = 1;
            var card = window.Visual.Diagram!.Nodes.Single(n => n.Id == 4);
            var graph = window.Visual.Graph;
            graph.BeginNodeGesture(4, new Point(card.X + 20, card.Y + 10), new Point(100, 100));
            graph.MoveNodeGesture(new Point(card.X + 21, card.Y + 10), new Point(101, 100));
            Assert(!graph.Dragging, "Small pointer movement remains a click");
            graph.MoveNodeGesture(new Point(card.X + 120, card.Y + 70), new Point(150, 130));
            Assert(graph.Dragging && window.Visual.Diagram.Nodes.Single(n => n.Id == 4).X == card.X + 100, "Dragging uses world coordinates at non-unit zoom");
            window.Visual.RefreshNow(true);
            Assert(window.Visual.Diagram.Nodes.Single(n => n.Id == 4).Y == card.Y + 60, "Monitor refresh preserves an in-progress card drag");
            graph.EndNodeGesture();
            Assert(File.Exists(path + ".layout.json"), "Drop persists a presentation sidecar");
            var layout = new SroExtCert.Desktop.Visualization.TopologyLayout(); layout.Load(path);
            Assert(layout.Apply(window.Visual.Diagram).Nodes.Single(n => n.Id == 4).X == card.X + 100, "Saved card position reloads");
            graph.BeginNodeGesture(4, new Point(card.X + 100, card.Y + 60), new Point(100,100));
            graph.MoveNodeGesture(new Point(card.X + 200, card.Y + 160), new Point(200,200)); graph.EndNodeGesture(true);
            Assert(window.Visual.Diagram.Nodes.Single(n => n.Id == 4).X == card.X + 100, "Escape or lost capture restores original position");
            Render((FrameworkElement)window.Content, Path.Combine(args[1], "visualizer-dragged.png"), 1340, 900);
            window.Visual.ResetLayout();
            Assert(window.Visual.Diagram.Nodes.Single(n => n.Id == 4).X == card.X, "Reset restores automatic layout");
            Assert(File.ReadAllBytes(path).SequenceEqual(File.ReadAllBytes(args[0])), "Dragging leaves certification JSON unchanged");
            var view = window.Visual;
            Assert(window.StatusBanner.Visibility == Visibility.Collapsed && view.LayoutStatus.Visibility == Visibility.Collapsed, "Canvas opens without explanation strips or success notices");
            Assert(window.Navigation.Items.Count == 10 && !window.Navigation.Items.Contains("Topology visualizer") && window.PageTitle.Text == "Overview", "Overview combines the graph and service settings in one page");
            view.ZoomAt(2.5, new Point(400, 250));
            Render((FrameworkElement)window.Content, Path.Combine(args[1], "overview-zoomed.png"), 1340, 900);
            Assert(VisualTreeHelper.GetClip(view.Graph) is null && VisualTreeHelper.GetClip(view.GraphSurface) is null, "Zoomed graph and camera surface have no internal layout clip");
            var visibleCard = view.Diagram!.Nodes.Last();
            var renderPoint = new Point(600, 220);
            view.GraphPan.X = renderPoint.X - visibleCard.X * view.GraphScale.ScaleX;
            view.GraphPan.Y = renderPoint.Y - visibleCard.Y * view.GraphScale.ScaleY;
            Render((FrameworkElement)window.Content, Path.Combine(args[1], "overview-zoomed-panned.png"), 1340, 900);
            var actualPoint = view.Graph.TranslatePoint(new Point(visibleCard.X, visibleCard.Y), view.GraphScroll);
            Assert(Math.Abs(actualPoint.X - renderPoint.X - 1) < 2 && Math.Abs(actualPoint.Y - renderPoint.Y - 1) < 2, "Max-zoom render maps distant cards through the camera without an intermediate cropped surface");
            view.FitMenu.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            var originalPan = new Point(view.GraphPan.X, view.GraphPan.Y);
            view.BeginPan(new Point(100, 100)); view.MovePan(new Point(240, 180)); view.EndPan();
            Assert(Math.Abs(view.GraphPan.X - originalPan.X - 140) < .001 && Math.Abs(view.GraphPan.Y - originalPan.Y - 80) < .001, "Dragging empty space moves the whole fitted diagram without scrollbar limits");
            view.RefreshNow(true);
            Assert(Math.Abs(view.GraphPan.X - originalPan.X - 140) < .001, "Live refresh preserves the panned camera");
            view.BeginPan(new Point(100, 100)); view.MovePan(new Point(-400, -300)); view.EndPan(true);
            Assert(Math.Abs(view.GraphPan.X - originalPan.X - 140) < .001, "Escape restores the camera after cancelled background drag");
            var anchor = new Point(300, 200); var worldX = (anchor.X - view.GraphPan.X) / view.GraphScale.ScaleX;
            view.ZoomAt(1.7, anchor);
            Assert(Math.Abs((anchor.X - view.GraphPan.X) / view.GraphScale.ScaleX - worldX) < .001, "Zoom keeps the world point under its anchor stationary");
            var menuNode = view.Diagram!.Nodes[0];
            Assert(!view.CanOpenCanvasMenu(new Point(menuNode.X + 30, menuNode.Y + 30)) && view.CanOpenCanvasMenu(new Point(-20,-20)), "View context menu is available on empty canvas and suppressed over cards");
            Assert(view.CanvasMenu.Items.OfType<MenuItem>().Any(m => m == view.FitMenu) && view.CanvasMenu.Items.OfType<MenuItem>().Any(m => m == view.CordLines), "Right-click menu owns view and link controls");
            view.ZoomInMenu.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            Assert(view.GraphScale.ScaleX > 1.7, "Context-menu zoom action is wired");
            view.FitMenu.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            Assert(view.GraphScale.ScaleX < 1.7 && Math.Abs(view.GraphPan.X - (view.GraphScroll.ActualWidth - view.Diagram.Width * view.GraphScale.ScaleX) / 2) < .001, "Fit menu recenters all servers");
            Render((FrameworkElement)window.Content, Path.Combine(args[1], "visualizer-canvas.png"), 1340, 900);
            Render(view.CanvasMenu, Path.Combine(args[1], "visualizer-context-menu.png"), 290, 450);
            window.Visual.SelectNode(4);
            Assert(window.Visual.SelectedTitle.Text.Contains("FarmManager"), "Selecting a graph node populates details");
            Click(window.Visual.EditNodeButton);
            Assert(window.PageTitle.Text == "Server nodes" && window.FormTitle.Text == "Edit #4", "Graph links to the selected guided node editor");
            window.Navigation.SelectedIndex = 0;
            var monitor = new RuntimeMonitor(); monitor.Started(1, "127.0.0.1", 32000);
            var reporter = Guid.NewGuid(); monitor.Opened(reporter, "127.0.0.1"); monitor.Certified(reporter, 2);
            monitor.NodeReported(2, 5, reporter, 2); monitor.NodeReported(4, 6, reporter, 2); monitor.CordReported(1, 2, reporter, 2);
            monitor.ProcessReported(new(2, DateTimeOffset.UtcNow, reporter, 2, 14, 3, 25));
            monitor.MachineReported(new(3, DateTimeOffset.UtcNow, reporter, 2, new(12, 5, 30, 15), new(58, 54, 60, 56), 2, new[] { new PercentSample(4, 1, 7, 5), new PercentSample(20, 2, 30, 12) }));
            window.Visual.AttachMonitor(monitor); window.Visual.SelectNode(4);
            var sampleTime = DateTimeOffset.UtcNow;
            window.Visual.Chart.Points = Enumerable.Range(0, 30).Select(i => new TrafficPoint(sampleTime.AddSeconds(i), 2 + Math.Sin(i / 3d), 1 + Math.Cos(i / 4d), 1, 2)).ToArray();
            window.Visual.Chart.InvalidateVisual();
            Render((FrameworkElement)window.Content, Path.Combine(args[1], "visualizer-synthetic-live.png"), 1340, 900);
            window.Visual.ViewMode.SelectedIndex = 0;
            Render((FrameworkElement)window.Content, Path.Combine(args[1], "service-board-live.png"), 1340, 900);
            Assert(window.Visual.Diagram!.Panels.Any(p => p.Kind == ServicePanelKind.Machine && p.Metrics.Any(m => m.Contains("CPU 12%"))), "Machine telemetry is visible directly in the service board");
            window.Visual.ChartMode.SelectedIndex = 4; Render(window.Visual.Chart, Path.Combine(args[1], "metrics-host-utilization.png"), 950, 170);
            window.Visual.ChartMode.SelectedIndex = 5; Render(window.Visual.Chart, Path.Combine(args[1], "metrics-probe-rtt.png"), 950, 170);
            window.Visual.ChartMode.SelectedIndex = 3; window.Visual.ViewMode.SelectedIndex = 1;
            var healthDocument = JsonSerializer.Deserialize<CertificationDocument>(File.ReadAllText(path), JsonCertificationStore.JsonOptions)!;
            var hostHealth = new SroExtCert.Desktop.Visualization.MachineHealthWindow(() => (healthDocument, monitor.Capture())); hostHealth.RefreshNow();
            Assert(hostHealth.Hosts.Items.Count == 1 && hostHealth.CoreDetails.Text.Contains("Host CPU: 12%") && hostHealth.CoreDetails.Text.Contains("Core 1:"), "Dedicated host health view shows machine-wide CPU, RAM and core data");
            Render((FrameworkElement)hostHealth.Content, Path.Combine(args[1], "host-health.png"), 840, 650);
            Assert(window.Visual.FindName("MachineStats") is null, "Node popover does not misrepresent host health as process telemetry");
            var graphWidth = window.Visual.GraphScroll.ActualWidth; var scaleBeforeSelection = window.Visual.GraphScale.ScaleX;
            window.Visual.SelectNode(2);
            Assert(window.Visual.GraphScroll.ActualWidth == graphWidth && window.Visual.GraphScale.ScaleX == scaleBeforeSelection, "Selecting a node keeps the canvas width and camera unchanged");
            window.Visual.SelectNode(4);
            Render(window.Visual.Details, Path.Combine(args[1], "node-popover.png"), 338, 418);
            Assert(window.Visual.SelectedStatus.Text == "Overloaded" && window.Visual.Evidence.Text.Contains("node #2"), "Live node state identifies its reporter");
            window.Visual.SeverityFilter.SelectedIndex = 1;
            Assert(window.Visual.Events.Items.Count > 0, "Warning filter includes overload event");
            window.Visual.FindBox.Text = "FarmManager";
            Assert(window.Visual.SearchStatus.Text.StartsWith("1 match"), "Search identifies the matching graph node");
            window.Visual.CordLines.IsChecked = true;
            Assert(window.Visual.Graph.ShowConnections, "Connection layer can be enabled");
            window.Visual.ChartMode.SelectedIndex = 1; Assert(window.Visual.Chart.Metric == SroExtCert.Desktop.Visualization.ChartMetric.DirectSessions, "Chart switches to observed session history"); window.Visual.ChartMode.SelectedIndex = 0;
            window.Visual.ExportDiagram(Path.Combine(args[1], "topology-export.png"));
            Assert(File.Exists(Path.Combine(args[1], "topology-export.png")), "Full topology can be exported");
            monitor.Closed(reporter); window.Visual.RefreshNow(true);
            hostHealth.RefreshNow(); Assert(hostHealth.CoreDetails.Text.Contains("Stale / historical"), "Host health labels disconnected measurements historical");
            Assert(window.Visual.SelectedStatus.Text.Contains("stale"), "Disconnected reporter makes child status historical");
            window.Visual.AttachMonitor(null); window.Visual.FindBox.Text = ""; window.Visual.SeverityFilter.SelectedIndex = 0;
            window.Navigation.SelectedIndex = 0;
            Render((FrameworkElement)window.Content, Path.Combine(args[1], "overview.png"), 1124, 820);
            Assert(window.ShardCount.Text == "1" && window.NodeCount.Text == "5", "Overview counts");
            Assert(window.Visual.VisualStart.IsEnabled && !window.Visual.VisualStop.IsEnabled, "Service stopped by default");
            window.Navigation.SelectedIndex = window.Navigation.Items.IndexOf("Shards"); window.Records.SelectedIndex = 0;
            Render((FrameworkElement)window.Content, Path.Combine(args[1], "shard-editor.png"), 1124, 820);
            var id = Field(window, "ID"); Assert(!id.IsReadOnly, "Existing ID can be changed with cascading references");
            id.Text = "22"; Click(window.ApplyButton);
            Assert(window.FormError.Text == "" && window.Visual.Diagram!.Nodes.Where(n => n.Module == "SR_ShardManager").All(n => n.Shard == 22), "Guided ID edit updates the shard's server references");
            Field(window, "ID").Text = "1"; Click(window.ApplyButton);
            var capacity = Field(window, "Player limit");
            capacity.Text = "0"; Click(window.ApplyButton);
            Assert(!string.IsNullOrWhiteSpace(window.FormError.Text), "Invalid guided field displays inline error");
            capacity.Text = "222"; Click(window.ApplyButton);
            Assert(window.FormError.Text == "" && window.FileLabel.Text.Contains("Unsaved"), "Valid form stages draft");
            Click(window.SaveButton);
            PumpUntil(() => window.StatusText.Text.Contains("Configuration saved"));
            Assert(dialogs.Reviews == 1, "Save requires review");
            Assert(JsonNode.Parse(File.ReadAllText(path))!["shards"]![0]!["maxUser"]!.GetValue<int>() == 222, "GUI saves edited capacity");
            Assert(Directory.GetFiles(Path.Combine(scratch, "backups")).Length == 1, "GUI save creates backup");
            window.Navigation.SelectedIndex = window.Navigation.Items.IndexOf("Server nodes"); window.Records.SelectedIndex = 1;
            Render((FrameworkElement)window.Content, Path.Combine(args[1], "node-editor.png"), 1124, 820);
            Assert(window.FieldPanel.Children.OfType<ComboBox>().Count() == 6, "Node relationships use guided dropdowns");
            Assert(window.FieldPanel.Children.OfType<ComboBox>().Any(p => p.Items.Cast<ReferenceChoice>().Any(c => c.Label.Contains("Certification"))), "Relationship labels name existing records");
            window.Navigation.SelectedIndex = 0;
            var reservation = new TcpListener(IPAddress.Loopback, 0); reservation.Start(); var port = ((IPEndPoint)reservation.LocalEndpoint).Port; reservation.Stop();
            window.ListenPort.Text = port.ToString(); Click(window.Visual.VisualStart);
            PumpUntil(() => window.Visual.VisualStop.IsEnabled);
            Assert(!window.SaveButton.IsEnabled && !window.OpenButton.IsEnabled, "Running GUI locks file editing");
            Assert(!window.Visual.AddShardButton.IsEnabled && !window.Visual.OptimizeButton.IsEnabled, "Active service configuration cannot be changed by setup tools");
            window.Navigation.SelectedIndex = 0; window.Visual.RefreshNow(true); window.Visual.SelectNode(1);
            var runningCard = window.Visual.Diagram!.Nodes.Single(n => n.Id == 2);
            window.Visual.Graph.BeginNodeGesture(2, new Point(runningCard.X, runningCard.Y), new Point(100, 100));
            window.Visual.Graph.MoveNodeGesture(new Point(runningCard.X + 80, runningCard.Y + 50), new Point(180, 150)); window.Visual.Graph.EndNodeGesture(); window.Visual.RefreshNow(true);
            Assert(window.Visual.Diagram.Nodes.Single(n => n.Id == 2).X == runningCard.X + 80 && window.Visual.VisualStop.IsEnabled, "Card dragging works while the GUI Cert is running");
            Assert(window.Visual.Snapshot.Running && window.Visual.Snapshot.ListenPort == port, "Visualizer observes the real GUI listener and override port");
            Click(window.Visual.ProbeButton); PumpUntil(() => window.Visual.ProbeResult.Text.Contains("TCP reachable"));
            Assert(window.Visual.ProbeResult.Text.Contains("not module health"), "TCP probe is clearly separated from server health");
            window.Navigation.SelectedIndex = 0;
            Render((FrameworkElement)window.Content, Path.Combine(args[1], "running.png"), 1124, 820);
            Click(window.Visual.VisualStop); PumpUntil(() => window.Visual.VisualStart.IsEnabled);
            Assert(window.SaveButton.IsEnabled && window.ServiceState.Text.Contains("Stopped"), "Stop releases editing");
            Assert(dialogs.Errors.Count == 0, "GUI flow has no unexpected errors");
            var review = new ReviewDialog(["Shards #1 · Player limit: 100 → 222"], path);
            Render((FrameworkElement)review.Content, Path.Combine(args[1], "review.png"), 672, 430);
            var connection = new ConnectionDialog("Server=fixture;Database=fixture;UID=test;PWD=masked-fixture-password;");
            Render((FrameworkElement)connection.Content, Path.Combine(args[1], "connection.png"), 452, 560);
            Assert(connection.Content is StackPanel panel && panel.Children.OfType<PasswordBox>().Single().Password == "masked-fixture-password", "Connection editor uses a masked password control");
            var setupDocument = JsonNode.Parse(File.ReadAllText(args[0]))!.AsObject();
            var wizard = new ShardSetupDialog(setupDocument);
            Assert(wizard.BuildPreview() && wizard.Plan!.Proposed["shards"]!.AsArray().OfType<JsonObject>().Any(s => s["maxUser"]!.GetValue<int>() == 500), "Shard wizard defaults to a valid 500-user setup preview");
            Render((FrameworkElement)wizard.Content, Path.Combine(args[1], "shard-setup.png"), 780, 790);
            wizard.Capacity.Text = "600"; Assert(wizard.Plan is null, "Changing wizard input invalidates its old preview");
            Assert(wizard.BuildPreview(), "Wizard can rebuild its changed setup");
            wizard.Capacity.Text = "500"; Assert(wizard.BuildPreview(), "Wizard rebuilds the requested 500-user setup");
            var setupPath = Path.Combine(scratch, "setup.json"); File.WriteAllText(setupPath, setupDocument.ToJsonString());
            var setupWindow = new MainWindow(setupPath, new TestDialogs()); setupWindow.RaiseEvent(new RoutedEventArgs(FrameworkElement.LoadedEvent));
            setupWindow.Visual.ViewMode.SelectedIndex = 1;
            var previousPositions = setupWindow.Visual.Diagram!.Nodes.ToDictionary(n => n.Id, n => (n.X, n.Y));
            setupWindow.ApplySetupPlan(wizard.Plan!);
            Assert(setupWindow.ShardCount.Text == "2" && setupWindow.FileLabel.Text.Contains("Unsaved"), "Applying setup updates the draft without saving automatically");
            Assert(setupWindow.Visual.Diagram!.Nodes.Where(n => previousPositions.ContainsKey(n.Id)).All(n => previousPositions[n.Id] == (n.X, n.Y)), "Adding a shard preserves existing server positions");
            Render((FrameworkElement)setupWindow.Content, Path.Combine(args[1], "overview-two-shards.png"), 1340, 900);
            Click(setupWindow.SaveButton); PumpUntil(() => setupWindow.StatusText.Text.Contains("Configuration saved"));
            Assert(JsonNode.Parse(File.ReadAllText(setupPath))!["shards"]!.AsArray().Count == 2 && File.Exists(setupPath + ".layout.json"), "Reviewed setup saves a complete new shard and its layout");
            var optimizer = new ConfigurationPlanDialog(ConfigurationPlanner.Optimize(setupDocument));
            Render((FrameworkElement)optimizer.Content, Path.Combine(args[1], "optimize-setup.png"), 800, 560);
            var wheelZoom = window.Visual.GraphScale.ScaleX;
            var wheel = new MouseWheelEventArgs(Mouse.PrimaryDevice, Environment.TickCount, 120) { RoutedEvent = Mouse.PreviewMouseWheelEvent };
            window.Visual.GraphScroll.RaiseEvent(wheel);
            Assert(wheel.Handled && window.Visual.GraphScale.ScaleX > wheelZoom, "Plain mouse wheel zooms without requiring Control");
            if (args.Length == 3)
            {
                var before = File.ReadAllBytes(args[2]);
                var actual = new MainWindow(args[2], new TestDialogs()); actual.RaiseEvent(new RoutedEventArgs(FrameworkElement.LoadedEvent)); actual.Visual.RefreshNow(true);
                Render((FrameworkElement)actual.Content, Path.Combine(args[1], "visualizer-configured-servers.png"), 1340, 900);
                Render((FrameworkElement)actual.Content, Path.Combine(args[1], "overview-compact.png"), 1100, 740);
                Assert(actual.Visual.FindBox.ActualWidth >= 160 && actual.Visual.GraphScroll.ActualHeight > 100, "Compact dashboard keeps search and a usable graph viewport");
                actual.Visual.FocusView.IsChecked = true;
                Render((FrameworkElement)actual.Content, Path.Combine(args[1], "overview-focus.png"), 1440, 940);
                Assert(actual.Visual.TelemetryPanel.Visibility == Visibility.Collapsed && actual.Visual.EventPanel.Visibility == Visibility.Collapsed && actual.Visual.GraphScroll.ActualHeight > 500, "Focus view dedicates the dashboard to the service board");
                actual.Visual.FocusView.IsChecked = false;
                Render((FrameworkElement)actual.Content, Path.Combine(args[1], "overview-wide.png"), 1600, 1000);
                Assert(actual.Visual.TelemetryPanel.Visibility == Visibility.Visible && actual.Visual.EventPanel.Visibility == Visibility.Visible, "Leaving focus view restores monitoring surfaces");
                var actualWizard = new ShardSetupDialog(JsonNode.Parse(File.ReadAllText(args[2]))!.AsObject());
                Assert(actualWizard.BuildPreview(), "500-user setup preview builds from the deployed topology template");
                Render((FrameworkElement)actualWizard.Content, Path.Combine(args[1], "shard-setup-configured.png"), 780, 790);
                Assert(before.SequenceEqual(File.ReadAllBytes(args[2])), "Rendering real topology is read-only");
            }
            Console.WriteLine($"PASS: {_checks} WPF component checks. Screens rendered to {args[1]}");
            return 0;
        }
        catch (Exception ex) { Console.Error.WriteLine(ex); return 1; }
        finally { Directory.Delete(scratch, recursive: true); }
    }
    private static TextBox Field(MainWindow window, string label) => window.FieldPanel.Children.OfType<TextBox>().Single(p => AutomationProperties.GetName(p) == label);
    private static void Click(Button button) => button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
    private static void Assert(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); _checks++; }
    private static void PumpUntil(Func<bool> condition)
    {
        var deadline = DateTime.UtcNow.AddSeconds(5);
        while (!condition() && DateTime.UtcNow < deadline) { Dispatcher.CurrentDispatcher.Invoke(() => { }, DispatcherPriority.ApplicationIdle); Thread.Sleep(10); }
        Assert(condition(), "Asynchronous UI operation completed");
    }
    private static void Render(FrameworkElement content, string path, double width, double height)
    {
        content.Measure(new Size(width, height)); content.Arrange(new Rect(0, 0, width, height)); content.UpdateLayout();
        var bitmap = new RenderTargetBitmap((int)width, (int)height, 96, 96, PixelFormats.Pbgra32);
        var background = new DrawingVisual(); using (var drawing = background.RenderOpen()) drawing.DrawRectangle(Brushes.White, null, new Rect(0, 0, width, height));
        bitmap.Render(background); bitmap.Render(content);
        var encoder = new PngBitmapEncoder(); encoder.Frames.Add(BitmapFrame.Create(bitmap)); using var file = File.Create(path); encoder.Save(file);
    }
    private sealed class TestDialogs : IManagerDialogs
    {
        public int Reviews { get; private set; }
        public List<string> Errors { get; } = [];
        public MessageBoxResult Ask(Window owner, string message, string title, MessageBoxButton buttons) => MessageBoxResult.Yes;
        public void Error(Window owner, string message) => Errors.Add(message);
        public bool Review(Window owner, IReadOnlyList<string> changes, string path) { Reviews++; return true; }
    }
}

