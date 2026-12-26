using System.Windows;
using System.Windows.Controls;
using SroExtCert.Monitoring;

namespace SroExtCert.Desktop.Visualization;

public partial class TopologyView
{
    private readonly HashSet<string> _hiddenPanels = [];
    private MenuItem? _restoreFigures;
    private MenuItem ActionItem(string label, Action action, bool enabled = true, string? reason = null)
    {
        var item = new MenuItem { Header = label, IsEnabled = enabled, Padding = new Thickness(8, 6, 8, 6), ToolTip = reason };
        ToolTipService.SetShowOnDisabled(item, true);
        item.Click += (_, _) => action();
        return item;
    }
    private MenuItem EditItem(string label, string collection, int id) => ActionItem(label, () => EditRequested?.Invoke(collection, id), !_hostRunning,
        _hostRunning ? "Stop Cert before editing configuration." : null);
    private MenuItem Unsupported(string label) => ActionItem(label, () => { }, false,
        "Unavailable: this Cert Manager does not yet have a verified native management command for this operation.");
    internal void HideFigure(string key)
    {
        _hiddenPanels.Add(key); HideDetails(); _autoFit = true; RefreshNow(true);
    }
    internal void ShowAllFigures()
    {
        _hiddenPanels.Clear(); _autoFit = true; RefreshNow(true);
    }
    private void RefreshFigureMenu()
    {
        if (_restoreFigures is null)
        {
            _restoreFigures = new MenuItem { Header = "Show hidden figures" };
            CanvasMenu.Items.Insert(0, _restoreFigures);
            CanvasMenu.Items.Insert(1, new Separator());
            CanvasMenu.Items.Add(new Separator());
            CanvasMenu.Items.Add(ActionItem("Host health", () => HostHealthClicked(this, new RoutedEventArgs())));
        }
        _restoreFigures.Items.Clear(); _restoreFigures.IsEnabled = _hiddenPanels.Count > 0;
        _restoreFigures.Items.Add(ActionItem("Show all figures", ShowAllFigures));
        if (_document is null) return;
        foreach (var panel in ServiceBoardProjection.Create(_document, _snapshot).Panels.Where(p => _hiddenPanels.Contains(p.Key)))
            _restoreFigures.Items.Add(ActionItem(panel.Title, () => { _hiddenPanels.Remove(panel.Key); _autoFit = true; RefreshNow(true); }));
    }
    internal ContextMenu? BuildFigureMenu(Point world)
    {
        if (_diagram is null || _document is null) return null;
        var node = Graph.NodeAt(world);
        var panel = _diagram.Panels.LastOrDefault(p => new Rect(p.X, p.Y, p.Width, p.Height).Contains(world));
        if (node is null && panel is null) return null;
        var menu = new ContextMenu { Background = System.Windows.Media.Brushes.White, Padding = new Thickness(5), FontFamily = new System.Windows.Media.FontFamily("Segoe UI"), FontSize = 12 };
        menu.Items.Add(new MenuItem { Header = node is not null ? "#" + node.Id + " · " + node.Module : panel!.Title, IsEnabled = false });
        menu.Items.Add(new Separator());
        if (node is not null)
        {
            menu.Items.Add(ActionItem("Show details", () => SelectNode(node.Id)));
            menu.Items.Add(EditItem("Edit server…", "serverBodies", node.Id));
            var body = _document.ServerBodies.Single(b => b.Id == node.Id);
            menu.Items.Add(EditItem("Edit machine…", "serverMachines", body.MachineId));
            menu.Items.Add(ActionItem("Probe endpoint", () => { SelectNode(node.Id); Probe(this, new RoutedEventArgs()); }));
            menu.Items.Add(ActionItem("Show this server's events", () => { SelectNode(node.Id); DetailsPopup.IsOpen = false; SelectedOnly.IsChecked = true; }));
            menu.Items.Add(new Separator());
        }
        if (panel is not null)
        {
            menu.Items.Add(ActionItem("Hide figure", () => HideFigure(panel.Key)));
            var servers = new MenuItem { Header = "Servers [" + panel.NodeIds.Count + "]" };
            foreach (var id in panel.NodeIds)
            {
                var member = _diagram.Nodes.Single(n => n.Id == id);
                var entry = new MenuItem { Header = "#" + member.Id + " · " + member.Module + " · " + member.Status };
                entry.Items.Add(ActionItem("Show details", () => SelectNode(member.Id)));
                entry.Items.Add(EditItem("Edit server…", "serverBodies", member.Id)); servers.Items.Add(entry);
            }
            servers.IsEnabled = panel.NodeIds.Count > 0; menu.Items.Add(servers);
            if (panel.Kind == ServicePanelKind.Shard && short.TryParse(panel.Key.Split(':')[1], out var shard))
            {
                menu.Items.Add(EditItem("Change name / maximum users…", "shards", shard));
                var types = new MenuItem { Header = "Change service type" };
                foreach (var type in new[] { "Operating", "Examine", "Hidden" }) types.Items.Add(Unsupported(type));
                menu.Items.Add(types);
            }
            if (panel.Kind == ServicePanelKind.Machine && int.TryParse(panel.Key.Split(':')[2], out var machine))
                menu.Items.Add(EditItem("Edit machine…", "serverMachines", machine));
            if (panel.Division is byte division) menu.Items.Add(EditItem("Edit division…", "divisions", division));
            menu.Items.Add(new Separator());
            menu.Items.Add(Unsupported("Launch processes [" + panel.NodeIds.Count + "]"));
            menu.Items.Add(Unsupported("Shutdown processes [" + panel.NodeIds.Count + "]"));
            menu.Items.Add(Unsupported("Start service")); menu.Items.Add(Unsupported("Stop service"));
            menu.Items.Add(new Separator());
        }
        menu.Items.Add(ActionItem("Host health", () => HostHealthClicked(this, new RoutedEventArgs())));
        menu.Items.Add(ActionItem("Fit all servers", () => FitClicked(this, new RoutedEventArgs())));
        return menu;
    }
}
