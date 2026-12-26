using System.Globalization;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using SroExtCert.Monitoring;

namespace SroExtCert.Desktop.Visualization;

internal enum ChartMetric { Traffic, DirectSessions, ReportedRunning, Activity, HostUtilization, ResponseTime }

internal sealed class TrafficChart : FrameworkElement
{
    private sealed record Series(string Name, Color Color, Func<TrafficPoint, double?> Value)
    {
        public Brush Brush => new SolidColorBrush(Color);
    }

    public IReadOnlyList<TrafficPoint> Points { get; set; } = [];
    public ChartMetric Metric { get; set; } = ChartMetric.Activity;
    public string EmptyText { get; set; } = "Start Cert to collect metrics.";
    private readonly HashSet<string> _hidden = [];
    private readonly List<(Rect Bounds, string Name)> _legend = [];
    private double? _hover;
    internal IReadOnlyCollection<string> HiddenSeries => _hidden;

    private Series[] CurrentSeries => Metric switch
    {
        ChartMetric.Traffic => [
            new("Received KiB/s", Color.FromRgb(56, 189, 248), p => p.ReceivedKiB),
            new("Sent KiB/s", Color.FromRgb(129, 140, 248), p => p.SentKiB)
        ],
        ChartMetric.DirectSessions => [
            new("Direct TCP sessions", Color.FromRgb(56, 189, 248), p => p.DirectSessions)
        ],
        ChartMetric.ReportedRunning => [
            new("Running nodes", Color.FromRgb(52, 211, 153), p => p.ReportedRunning)
        ],
        ChartMetric.HostUtilization => [
            new("Host CPU max %", Color.FromRgb(251, 191, 36), p => p.CpuMaximum),
            new("Host RAM max %", Color.FromRgb(167, 139, 250), p => p.MemoryMaximum)
        ],
        ChartMetric.ResponseTime => [
            new("Probe RTT max ms", Color.FromRgb(251, 113, 133), p => p.RoundTripMaximum)
        ],
        _ => [
            new("Direct TCP sessions", Color.FromRgb(56, 189, 248), p => p.DirectSessions),
            new("Running nodes", Color.FromRgb(52, 211, 153), p => p.ReportedRunning),
            new("Starting / pending", Color.FromRgb(251, 191, 36), p => p.Starting),
            new("Warning / exiting", Color.FromRgb(251, 113, 133), p => p.Warnings),
            new("Stable cords", Color.FromRgb(96, 165, 250), p => p.StableCords),
            new("Overlap jobs", Color.FromRgb(192, 132, 252), p => p.OverlapJobs)
        ]
    };

    internal void ToggleSeries(string name)
    {
        if (!_hidden.Add(name)) _hidden.Remove(name);
        InvalidateVisual();
    }

    protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
    {
        base.OnMouseLeftButtonDown(e);
        var item = _legend.FirstOrDefault(l => l.Bounds.Contains(e.GetPosition(this)));
        if (item.Name is null) return;
        ToggleSeries(item.Name);
        e.Handled = true;
    }

    protected override void OnMouseMove(MouseEventArgs e) { base.OnMouseMove(e); _hover = e.GetPosition(this).X; InvalidateVisual(); }
    protected override void OnMouseLeave(MouseEventArgs e) { base.OnMouseLeave(e); _hover = null; ToolTip = null; InvalidateVisual(); }

