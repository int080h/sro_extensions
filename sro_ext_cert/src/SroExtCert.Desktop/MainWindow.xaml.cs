using System.ComponentModel;
using System.Data.Common;
using System.Globalization;
using System.Net;
using System.Net.Sockets;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;
using SroExtCert.Configuration;
using SroExtCert.Desktop.Editing;
using SroExtCert.Desktop.Services;
using SroExtCert.Domain;
using SroExtCert.Editing;
using SroExtCert.Monitoring;
using SroExtCert.Protocol;
using SroExtCert.Runtime;
using SroExtCert.Storage;
using SroExtCert.Transport;

namespace SroExtCert.Desktop;

public partial class MainWindow : Window
{
    private ConfigurationEditor? _editor;
    private SectionSpec? _section;
    private JsonObject? _formRow;
    private int? _originalId;
    private bool _formDirty, _building, _ignoreSelection, _ignoreNavigation, _allowClose, _closing;
    private int _lastNavigation;
    private readonly List<(FieldSpec Field, Func<JsonNode?> Read)> _fields = [];
    private readonly ILoggerFactory _logging;
    private readonly IManagerDialogs _dialogs;
    private ServiceOptions _options = new();
    private CancellationTokenSource? _stop;
    private TcpCertServer? _server;
    private JsonCertificationStore? _serviceStore;
    private Task? _engineTask, _watchTask;
    private RuntimeMonitor? _runtimeMonitor;
    private bool Running => _engineTask is not null;

    private sealed record RowChoice(
        int Id,
        string Label,
        string Badge,
        string Title,
        string Subtitle,
        string CategoryTag,
        bool IsModified)
    {
        public override string ToString() => Label;
    }

    public MainWindow(string? configuration) : this(configuration, new ManagerDialogs()) { }

    internal MainWindow(string? configuration, IManagerDialogs dialogs)
    {
        _dialogs = dialogs;
        InitializeComponent();
        _logging = LoggerFactory.Create(b => b.AddProvider(new ActivityLoggerProvider(AddLog)));
        Navigation.Items.Add("Overview");
        foreach (var section in EditorSchema.Sections) Navigation.Items.Add(section.Title);
        Visual.StartRequested += () => StartCert(this, new RoutedEventArgs());
        Visual.StopRequested += () => StopCert(this, new RoutedEventArgs());
        Visual.EditRequested += NavigateToRecord;
        Visual.SetupRequested += () => OpenShardSetup(this, new RoutedEventArgs());
        Visual.OptimizeRequested += () => OptimizeSetup(this, new RoutedEventArgs());
        Navigation.SelectedIndex = 0;
        Loaded += (_, _) =>
        {
            var path = configuration ?? Path.Combine(AppContext.BaseDirectory, "certification.json");
            if (File.Exists(path)) LoadConfiguration(path);
            UpdateButtons();
        };
    }

    private void AddLog(string line)
    {
        if (!Dispatcher.CheckAccess()) { Dispatcher.BeginInvoke(() => AddLog(line)); return; }
        if (Activity.LineCount > 500) Activity.Clear();
        Activity.AppendText(line + Environment.NewLine);
        Activity.ScrollToEnd();
        LatestActivityPreview.Text = line;
    }

    private void Tell(string text)
    {
        StatusText.Text = text;
        AddLog(DateTime.Now.ToString("HH:mm:ss") + "  " + text);
    }

    private void ShowError(Exception error)
    {
        var message = error switch
        {
            InvalidDataException => error.Message,
            IOException => error.Message.StartsWith("The configuration") || error.Message.StartsWith("Configuration") || error.Message.StartsWith("The file") ? error.Message : "File access failed. Stop the other Cert and check file permissions.",
            UnauthorizedAccessException => "Access to this configuration folder was denied.",
            JsonException => "The configuration contains invalid JSON or incompatible field types.",
            SocketException => "The listen address or port is unavailable. Stop the other Cert or select an unused port.",
            _ => "The action could not be completed (" + error.GetType().Name + ")."
        };
        Tell(message);
        _dialogs.Error(this, message);
    }

    private bool LeaveForm()
    {
        if (!_formDirty) return true;
        var answer = _dialogs.Ask(this, "Apply the current form to your draft before continuing?", "Unapplied fields", MessageBoxButton.YesNoCancel);
        if (answer == MessageBoxResult.Cancel) return false;
        if (answer == MessageBoxResult.Yes) return TryApplyForm();
        _formDirty = false;
        FormDirtyBadge.Visibility = Visibility.Collapsed;
        return true;
    }

    private bool DiscardDocument()
    {
        if (!LeaveForm()) return false;
        return _editor?.IsDirty != true || _dialogs.Ask(this, "Discard the unsaved draft and continue?", "Unsaved configuration", MessageBoxButton.YesNo) == MessageBoxResult.Yes;
    }

