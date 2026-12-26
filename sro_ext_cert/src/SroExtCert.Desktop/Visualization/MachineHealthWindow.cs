using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Data;
using System.Windows.Media;
using System.Windows.Threading;
using SroExtCert.Configuration;
using SroExtCert.Monitoring;

namespace SroExtCert.Desktop.Visualization;

internal sealed class MachineHealthWindow : Window
{
    private readonly Func<(CertificationDocument? Document, MonitorSnapshot Snapshot)> _read;
    private readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromSeconds(1) };
    internal DataGrid Hosts { get; } = new()
    {
        AutoGenerateColumns = false,
        IsReadOnly = true,
        CanUserAddRows = false,
        SelectionMode = DataGridSelectionMode.Single,
        HeadersVisibility = DataGridHeadersVisibility.Column,
        Background = Brushes.White,
        MaxHeight = 120
    };
    internal TextBlock CoreDetails { get; } = new()
    {
        FontSize = 11.5,
        LineHeight = 19,
        Foreground = new SolidColorBrush(Color.FromRgb(51, 65, 85)),
        TextWrapping = TextWrapping.Wrap
    };

    private readonly TextBlock _cpuValue = new() { FontSize = 24, FontWeight = FontWeights.Bold, Foreground = new SolidColorBrush(Color.FromRgb(15, 23, 42)) };
    private readonly TextBlock _cpuSub = new() { FontSize = 11, Foreground = new SolidColorBrush(Color.FromRgb(100, 116, 139)), Margin = new Thickness(0, 2, 0, 6) };
    private readonly Border _cpuFill = new() { Height = 8, CornerRadius = new CornerRadius(4), HorizontalAlignment = HorizontalAlignment.Left, Background = new SolidColorBrush(Color.FromRgb(79, 70, 229)) };

    private readonly TextBlock _ramValue = new() { FontSize = 24, FontWeight = FontWeights.Bold, Foreground = new SolidColorBrush(Color.FromRgb(15, 23, 42)) };
    private readonly TextBlock _ramSub = new() { FontSize = 11, Foreground = new SolidColorBrush(Color.FromRgb(100, 116, 139)), Margin = new Thickness(0, 2, 0, 6) };
    private readonly Border _ramFill = new() { Height = 8, CornerRadius = new CornerRadius(4), HorizontalAlignment = HorizontalAlignment.Left, Background = new SolidColorBrush(Color.FromRgb(5, 150, 105)) };

    private readonly UniformGrid _coresGrid = new() { Columns = 2, Margin = new Thickness(0, 0, 0, 10) };
    private readonly Border _statePill = new() { CornerRadius = new CornerRadius(5), Padding = new Thickness(8, 3, 8, 3), VerticalAlignment = VerticalAlignment.Center };
    private readonly TextBlock _stateText = new() { FontSize = 11, FontWeight = FontWeights.Bold };

    private sealed record HostRow(int Id, string Machine, string State, string Cpu, string Memory, string Cores, string Age, MachineTelemetry? Sample);

    internal MachineHealthWindow(Func<(CertificationDocument?, MonitorSnapshot)> read)
    {
        _read = read;
        Title = "Host health";
        Width = 840;
        Height = 650;
        MinWidth = 650;
        MinHeight = 450;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        Background = new SolidColorBrush(Color.FromRgb(241, 245, 249));

        var root = new Grid { Margin = new Thickness(18) };
        root.RowDefinitions.Add(new() { Height = GridLength.Auto });
        root.RowDefinitions.Add(new() { Height = GridLength.Auto });
        root.RowDefinitions.Add(new() { Height = GridLength.Auto });
        root.RowDefinitions.Add(new() { Height = new GridLength(1, GridUnitType.Star) });

        // Header Banner
        var headerCard = new Border
        {
            Background = new SolidColorBrush(Color.FromRgb(15, 23, 42)),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(18, 14, 18, 14),
            Margin = new Thickness(0, 0, 0, 12)
        };
        var headerDock = new DockPanel();
        _statePill.Child = _stateText;
        DockPanel.SetDock(_statePill, Dock.Right);
        headerDock.Children.Add(_statePill);
        var headerStack = new StackPanel();
        headerStack.Children.Add(new TextBlock { Text = "MACHINE TELEMETRY & PROCESSOR HEALTH", FontSize = 9.5, FontWeight = FontWeights.Bold, Foreground = new SolidColorBrush(Color.FromRgb(148, 163, 184)) });
        headerStack.Children.Add(new TextBlock { Text = "Host health", FontSize = 20, FontWeight = FontWeights.Bold, Foreground = Brushes.White, Margin = new Thickness(0, 2, 0, 0) });
        headerStack.Children.Add(new TextBlock { Text = "Machine-wide CPU, physical memory, and logical core utilization reported by MachineManager.", FontSize = 11.5, Foreground = new SolidColorBrush(Color.FromRgb(203, 213, 225)), Margin = new Thickness(0, 2, 0, 0) });
        headerDock.Children.Add(headerStack);
        headerCard.Child = headerDock;
        root.Children.Add(headerCard);

        // Hosts Table Card
        foreach (var (header, property, width) in new[]
        {
            ("Machine", "Machine", 170d),
            ("Telemetry State", "State", 135d),
            ("Host CPU", "Cpu", 95d),
            ("Host RAM", "Memory", 95d),
            ("Logical Cores", "Cores", 105d),
            ("Report Age", "Age", 110d)
        })
        {
            Hosts.Columns.Add(new DataGridTextColumn { Header = header, Binding = new Binding(property), Width = width });
        }
        Hosts.SelectionChanged += (_, _) => RefreshCores();
        var tableCard = new Border
        {
            Background = Brushes.White,
            BorderBrush = new SolidColorBrush(Color.FromRgb(226, 232, 240)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(8),
            Margin = new Thickness(0, 0, 0, 12),
            Child = Hosts
        };
        Grid.SetRow(tableCard, 1);
        root.Children.Add(tableCard);

        // CPU & RAM KPI Gauge Cards
        var gauges = new UniformGrid { Columns = 2, Margin = new Thickness(0, 0, 0, 12) };
        gauges.Children.Add(CreateGaugeCard("HOST CPU UTILIZATION", _cpuValue, _cpuSub, _cpuFill, new Thickness(0, 0, 6, 0)));
        gauges.Children.Add(CreateGaugeCard("PHYSICAL MEMORY IN USE", _ramValue, _ramSub, _ramFill, new Thickness(6, 0, 0, 0)));
        Grid.SetRow(gauges, 2);
        root.Children.Add(gauges);

        // Per-Core Visual Grid + Raw Telemetry Summary
        var bottomStack = new StackPanel();
        bottomStack.Children.Add(_coresGrid);
        bottomStack.Children.Add(new Border
        {
            Background = Brushes.White,
            BorderBrush = new SolidColorBrush(Color.FromRgb(226, 232, 240)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(14, 10, 14, 10),
            Child = CoreDetails
        });
        var details = new ScrollViewer { Content = bottomStack, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        Grid.SetRow(details, 3);
        root.Children.Add(details);

        Content = root;
        Loaded += (_, _) => { RefreshNow(); _timer.Start(); };
        Closed += (_, _) => _timer.Stop();
        _timer.Tick += (_, _) => RefreshNow();
    }

    private static Border CreateGaugeCard(string label, TextBlock valueText, TextBlock subText, Border barFill, Thickness margin)
    {
        var stack = new StackPanel();
        stack.Children.Add(new TextBlock { Text = label, FontSize = 10, FontWeight = FontWeights.Bold, Foreground = new SolidColorBrush(Color.FromRgb(100, 116, 139)) });
        stack.Children.Add(valueText);
        stack.Children.Add(subText);
        var track = new Border
        {
            Height = 8,
            CornerRadius = new CornerRadius(4),
            Background = new SolidColorBrush(Color.FromRgb(241, 245, 249)),
            Child = barFill
        };
        stack.Children.Add(track);
        return new Border
        {
            Background = Brushes.White,
            BorderBrush = new SolidColorBrush(Color.FromRgb(226, 232, 240)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(14, 10, 14, 10),
            Margin = margin,
            Child = stack
        };
    }

    internal void RefreshNow()
    {
        var (document, snapshot) = _read();
        if (document is null) return;
        var selected = (Hosts.SelectedItem as HostRow)?.Id;
        var modules = document.Modules.ToDictionary(m => m.Id, m => m.Name);
        var rows = document.ServerMachines.Select(machine =>
        {
            var manager = document.ServerBodies.FirstOrDefault(n => n.MachineId == machine.Id && modules[n.ModuleId] == "MachineManager");
            var sample = manager is null ? null : snapshot.Machines.GetValueOrDefault(manager.Id);
            var fresh = sample is not null && snapshot.Running && snapshot.Sessions.Any(s => s.Id == sample.SourceSession) && DateTimeOffset.UtcNow - sample.ReceivedAt < TimeSpan.FromSeconds(15);
            return new HostRow(
                machine.Id,
                "#" + machine.Id + " " + machine.Name,
                sample is null ? "Not received" : fresh ? "Live" : "Stale / historical",
                Value(sample?.Cpu.Current),
                Value(sample?.Memory.Current),
                sample?.ProcessorCount.ToString() ?? "-",
                sample is null ? "-" : Math.Max(0, (DateTimeOffset.UtcNow - sample.ReceivedAt).TotalSeconds).ToString("0.0") + "s",
                sample);
        }).ToArray();
        Hosts.ItemsSource = rows;
        Hosts.SelectedItem = rows.FirstOrDefault(r => r.Id == selected) ?? rows.FirstOrDefault(r => r.Sample is not null) ?? rows.FirstOrDefault();
        RefreshCores();
    }

    private static string Value(int? percent) => percent is null or < 0 ? "Unavailable" : percent + "%";
    private static string Sample(PercentSample value) => Value(value.Current) + "   min " + Value(value.Minimum) + "   max " + Value(value.Maximum) + "   mean " + Value(value.Mean);

    private void RefreshCores()
    {
        _coresGrid.Children.Clear();
        if (Hosts.SelectedItem is not HostRow row || row.Sample is not { } sample)
        {
            _statePill.Background = new SolidColorBrush(Color.FromRgb(51, 65, 85));
            _stateText.Foreground = new SolidColorBrush(Color.FromRgb(203, 213, 225));
            _stateText.Text = "NO TELEMETRY";
            _cpuValue.Text = "—";
            _cpuSub.Text = "Waiting for MachineManager report";
            _cpuFill.Width = 0;
            _ramValue.Text = "—";
            _ramSub.Text = "Waiting for MachineManager report";
            _ramFill.Width = 0;
            CoreDetails.Text = "MachineManager has not supplied a measurement for this host.";
            return;
        }

        var isLive = row.State == "Live";
        _statePill.Background = new SolidColorBrush(isLive ? Color.FromRgb(6, 95, 70) : Color.FromRgb(120, 53, 15));
        _stateText.Foreground = new SolidColorBrush(isLive ? Color.FromRgb(167, 243, 208) : Color.FromRgb(253, 230, 138));
        _stateText.Text = row.State.ToUpperInvariant();

        _cpuValue.Text = Value(sample.Cpu.Current);
        _cpuSub.Text = $"Min {Value(sample.Cpu.Minimum)}  ·  Mean {Value(sample.Cpu.Mean)}  ·  Max {Value(sample.Cpu.Maximum)}";
        _cpuFill.Width = Math.Clamp(sample.Cpu.Current, 0, 100) * 3.4;

        _ramValue.Text = Value(sample.Memory.Current);
        _ramSub.Text = $"Min {Value(sample.Memory.Minimum)}  ·  Mean {Value(sample.Memory.Mean)}  ·  Max {Value(sample.Memory.Maximum)}";
        _ramFill.Width = Math.Clamp(sample.Memory.Current, 0, 100) * 3.4;

        for (var i = 0; i < sample.Cores.Count; i++)
        {
            var c = sample.Cores[i];
            var cardStack = new StackPanel();
            var topLine = new DockPanel();
            topLine.Children.Add(new TextBlock { Text = $"Core {i:00}", FontWeight = FontWeights.Bold, FontSize = 12, Foreground = new SolidColorBrush(Color.FromRgb(15, 23, 42)) });
            var pctLabel = new TextBlock { Text = Value(c.Current), FontWeight = FontWeights.Bold, FontSize = 12, Foreground = new SolidColorBrush(Color.FromRgb(79, 70, 229)), HorizontalAlignment = HorizontalAlignment.Right };
            DockPanel.SetDock(pctLabel, Dock.Right);
            topLine.Children.Add(pctLabel);
            cardStack.Children.Add(topLine);

            var barTrack = new Border
            {
                Height = 6,
                CornerRadius = new CornerRadius(3),
                Background = new SolidColorBrush(Color.FromRgb(241, 245, 249)),
                Margin = new Thickness(0, 5, 0, 5),
                Child = new Border
                {
                    Height = 6,
                    CornerRadius = new CornerRadius(3),
                    HorizontalAlignment = HorizontalAlignment.Left,
                    Width = Math.Clamp(c.Current, 0, 100) * 3.3,
                    Background = new SolidColorBrush(c.Current > 80 ? Color.FromRgb(225, 29, 72) : c.Current > 50 ? Color.FromRgb(217, 119, 6) : Color.FromRgb(79, 70, 229))
                }
            };
            cardStack.Children.Add(barTrack);
            cardStack.Children.Add(new TextBlock
            {
                Text = $"min {Value(c.Minimum)}  ·  mean {Value(c.Mean)}  ·  max {Value(c.Maximum)}",
                FontSize = 10.5,
                Foreground = new SolidColorBrush(Color.FromRgb(100, 116, 139))
            });

            _coresGrid.Children.Add(new Border
            {
                Background = Brushes.White,
                BorderBrush = new SolidColorBrush(Color.FromRgb(226, 232, 240)),
                BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(8),
                Padding = new Thickness(12, 8, 12, 8),
                Margin = new Thickness(i % 2 == 0 ? 0 : 5, 0, i % 2 == 0 ? 5 : 0, 8),
                Child = cardStack
            });
        }

        CoreDetails.Text = row.Machine + " | " + row.State + " | MachineManager #" + sample.NodeId + Environment.NewLine +
                           "Host CPU: " + Sample(sample.Cpu) + Environment.NewLine +
                           "Physical memory in use: " + Sample(sample.Memory) + Environment.NewLine +
                           string.Join(Environment.NewLine, sample.Cores.Select((core, index) => "Core " + index + ": " + Sample(core)));
    }
}
