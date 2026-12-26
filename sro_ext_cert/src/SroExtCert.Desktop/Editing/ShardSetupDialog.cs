using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using SroExtCert.Editing;

namespace SroExtCert.Desktop.Editing;

internal sealed class ShardSetupDialog : Window
{
    private readonly JsonObject _document;
    internal ComboBox TemplateShard { get; } = new();
    internal ComboBox Farm { get; } = new();
    internal ComboBox Machine { get; } = new();
    internal TextBox ShardId { get; } = new();
    internal TextBox ShardName { get; } = new() { Text = "New shard" };
    internal TextBox Capacity { get; } = new() { Text = "500" };
    internal TextBox FirstPort { get; } = new() { Text = "16000" };
    private readonly CheckBox _copyDatabases = new() { Content = "Share the template shard's database connection strings", Margin = new Thickness(0, 6, 0, 8) };
    private readonly ListBox _preview = new() { BorderThickness = new Thickness(0), Background = Brushes.Transparent, Padding = new Thickness(4) };
    private readonly TextBlock _error = new() { Foreground = new SolidColorBrush(Color.FromRgb(190, 18, 60)), FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 4, 0, 4) };
    private readonly Button _apply = new() { Content = "Apply setup to draft", IsEnabled = false, IsDefault = true, Margin = new Thickness(0) };
    private string? _database, _logDatabase;
    internal ConfigurationPlan? Plan { get; private set; }

    internal ShardSetupDialog(JsonObject document)
    {
        _document = (JsonObject)document.DeepClone();
        PlanList.Wrap(_preview);
        Title = "Add a shard";
        Width = 780;
        Height = 790;
        MinWidth = 700;
        MinHeight = 640;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        Background = new SolidColorBrush(Color.FromRgb(241, 245, 249));
        _apply.Style = (Style)Application.Current.FindResource("Primary");

        var panel = new DockPanel { Margin = new Thickness(18) };
        var top = new StackPanel();
        DockPanel.SetDock(top, Dock.Top);
        panel.Children.Add(top);

        // Dark Header Banner
        var headerCard = new Border
        {
            Background = new SolidColorBrush(Color.FromRgb(15, 23, 42)),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(18, 13, 18, 13),
            Margin = new Thickness(0, 0, 0, 12)
        };
        var headerStack = new StackPanel();
        headerStack.Children.Add(new TextBlock { Text = "SHARD PROVISIONING WIZARD", FontSize = 9.5, FontWeight = FontWeights.Bold, Foreground = new SolidColorBrush(Color.FromRgb(148, 163, 184)) });
        headerStack.Children.Add(new TextBlock { Text = "Add a shard", FontSize = 20, FontWeight = FontWeights.Bold, Foreground = Brushes.White, Margin = new Thickness(0, 2, 0, 3) });
        headerStack.Children.Add(new TextBlock { Text = "Clones a working shard template with free node IDs, non-overlapping listener ports, and cord links.", Foreground = new SolidColorBrush(Color.FromRgb(203, 213, 225)), FontSize = 11.5, TextWrapping = TextWrapping.Wrap });
        headerCard.Child = headerStack;
        top.Children.Add(headerCard);

        // Input Card
        var formCard = new Border
        {
            Background = Brushes.White,
            BorderBrush = new SolidColorBrush(Color.FromRgb(226, 232, 240)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(16, 12, 16, 12),
            Margin = new Thickness(0, 0, 0, 10)
        };
        var formStack = new StackPanel();
        var fields = new Grid();
        fields.ColumnDefinitions.Add(new());
        fields.ColumnDefinitions.Add(new());
        formStack.Children.Add(fields);

        AddField(fields, "Template shard", TemplateShard, 0, 0);
        AddField(fields, "New shard name", ShardName, 0, 1);
        AddField(fields, "New shard ID", ShardId, 1, 0);
        AddField(fields, "Player capacity", Capacity, 1, 1);
        AddField(fields, "Farm", Farm, 2, 0);
        AddField(fields, "Machine for new shard servers", Machine, 2, 1);
        AddField(fields, "Allocate listener ports from", FirstPort, 3, 0);

        var connections = new StackPanel { Orientation = Orientation.Horizontal };
        var database = new Button { Content = "Shard database..." };
        database.Click += (_, _) => EditConnection(false);
        var log = new Button { Content = "Log database...", Margin = new Thickness(0) };
        log.Click += (_, _) => EditConnection(true);
        connections.Children.Add(database);
        connections.Children.Add(log);
        AddField(fields, "Database connections", connections, 3, 1);

        formStack.Children.Add(_copyDatabases);
        _copyDatabases.Checked += (_, _) => { database.IsEnabled = log.IsEnabled = false; InvalidatePlan(); };
        _copyDatabases.Unchecked += (_, _) => { database.IsEnabled = log.IsEnabled = true; InvalidatePlan(); };

        var actionRow = new DockPanel { Margin = new Thickness(0, 4, 0, 0) };
        var build = new Button { Content = "Preview setup", HorizontalAlignment = HorizontalAlignment.Left };
        build.Click += (_, _) => BuildPreview();
        actionRow.Children.Add(build);
        actionRow.Children.Add(new TextBlock
        {
            Text = "Creates Cert records only. Prepare new server binaries and SQL databases separately.",
            Foreground = new SolidColorBrush(Color.FromRgb(100, 116, 139)),
            FontSize = 11,
            VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(8, 0, 0, 0),
            TextWrapping = TextWrapping.Wrap
        });
        formStack.Children.Add(actionRow);
        formStack.Children.Add(_error);
        formCard.Child = formStack;
        top.Children.Add(formCard);

        // Footer Buttons
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(0, 10, 0, 0) };
        DockPanel.SetDock(buttons, Dock.Bottom);
        buttons.Children.Add(new Button { Content = "Cancel", IsCancel = true });
        buttons.Children.Add(_apply);
        _apply.Click += (_, _) => { if (Plan is not null) DialogResult = true; };
        panel.Children.Add(buttons);

        // Preview Diff Card
        panel.Children.Add(new Border
        {
            Background = Brushes.White,
            BorderBrush = new SolidColorBrush(Color.FromRgb(226, 232, 240)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(10),
            Child = _preview
        });
        Content = panel;

        TemplateShard.ItemsSource = Choices("shards");
        Farm.ItemsSource = Choices("farms");
        Machine.ItemsSource = Choices("serverMachines");
        TemplateShard.SelectionChanged += (_, _) => TemplateChanged();
        Farm.SelectionChanged += (_, _) => InvalidatePlan();
        Machine.SelectionChanged += (_, _) => InvalidatePlan();
        foreach (var text in new[] { ShardId, ShardName, Capacity, FirstPort }) text.TextChanged += (_, _) => InvalidatePlan();
        ShardId.Text = ConfigurationPlanner.SuggestedId(_document, "shards").ToString();
        TemplateShard.SelectedIndex = 0;
    }

    private ReferenceChoice[] Choices(string section) =>
        _document[section]!.AsArray().OfType<JsonObject>()
            .Select(r => new ReferenceChoice(r["id"]!.GetValue<int>(), EditorSchema.Label(_document, section, r)))
            .ToArray();

    private void TemplateChanged()
    {
        if (TemplateShard.SelectedItem is not ReferenceChoice selected) return;
        var source = _document["shards"]!.AsArray().OfType<JsonObject>().Single(s => s["id"]!.GetValue<int>() == selected.Id);
        Farm.SelectedItem = Farm.Items.Cast<ReferenceChoice>().FirstOrDefault(f => f.Id == source["farmId"]!.GetValue<int>());
        var body = _document["serverBodies"]!.AsArray().OfType<JsonObject>().FirstOrDefault(n => n["shardId"]?.GetValue<int>() == selected.Id);
        Machine.SelectedItem = Machine.Items.Cast<ReferenceChoice>().FirstOrDefault(m => m.Id == body?["machineId"]?.GetValue<int>()) ?? Machine.Items.Cast<ReferenceChoice>().FirstOrDefault();
        InvalidatePlan();
    }

    private static void AddField(Grid grid, string label, UIElement input, int row, int column)
    {
        while (grid.RowDefinitions.Count <= row) grid.RowDefinitions.Add(new() { Height = GridLength.Auto });
        var panel = new StackPanel { Margin = new Thickness(column == 0 ? 0 : 8, 0, column == 0 ? 8 : 0, 9) };
        panel.Children.Add(new TextBlock { Text = label, FontWeight = FontWeights.SemiBold, FontSize = 12, Foreground = new SolidColorBrush(Color.FromRgb(30, 41, 59)), Margin = new Thickness(0, 0, 0, 4) });
        panel.Children.Add(input);
        Grid.SetRow(panel, row);
        Grid.SetColumn(panel, column);
        grid.Children.Add(panel);
        System.Windows.Automation.AutomationProperties.SetName(input, label);
    }

    private void EditConnection(bool log)
    {
        var dialog = new ConnectionDialog(log ? _logDatabase : _database) { Owner = this };
        if (dialog.ShowDialog() != true) return;
        if (log) _logDatabase = dialog.Result; else _database = dialog.Result;
        InvalidatePlan();
    }

    private void InvalidatePlan()
    {
        Plan = null;
        _apply.IsEnabled = false;
        _preview.ItemsSource = null;
        _error.Text = "";
    }

    internal bool BuildPreview()
    {
        try
        {
            int Parse(TextBox box, string label) => int.TryParse(box.Text, out var value) ? value : throw new InvalidDataException(label + " must be a whole number.");
            int Choice(ComboBox combo, string label) => (combo.SelectedItem as ReferenceChoice)?.Id ?? throw new InvalidDataException("Choose a " + label + ".");
            Plan = ConfigurationPlanner.AddShard(_document, new(
                Choice(TemplateShard, "template shard"),
                Parse(ShardId, "Shard ID"),
                ShardName.Text,
                Parse(Capacity, "Capacity"),
                Choice(Farm, "farm"),
                Choice(Machine, "machine"),
                Parse(FirstPort, "Starting port"),
                _copyDatabases.IsChecked == true,
                _database,
                _logDatabase));
            _preview.ItemsSource = Plan.Notes.Concat(new[] { "", "Proposed changes" }).Concat(Plan.Changes).ToArray();
            _apply.IsEnabled = true;
            _error.Text = "";
            return true;
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException)
        {
            Plan = null;
            _apply.IsEnabled = false;
            _error.Text = ex.Message;
            return false;
        }
    }
}