    private void OpenConfiguration(object sender, RoutedEventArgs e)
    {
        if (!DiscardDocument()) return;
        var dialog = new OpenFileDialog { Title = "Open certification configuration", Filter = "Certification JSON (*.json)|*.json", FileName = "certification.json" };
        if (dialog.ShowDialog(this) == true) LoadConfiguration(dialog.FileName);
    }

    private void LoadConfiguration(string path)
    {
        try
        {
            _editor = ConfigurationEditor.Open(path);
            _formDirty = false;
            _formRow = null;
            FormDirtyBadge.Visibility = Visibility.Collapsed;
            _runtimeMonitor = null;
            Visual.AttachMonitor(null);
            FileLabel.Text = _editor.Path;
            FileLabel.ToolTip = _editor.Path;
            var data = _editor.Document;
            var modules = data["modules"]!.AsArray().OfType<JsonObject>().ToDictionary(p => p["id"]!.GetValue<int>(), p => p["name"]!.GetValue<string>());
            var root = data["serverBodies"]!.AsArray().OfType<JsonObject>().Single(p => modules[p["moduleId"]!.GetValue<int>()] == "Certification");
            var machine = data["serverMachines"]!.AsArray().OfType<JsonObject>().Single(p => p["id"]!.GetValue<int>() == root["machineId"]!.GetValue<int>());
            _options = new ServiceOptions();
            var settingsPath = Path.Combine(Path.GetDirectoryName(_editor.Path)!, "appsettings.json");
            if (File.Exists(settingsPath)) _options = JsonNode.Parse(File.ReadAllText(settingsPath))?["Cert"]?.Deserialize<ServiceOptions>(JsonCertificationStore.JsonOptions) ?? new();
            ListenAddress.Text = _options.ListenAddress ?? machine["publicIp"]!.GetValue<string>();
            ListenPort.Text = _options.ListenPort?.ToString() ?? root["listenerPort"]!.ToString();
            ProtocolChoice.SelectedIndex = _options.Protocol == "VSRO188" ? 1 : 0;
            RefreshOverview();
            if (_section is not null) RefreshRows();
            Tell("Configuration loaded. Choose a section to edit, or validate and start Cert.");
        }
        catch (Exception ex) { ShowError(ex); }
        UpdateButtons();
    }