    protected override void OnRender(DrawingContext dc)
    {
        var width = ActualWidth;
        var height = ActualHeight;
        dc.DrawRoundedRectangle(
            new SolidColorBrush(Color.FromRgb(15, 23, 42)),
            new Pen(new SolidColorBrush(Color.FromRgb(30, 41, 59)), 1),
            new Rect(0, 0, width, height),
            10, 10);
        if (width < 280 || height < 80) return;

        var foreground = new SolidColorBrush(Color.FromRgb(148, 163, 184));
        var brightText = new SolidColorBrush(Color.FromRgb(226, 232, 240));
        void Label(string value, double x, double y, Brush color, double size = 10, double maxWidth = 1000, bool bold = false)
        {
            var text = new FormattedText(
                value,
                CultureInfo.InvariantCulture,
                FlowDirection.LeftToRight,
                new Typeface(new FontFamily("Segoe UI"), FontStyles.Normal, bold ? FontWeights.SemiBold : FontWeights.Normal, FontStretches.Normal),
                size,
                color,
                VisualTreeHelper.GetDpi(this).PixelsPerDip)
            {
                MaxTextWidth = Math.Max(1, maxWidth),
                MaxLineCount = 1,
                Trimming = TextTrimming.CharacterEllipsis
            };
            dc.DrawText(text, new Point(x, y));
        }

        var all = CurrentSeries;
        var visible = all.Where(s => !_hidden.Contains(s.Name)).ToArray();
        Label(Metric switch
        {
            ChartMetric.Traffic => "NETWORK THROUGHPUT · KiB/s",
            ChartMetric.HostUtilization => "HOST UTILIZATION · %",
            ChartMetric.ResponseTime => "NATIVE PROBE LATENCY · ms",
            _ => "LIVE SERVER TELEMETRY · counts"
        }, 14, 7, brightText, 9.5, 400, true);

        var legendBox = new Rect(10, 26, Math.Min(232, width * 0.35), Math.Max(20, height - 34));
        dc.DrawRoundedRectangle(new SolidColorBrush(Color.FromRgb(30, 41, 59)), null, legendBox, 7, 7);
        _legend.Clear();
        var legendRowHeight = Math.Min(17.5, (legendBox.Height - 8) / all.Length);
        for (var i = 0; i < all.Length; i++)
        {
            var value = Points.Count == 0 ? null : all[i].Value(Points[^1]);
            var row = new Rect(legendBox.X + 6, legendBox.Y + 4 + i * legendRowHeight, legendBox.Width - 12, legendRowHeight);
            _legend.Add((row, all[i].Name));
            var isHidden = _hidden.Contains(all[i].Name);
            var color = isHidden ? new SolidColorBrush(Color.FromRgb(100, 116, 139)) : all[i].Brush;
            dc.DrawRoundedRectangle(color, null, new Rect(row.X + 2, row.Y + 5, 10, 4), 2, 2);
            Label("(" + (value?.ToString("0.#", CultureInfo.InvariantCulture) ?? "-") + ") " + all[i].Name, row.X + 18, row.Y, isHidden ? foreground : brightText, Math.Min(10, legendRowHeight - 1), row.Width - 20);
        }

        var plot = new Rect(legendBox.Right + 38, 28, Math.Max(1, width - legendBox.Right - 52), Math.Max(1, height - 46));
        var maximum = Metric == ChartMetric.HostUtilization
            ? 100
            : Math.Max(Metric == ChartMetric.Traffic ? 1 : 2, Points.SelectMany(p => visible.Select(s => s.Value(p) ?? 0)).DefaultIfEmpty().Max() * 1.15);

        for (var row = 0; row < 4; row++)
        {
            var y = plot.Y + plot.Height * row / 3;
            var pen = new Pen(new SolidColorBrush(Color.FromRgb(30, 41, 59)), 1);
            dc.DrawLine(pen, new(plot.X, y), new(plot.Right, y));
            Label((maximum * (1 - row / 3d)).ToString("0.#"), legendBox.Right + 4, y - 7, foreground, 9, 32);
        }

        if (Points.Count == 0)
        {
            Label(EmptyText, plot.X + 12, plot.Y + 14, foreground, 10.5, plot.Width - 20);
            return;
        }

        var span = (Points[^1].Time - Points[0].Time).TotalSeconds;
        foreach (var series in visible)
        {
            var lineGeo = new StreamGeometry();
            var areaGeo = new StreamGeometry();
            Point firstPt = default, lastPt = default;
            var hasPoints = false;

            using (var linePath = lineGeo.Open())
            using (var areaPath = areaGeo.Open())
            {
                var started = false;
                foreach (var sample in Points)
                {
                    var value = series.Value(sample);
                    if (value is null) { started = false; continue; }
                    var point = new Point(
                        plot.X + (span <= 0 ? 0 : (sample.Time - Points[0].Time).TotalSeconds / span) * plot.Width,
                        plot.Bottom - Math.Clamp(value.Value / maximum, 0, 1) * plot.Height);
                    if (!started)
                    {
                        linePath.BeginFigure(point, false, false);
                        areaPath.BeginFigure(new Point(point.X, plot.Bottom), true, true);
                        areaPath.LineTo(point, false, false);
                        firstPt = point;
                        started = true;
                        hasPoints = true;
                    }
                    else
                    {
                        linePath.LineTo(point, true, false);
                        areaPath.LineTo(point, false, false);
                    }
                    lastPt = point;
                }
                if (hasPoints)
                {
                    areaPath.LineTo(new Point(lastPt.X, plot.Bottom), false, false);
                }
            }

            if (hasPoints)
            {
                var fill = new LinearGradientBrush(
                    Color.FromArgb(42, series.Color.R, series.Color.G, series.Color.B),
                    Color.FromArgb(2, series.Color.R, series.Color.G, series.Color.B),
                    90);
                dc.DrawGeometry(fill, null, areaGeo);
                dc.DrawGeometry(null, new Pen(series.Brush, 1.7), lineGeo);
            }
        }

        Label(Points[0].Time.ToLocalTime().ToString("HH:mm:ss"), plot.X, plot.Bottom + 2, foreground, 9);
        Label(Points[^1].Time.ToLocalTime().ToString("HH:mm:ss"), plot.Right - 50, plot.Bottom + 2, foreground, 9);

        if (_hover is double hover && hover >= plot.X && hover <= plot.Right)
        {
            dc.DrawLine(new Pen(new SolidColorBrush(Color.FromRgb(148, 163, 184)), 1) { DashStyle = DashStyles.Dash }, new(hover, plot.Y), new(hover, plot.Bottom));
            var position = (hover - plot.X) / plot.Width;
            var sample = Points.MinBy(p => Math.Abs((span <= 0 ? 0 : (p.Time - Points[0].Time).TotalSeconds / span) - position))!;
            ToolTip = sample.Time.ToLocalTime().ToString("HH:mm:ss.fff") + "\n" +
                      string.Join("\n", visible.Select(s => s.Name + ": " + (s.Value(sample)?.ToString("0.#") ?? "Not reported")));
        }
    }
}