    private void ProtocolSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!IsInitialized) return;
        SidebarProtocolText.Text = ProtocolChoice.SelectedIndex == 1 ? "VSRO188" : "ISROR2015";
        UpdateEndpointSummary();
    }

    private void UpdateEndpointSummary()
    {
        var proto = ProtocolChoice.SelectedIndex == 1 ? "VSRO188" : "ISROR2015";
        SidebarProtocolText.Text = proto;
        if (!string.IsNullOrWhiteSpace(ListenAddress.Text) && !string.IsNullOrWhiteSpace(ListenPort.Text))
            EndpointSummaryLabel.Text = $"Endpoint: {ListenAddress.Text.Trim()}:{ListenPort.Text.Trim()} · {proto}";
    }

    private void JumpToServers(object sender, MouseButtonEventArgs e) => JumpToSection("serverBodies");
    private void JumpToMachines(object sender, MouseButtonEventArgs e) => JumpToSection("serverMachines");
    private void JumpToConnections(object sender, MouseButtonEventArgs e) => JumpToSection("serverCords");
    private void JumpToShards(object sender, MouseButtonEventArgs e) => JumpToSection("shards");

    private void JumpToSection(string key)
    {
        var index = Array.FindIndex(EditorSchema.Sections, p => p.Key == key);
        if (index >= 0) Navigation.SelectedIndex = index + 1;
    }

    private void Navigate(object sender, SelectionChangedEventArgs e)
    {
        if (_ignoreNavigation || !IsInitialized) return;
        if (!LeaveForm())
        {
            _ignoreNavigation = true;
            Navigation.SelectedIndex = _lastNavigation;
            _ignoreNavigation = false;
            return;
        }
        _lastNavigation = Navigation.SelectedIndex;
        var overview = Navigation.SelectedIndex == 0;
        StatusBanner.Visibility = overview ? Visibility.Collapsed : Visibility.Visible;
        _section = overview ? null : EditorSchema.Sections[Navigation.SelectedIndex - 1];
        PageTitle.Text = _section?.Title ?? "Overview";
        OverviewPanel.Visibility = overview ? Visibility.Visible : Visibility.Collapsed;
        EditorPanel.Visibility = _section is null ? Visibility.Collapsed : Visibility.Visible;
        if (_section is not null)
        {
            SectionHelp.Text = _section.Description;
            SearchBox.Text = "";
            RefreshRows();
        }
        UpdateButtons();
    }

    private void NavigateToRecord(string sectionKey, int id)
    {
        if (Running) { Tell("Stop this Cert before editing configuration. Live monitoring remains available."); return; }
        var index = Array.FindIndex(EditorSchema.Sections, p => p.Key == sectionKey);
        if (index < 0) return;
        Navigation.SelectedIndex = index + 1;
        if (_section?.Key == sectionKey) RefreshRows(id);
    }

    private void RefreshOverview()
    {
        if (_editor is null) return;
        var data = _editor.Document;
        ShardCount.Text = data["shards"]!.AsArray().Count.ToString();
        NodeCount.Text = data["serverBodies"]!.AsArray().Count.ToString();
        MachineCount.Text = data["serverMachines"]!.AsArray().Count.ToString();
        CordCount.Text = data["serverCords"]!.AsArray().Count.ToString();
        UpdateNavigationBadges();
        UpdateEndpointSummary();
        var document = _editor.Document.Deserialize<CertificationDocument>(JsonCertificationStore.JsonOptions);
        if (document is not null) Visual.SetConfiguration(document, _editor.Path);
    }

    private void UpdateNavigationBadges()
    {
        var badges = new Dictionary<string, string>
        {
            ["Overview"] = Running ? "LIVE" : "MAP"
        };
        if (_editor is not null)
        {
            foreach (var sec in EditorSchema.Sections)
                badges[sec.Title] = _editor.Document[sec.Key]!.AsArray().Count.ToString();
        }
        Navigation.Tag = badges;
    }

    private RowChoice CreateRowChoice(JsonObject row)
    {
        var doc = _editor!.Document;
        var key = _section!.Key;
        var id = row["id"]!.GetValue<int>();
        var label = EditorSchema.Label(doc, key, row);
        var badge = "#" + id;
        var title = row["name"]?.GetValue<string>() ?? label;
        var subtitle = "";
        var tag = _section.Title.TrimEnd('s');

        if (key == "shards")
        {
            title = row["name"]!.GetValue<string>();
            var farm = EditorSchema.Lookup(doc, "farms", row["farmId"]!.GetValue<int>());
            subtitle = $"Farm {farm} · DB {(string.IsNullOrEmpty(row["dbConfig"]?.GetValue<string>()) ? "unset" : "configured")}";
            tag = row["maxUser"] + " slots";
        }
        else if (key == "serverMachines")
        {
            title = row["name"]!.GetValue<string>();
            subtitle = $"Pub {row["publicIp"]} · Priv {row["privateIp"]}";
            var nodeCount = doc["serverBodies"]!.AsArray().OfType<JsonObject>().Count(n => n["machineId"]!.GetValue<int>() == id);
            tag = nodeCount + " node(s)";
        }
        else if (key == "serverBodies")
        {
            var modId = row["moduleId"]!.GetValue<int>();
            var modName = doc["modules"]!.AsArray().OfType<JsonObject>().SingleOrDefault(p => p["id"]!.GetValue<int>() == modId)?["name"]?.GetValue<string>() ?? "Unknown";
            var machId = row["machineId"]!.GetValue<int>();
            var machName = doc["serverMachines"]!.AsArray().OfType<JsonObject>().SingleOrDefault(p => p["id"]!.GetValue<int>() == machId)?["name"]?.GetValue<string>() ?? ("#" + machId);
            title = modName;
            subtitle = $"Machine {machName} · Port {row["listenerPort"]}";
            tag = row["shardId"] is JsonNode sh ? "Shard #" + sh : row["farmId"] is JsonNode fa ? "Farm #" + fa : "Shared";
        }
        else if (key == "serverCords")
        {
            var outNode = EditorSchema.Lookup(doc, "serverBodies", row["outletId"]!.GetValue<int>());
            var inNode = EditorSchema.Lookup(doc, "serverBodies", row["inletId"]!.GetValue<int>());
            title = $"{outNode.Split('·')[0].Trim()} · {outNode.Split('·').ElementAtOrDefault(1)?.Trim()} → #{row["inletId"]}";
            subtitle = $"Connects to {inNode}";
            tag = row["bindType"]?.GetValue<int>() == 0 ? "Public IP" : "Private IP";
        }
        else if (key == "divisions")
        {
            title = row["name"]!.GetValue<string>();
            var farmsCount = doc["farms"]!.AsArray().OfType<JsonObject>().Count(f => f["divisionId"]?.GetValue<int>() == id);
            subtitle = string.IsNullOrEmpty(row["dbConfig"]?.GetValue<string>()) ? "No division DB string" : "Account DB configured";
            tag = farmsCount + " farm(s)";
        }
        else if (key == "farms")
        {
            title = row["name"]!.GetValue<string>();
            subtitle = "Division " + EditorSchema.Lookup(doc, "divisions", row["divisionId"]!.GetValue<int>());
            var shardCount = doc["shards"]!.AsArray().OfType<JsonObject>().Count(s => s["farmId"]?.GetValue<int>() == id);
            tag = shardCount + " shard(s)";
        }
        else if (key == "farmContent")
        {
            title = EditorSchema.Lookup(doc, "farms", row["farmId"]!.GetValue<int>());
            subtitle = "Content: " + EditorSchema.Lookup(doc, "content", row["contentId"]!.GetValue<int>());
            tag = "Binding";
        }
        else
        {
            title = row["name"]?.GetValue<string>() ?? label;
            subtitle = $"Protocol identifier #{id}";
            tag = _section.Title;
        }

        var isModified = _editor.Changes().Any(c => c.StartsWith(_section.Title + " #" + id + " ") || c.StartsWith(_section.Title + " #" + id + ":"));
        return new RowChoice(id, label, badge, title, subtitle, tag, isModified);
    }

    private void RefreshRows(int? selectId = null)
    {
        _ignoreSelection = true;
        var filter = SearchBox.Text.Trim();
        var items = _editor is null || _section is null
            ? Array.Empty<RowChoice>()
            : _editor.Document[_section.Key]!.AsArray().OfType<JsonObject>()
                .Select(CreateRowChoice)
                .Where(p => p.Label.Contains(filter, StringComparison.OrdinalIgnoreCase) || p.Subtitle.Contains(filter, StringComparison.OrdinalIgnoreCase) || p.CategoryTag.Contains(filter, StringComparison.OrdinalIgnoreCase))
                .OrderBy(p => p.Id)
                .ToArray();
        Records.ItemsSource = items;
        RecordCountLabel.Text = $"{items.Length} record(s)";
        MasterFooterHint.Text = items.Length == 0 ? "No matching records" : $"{items.Length} shown";

        if (selectId.HasValue) Records.SelectedItem = items.FirstOrDefault(p => p.Id == selectId);
        _ignoreSelection = false;

        if (Records.SelectedItem is RowChoice selected)
        {
            ShowRow(selected.Id);
        }
        else
        {
            _formRow = null;
            _formDirty = false;
            FormDirtyBadge.Visibility = Visibility.Collapsed;
            FieldPanel.Children.Clear();
            RelationshipsCard.Visibility = Visibility.Collapsed;
            FormTitle.Text = "Select a record";
            FormHelp.Text = "Select a record from the list on the left, or click + Add to create one using the guided form.";
            FormError.Text = "";
        }
        UpdateButtons();
    }

    private void SearchChanged(object sender, TextChangedEventArgs e)
    {
        if (!IsInitialized || _section is null || _formDirty) return;
        RefreshRows();
    }

    private void SelectRecord(object sender, SelectionChangedEventArgs e)
    {
        if (_ignoreSelection || Records.SelectedItem is not RowChoice row) return;
        if (!LeaveForm())
        {
            _ignoreSelection = true;
            Records.SelectedItem = Records.Items.OfType<RowChoice>().FirstOrDefault(p => p.Id == _originalId);
            _ignoreSelection = false;
            return;
        }
        ShowRow(row.Id);
        UpdateButtons();
    }

    private void ShowRow(int id)
    {
        if (_editor is null || _section is null) return;
        var row = _editor.Document[_section.Key]!.AsArray().OfType<JsonObject>().Single(p => p["id"]!.GetValue<int>() == id);
        BuildForm((JsonObject)row.DeepClone(), id);
    }

    private static string DescribeConnectionButton(string? connString)
    {
        if (string.IsNullOrWhiteSpace(connString)) return "Configure SQL connection…";
        try
        {
            var b = new DbConnectionStringBuilder { ConnectionString = connString };
            var srv = new[] { "Server", "Data Source", "Address", "Addr" }.Where(b.ContainsKey).Select(k => Convert.ToString(b[k])).FirstOrDefault() ?? "SQL";
            var db = new[] { "Database", "Initial Catalog" }.Where(b.ContainsKey).Select(k => Convert.ToString(b[k])).FirstOrDefault() ?? "DB";
            return $"SQL: {srv} · {db}  (Edit…)";
        }
        catch
        {
            return "Edit SQL connection…";
        }
    }

    private void BuildForm(JsonObject row, int? originalId)
    {
        if (_section is null || _editor is null) return;
        _building = true;
        _fields.Clear();
        FieldPanel.Children.Clear();
        _formRow = row;
        _originalId = originalId;
        _formDirty = false;
        FormDirtyBadge.Visibility = Visibility.Collapsed;
        FormError.Text = "";
        FormTitle.Text = originalId.HasValue ? "Edit #" + originalId : "Add " + _section.Title.TrimEnd('s').ToLowerInvariant();
        FormHelp.Text = "Apply updates to your draft, then review and save the file.";

        foreach (var field in _section.Fields)
        {
            FieldPanel.Children.Add(new TextBlock
            {
                Text = field.Label + (field.Optional ? " (optional)" : ""),
                FontWeight = FontWeights.SemiBold,
                FontSize = 11.5,
                Foreground = new SolidColorBrush(Color.FromRgb(30, 41, 59)),
                Margin = new Thickness(0, 3, 0, 2)
            });

            Control control;
            Func<JsonNode?> read;
            if (field.Kind is FieldKind.Reference or FieldKind.Choice)
            {
                var choices = new List<ReferenceChoice>();
                if (field.Optional) choices.Add(new(null, "Not assigned"));
                if (field.Kind == FieldKind.Choice)
                {
                    choices.Add(new(0, "Public IPv4"));
                    choices.Add(new(1, "Private IPv4"));
                }
                else
                {
                    choices.AddRange(_editor.Document[field.Reference!]!.AsArray().OfType<JsonObject>()
                        .Where(p => field.Key != "certifierId" || p["id"]!.GetValue<int>() != row["id"]!.GetValue<int>())
                        .Select(p => new ReferenceChoice(p["id"]!.GetValue<int>(), EditorSchema.Label(_editor.Document, field.Reference!, p))));
                }
                var combo = new ComboBox { ItemsSource = choices, DisplayMemberPath = "Label", ToolTip = field.Help, IsEnabled = !Running };
                var id = row[field.Key]?.GetValue<int>();
                combo.SelectedItem = choices.FirstOrDefault(p => p.Id == id);
                combo.SelectionChanged += (_, _) => MarkFormDirty();
                read = () => combo.SelectedItem is ReferenceChoice choice
                    ? choice.Id.HasValue ? JsonValue.Create(choice.Id.Value) : null
                    : throw new InvalidDataException("Choose " + field.Label.ToLowerInvariant() + ".");
                control = combo;
            }
            else if (field.Kind == FieldKind.Connection)
            {
                string? connection = row[field.Key]?.GetValue<string>();
                var edit = new Button
                {
                    Content = DescribeConnectionButton(connection),
                    HorizontalContentAlignment = HorizontalAlignment.Left,
                    IsEnabled = !Running,
                    Margin = new Thickness(0)
                };
                edit.Click += (_, _) =>
                {
                    try
                    {
                        var dialog = new ConnectionDialog(connection) { Owner = this };
                        if (dialog.ShowDialog() == true)
                        {
                            connection = dialog.Result;
                            edit.Content = DescribeConnectionButton(connection);
                            MarkFormDirty();
                        }
                    }
                    catch (Exception ex) { ShowError(ex); }
                };
                read = () => connection is null ? null : JsonValue.Create(connection);
                control = edit;
            }
            else
            {
                var text = new TextBox
                {
                    Text = row[field.Key]?.ToString() ?? (field.Key == "moduleType" ? "0" : ""),
                    IsReadOnly = Running,
                    ToolTip = field.Help
                };
                text.TextChanged += (_, _) => MarkFormDirty();
                read = () =>
                {
                    if (field.Kind != FieldKind.Number) return string.IsNullOrEmpty(text.Text) && field.Optional ? null : JsonValue.Create(text.Text);
                    if (!int.TryParse(text.Text, NumberStyles.Integer, CultureInfo.InvariantCulture, out var value))
                        throw new InvalidDataException(field.Label + " must be a whole number.");
                    return JsonValue.Create(value);
                };
                control = text;
            }
            System.Windows.Automation.AutomationProperties.SetName(control, field.Label);
            _fields.Add((field, read));
            FieldPanel.Children.Add(control);
            FieldPanel.Children.Add(new TextBlock
            {
                Text = field.Help,
                FontSize = 10,
                Foreground = (Brush)Application.Current.FindResource("Muted"),
                TextWrapping = TextWrapping.Wrap,
                Margin = new Thickness(0, 2, 0, 1)
            });
        }

        PopulateRelationships(row, originalId);
        _building = false;
        UpdateButtons();
    }

    private void PopulateRelationships(JsonObject row, int? originalId)
    {
        RelationshipsPanel.Children.Clear();
        if (_editor is null || _section is null || !originalId.HasValue)
        {
            RelationshipsCard.Visibility = Visibility.Collapsed;
            return;
        }

        var doc = _editor.Document;
        var chips = new List<(string Label, string TargetSection, int TargetId)>();

        // Outgoing references from this row
        foreach (var field in _section.Fields.Where(f => f.Kind == FieldKind.Reference && f.Reference is not null))
        {
            if (row[field.Key]?.GetValue<int>() is int refId)
            {
                var targetLabel = EditorSchema.Lookup(doc, field.Reference!, refId);
                chips.Add(($"{field.Label}: {targetLabel}", field.Reference!, refId));
            }
        }

        // Incoming references from other sections
        foreach (var other in EditorSchema.Sections)
        {
            foreach (var refField in other.Fields.Where(f => f.Reference == _section.Key))
            {
                var dependents = doc[other.Key]!.AsArray().OfType<JsonObject>()
                    .Where(r => r[refField.Key]?.GetValue<int>() == originalId.Value)
                    .ToArray();
                foreach (var dep in dependents.Take(12))
                {
                    var depId = dep["id"]!.GetValue<int>();
                    var depLabel = EditorSchema.Label(doc, other.Key, dep);
                    chips.Add(($"{other.Title.TrimEnd('s')}: {depLabel}", other.Key, depId));
                }
            }
        }

        if (chips.Count == 0)
        {
            RelationshipsCard.Visibility = Visibility.Collapsed;
            return;
        }

        foreach (var (label, targetSec, targetId) in chips.Take(6))
        {
            var btn = new Button
            {
                Content = "↗ " + label,
                Style = (Style)Application.Current.FindResource("HudButton"),
                Margin = new Thickness(0, 1, 5, 1),
                Padding = new Thickness(6, 2, 6, 2),
                MinHeight = 22,
                FontSize = 10.5,
                ToolTip = "Jump to " + label
            };
            btn.Click += (_, _) => NavigateToRecord(targetSec, targetId);
            RelationshipsPanel.Children.Add(btn);
        }
        RelationshipsCard.Visibility = Visibility.Visible;
    }

    private void MarkFormDirty()
    {
        if (_building) return;
        _formDirty = true;
        FormDirtyBadge.Visibility = Visibility.Visible;
        FormError.Text = "";
        UpdateButtons();
    }

    private bool TryApplyForm()
    {
        if (!_formDirty || _editor is null || _section is null || _formRow is null) return true;
        try
        {
            var row = (JsonObject)_formRow.DeepClone();
            foreach (var item in _fields) row[item.Field.Key] = item.Read();
            _editor.Apply(_section, _originalId, row);
            if (_section.Key == "serverBodies" && _originalId.HasValue && _originalId.Value != row["id"]!.GetValue<int>())
                Visual.RemapNodeId((short)_originalId.Value, (short)row["id"]!.GetValue<int>());
            var id = row["id"]!.GetValue<int>();
            _formDirty = false;
            FormDirtyBadge.Visibility = Visibility.Collapsed;
            RefreshRows(id);
            RefreshOverview();
            Tell("Changes applied to draft. Review and save when ready.");
            return true;
        }
        catch (Exception ex) when (ex is InvalidDataException or JsonException or InvalidOperationException)
        {
            FormError.Text = ex is InvalidDataException ? ex.Message : "Check the highlighted form values and relationship selections.";
            return false;
        }
    }

    private void OpenShardSetup(object sender, RoutedEventArgs e)
    {
        if (_editor is null || Running || !TryApplyForm()) return;
        try
        {
            var dialog = new ShardSetupDialog(_editor.Document) { Owner = this };
            if (_section?.Key == "shards" && _originalId.HasValue)
                dialog.TemplateShard.SelectedItem = dialog.TemplateShard.Items.Cast<ReferenceChoice>().FirstOrDefault(c => c.Id == _originalId.Value);
            if (dialog.ShowDialog() == true && dialog.Plan is not null) ApplySetupPlan(dialog.Plan);
        }
        catch (Exception ex) { ShowError(ex); }
    }

    private void OptimizeSetup(object sender, RoutedEventArgs e)
    {
        if (_editor is null || Running || !TryApplyForm()) return;
        try
        {
            var plan = ConfigurationPlanner.Optimize(_editor.Document);
            var dialog = new ConfigurationPlanDialog(plan) { Owner = this };
            if (dialog.ShowDialog() == true) ApplySetupPlan(plan);
        }
        catch (Exception ex) { ShowError(ex); }
    }

    internal void ApplySetupPlan(ConfigurationPlan plan)
    {
        if (_editor is null || Running) return;
        try
        {
            _editor.ApplyPlan(plan);
            RefreshOverview();
            if (_section is not null) RefreshRows();
            Tell("Setup applied to draft. Review and save when ready.");
            UpdateButtons();
        }
        catch (Exception ex) { ShowError(ex); }
    }

    private void ApplyRecord(object sender, RoutedEventArgs e) => TryApplyForm();

    private void ResetRecord(object sender, RoutedEventArgs e)
    {
        _formDirty = false;
        FormDirtyBadge.Visibility = Visibility.Collapsed;
        if (_originalId.HasValue) ShowRow(_originalId.Value);
        else if (_section is not null && _editor is not null)
        {
            BuildForm(_editor.NewRow(_section), null);
            _formDirty = true;
            FormDirtyBadge.Visibility = Visibility.Visible;
            UpdateButtons();
        }
    }

    private void AddRecord(object sender, RoutedEventArgs e)
    {
        if (_editor is null || _section is null || !LeaveForm()) return;
        if (_section.Key == "shards" && _editor.Document["shards"]!.AsArray().Count > 0) { OpenShardSetup(sender, e); return; }
        try
        {
            BuildForm(_editor.NewRow(_section), null);
            _formDirty = true;
            FormDirtyBadge.Visibility = Visibility.Visible;
            UpdateButtons();
        }
        catch (Exception ex) { ShowError(ex); }
    }

    private void DuplicateRecord(object sender, RoutedEventArgs e)
    {
        if (_editor is null || _section is null || _formRow is null || !LeaveForm()) return;
        if (_section.Key == "shards") { OpenShardSetup(sender, e); return; }
        try
        {
            var source = (JsonObject)_formRow.DeepClone();
            source["id"] = _editor.NewRow(_section)["id"]!.DeepClone();
            if (source["name"] is JsonNode name)
            {
                var value = name.GetValue<string>();
                source["name"] = (value.Length > 25 ? value[..25] : value) + " copy";
            }
            BuildForm(source, null);
            _formDirty = true;
            FormDirtyBadge.Visibility = Visibility.Visible;
            UpdateButtons();
        }
        catch (Exception ex) { ShowError(ex); }
    }

    private void DeleteRecord(object sender, RoutedEventArgs e)
    {
        if (_editor is null || _section is null || Records.SelectedItem is not RowChoice selected || !LeaveForm()) return;
        if (_dialogs.Ask(this, "Remove " + selected.Label + " from the draft? Referenced records cannot be removed.", "Remove record", MessageBoxButton.YesNo) != MessageBoxResult.Yes) return;
        try
        {
            _editor.Delete(_section, selected.Id);
            RefreshRows();
            RefreshOverview();
            Tell("Record removed from draft. Review and save to persist.");
        }
        catch (Exception ex) { ShowError(ex); }
    }

    private async void ReviewSave(object sender, RoutedEventArgs e) => await SaveDraftAsync();

    private async Task<bool> SaveDraftAsync()
    {
        if (_editor is null || Running || !TryApplyForm()) return false;
        var changes = _editor.Changes();
        if (changes.Count == 0) { Tell("No configuration changes to save."); return true; }
        if (!_dialogs.Review(this, changes, _editor.Path)) return false;
        try
        {
            await _editor.SaveAsync();
            Visual.SaveLayout();
            RefreshOverview();
            if (_section is not null) RefreshRows(_originalId);
            Tell("Configuration saved. A backup of the previous file was created.");
            UpdateButtons();
            return true;
        }
        catch (Exception ex) { ShowError(ex); return false; }
    }

    private void ValidateConfiguration(object sender, RoutedEventArgs e)
    {
        if (_editor is null || !TryApplyForm()) return;
        try
        {
            ConfigurationEditor.Validate(_editor.Document);
            Tell("Configuration is valid: all IDs, relationships, addresses, and certification rules passed.");
        }
        catch (Exception ex) { ShowError(ex); }
    }

    private async void StartCert(object sender, RoutedEventArgs e)
    {
        if (_editor is null || Running || !TryApplyForm()) return;
        if (_editor.IsDirty && !await SaveDraftAsync()) return;
        try
        {
            if (!IPAddress.TryParse(ListenAddress.Text.Trim(), out var ip) || ip.AddressFamily != AddressFamily.InterNetwork)
                throw new InvalidDataException("Enter a valid listen IPv4 address.");
            if (!int.TryParse(ListenPort.Text, out var port) || port is < 1 or > 65535)
                throw new InvalidDataException("Enter a port from 1 to 65535.");
            if (_options.MaxConnections is < 1 or > 4096 || _options.HandshakeTimeoutSeconds is < 1 or > 300)
                throw new InvalidDataException("Invalid connection limit or handshake timeout in appsettings.json.");
            _serviceStore = new JsonCertificationStore(_editor.Path, _logging.CreateLogger<JsonCertificationStore>());
            var topology = new Topology(await _serviceStore.LoadAsync(), _serviceStore);
            _server = new TcpCertServer(_logging.CreateLogger<TcpCertServer>());
            _server.Start(ip.ToString(), port);
            var protocol = new CertificationProtocol(topology, new CertificateEncoder(ProtocolChoice.SelectedIndex == 1), _logging.CreateLogger<CertificationProtocol>());
            _stop = new CancellationTokenSource();
            _engineTask = _server.RunAsync(protocol, _options.MaxConnections, TimeSpan.FromSeconds(_options.HandshakeTimeoutSeconds), _stop.Token);
            _runtimeMonitor = protocol.Monitor;
            Visual.AttachMonitor(_runtimeMonitor);
            ServiceState.Text = "Running · " + ip + ":" + _server.Port;
            ServiceStateBadge.Background = new SolidColorBrush(Color.FromRgb(236, 253, 245));
            ServiceStateBadge.BorderBrush = new SolidColorBrush(Color.FromRgb(167, 243, 208));
            ServiceState.Foreground = new SolidColorBrush(Color.FromRgb(4, 120, 87));
            Tell("Cert started. Stop it before changing or saving configuration.");
            _watchTask = WatchEngineAsync(_engineTask);
            UpdateButtons();
            if (_formRow is not null) BuildForm(_formRow, _originalId);
        }
        catch (Exception ex)
        {
            _server?.Dispose();
            _serviceStore?.Dispose();
            _server = null;
            _serviceStore = null;
            ShowError(ex);
            UpdateButtons();
        }
    }

    private async Task WatchEngineAsync(Task task)
    {
        try { await task; }
        catch (Exception ex) { ShowError(ex); }
        finally
        {
            _server?.Dispose();
            _serviceStore?.Dispose();
            _stop?.Dispose();
            _server = null;
            _serviceStore = null;
            _stop = null;
            _engineTask = null;
            ServiceState.Text = "Stopped in this window";
            ServiceStateBadge.Background = new SolidColorBrush(Color.FromRgb(241, 245, 249));
            ServiceStateBadge.BorderBrush = new SolidColorBrush(Color.FromRgb(203, 213, 225));
            ServiceState.Foreground = new SolidColorBrush(Color.FromRgb(71, 85, 105));
            if (_editor is not null)
            {
                try { _editor.Reload(); RefreshOverview(); if (_section is not null) RefreshRows(_originalId); }
                catch (Exception ex) { ShowError(ex); }
            }
            Tell("Cert stopped. Configuration editing is available.");
            UpdateButtons();
        }
    }

    private async void StopCert(object sender, RoutedEventArgs e) => await StopEngineAsync();

    private async Task StopEngineAsync()
    {
        _stop?.Cancel();
        if (_watchTask is not null) await _watchTask;
    }

    private void UpdateButtons()
    {
        if (!IsInitialized) return;
        OpenButton.IsEnabled = !Running;
        SaveButton.IsEnabled = _editor is not null && !Running;
        Visual.VisualStart.IsEnabled = _editor is not null && !Running;
        Visual.VisualStop.IsEnabled = Running;
        ListenAddress.IsEnabled = ListenPort.IsEnabled = ProtocolChoice.IsEnabled = !Running;
        AddButton.IsEnabled = _editor is not null && !Running;
        AddButton.Content = _section?.Key == "shards" && _editor?.Document["shards"]!.AsArray().Count > 0 ? "Add shard..." : "+ Add";
        DuplicateButton.Content = _section?.Key == "shards" ? "Clone shard..." : "Duplicate";
        DuplicateButton.IsEnabled = DeleteButton.IsEnabled = Records.SelectedItem is RowChoice && !Running;
        ApplyButton.IsEnabled = _formRow is not null && !Running;
        Visual.SetHostRunning(Running);
        UpdateNavigationBadges();

        if (_editor is not null)
        {
            var dirty = _editor.IsDirty || _formDirty;
            FileLabel.Text = (dirty ? "● Unsaved · " : "") + _editor.Path;
            UnsavedPill.Visibility = dirty ? Visibility.Visible : Visibility.Collapsed;
            var changeCount = _editor.Changes().Count;
            UnsavedPillText.Text = changeCount > 0 ? $"● {changeCount} staged change(s)" : "● Unapplied form edits";
            SidebarDraftState.Text = Running ? "ENGINE ACTIVE" : dirty ? "DRAFT MODIFIED" : "WORKSPACE CLEAN";
            SidebarDraftState.Foreground = Running
                ? new SolidColorBrush(Color.FromRgb(52, 211, 153))
                : dirty
                    ? new SolidColorBrush(Color.FromRgb(251, 191, 36))
                    : new SolidColorBrush(Color.FromRgb(148, 163, 184));
            SidebarChangeSummary.Text = Running
                ? ServiceState.Text
                : dirty
                    ? $"{changeCount} staged edit(s) ready to review"
                    : "All changes saved to disk";
        }
    }

    private async void WindowClosing(object? sender, CancelEventArgs e)
    {
        if (_allowClose) return;
        e.Cancel = true;
        if (_closing) return;
        if (Running && _dialogs.Ask(this, "Stop the Cert running in this window and close?", "Close manager", MessageBoxButton.YesNo) != MessageBoxResult.Yes) return;
        if (!Running && !DiscardDocument()) return;
        _closing = true;
        await StopEngineAsync();
        _logging.Dispose();
        _allowClose = true;
        Close();
    }
}
