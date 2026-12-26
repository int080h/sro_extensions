using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Media;

namespace SroExtCert.Desktop.Editing;

public sealed class FormStackPanel : StackPanel
{
    private const double ColumnGap = 16;
    private const double RowGap = 2;

    protected override Size MeasureOverride(Size constraint)
    {
        if (Children.Count == 0 || Children.Count % 3 != 0 || double.IsInfinity(constraint.Width) || constraint.Width < 340)
            return base.MeasureOverride(constraint);

        var fieldCount = Children.Count / 3;
        var colWidth = Math.Max(140, (constraint.Width - ColumnGap) / 2);
        var cellSize = new Size(colWidth, double.PositiveInfinity);
        var totalHeight = 0d;

        for (var f = 0; f < fieldCount; f += 2)
        {
            var h1 = MeasureField(f, cellSize);
            var h2 = f + 1 < fieldCount ? MeasureField(f + 1, cellSize) : 0;
            totalHeight += Math.Max(h1, h2) + (f + 2 < fieldCount ? RowGap : 0);
        }

        return new Size(constraint.Width, totalHeight);
    }

    protected override Size ArrangeOverride(Size arrangeSize)
    {
        if (Children.Count == 0 || Children.Count % 3 != 0 || arrangeSize.Width < 340)
            return base.ArrangeOverride(arrangeSize);

        var fieldCount = Children.Count / 3;
        var colWidth = Math.Max(140, (arrangeSize.Width - ColumnGap) / 2);
        var y = 0d;

        for (var f = 0; f < fieldCount; f += 2)
        {
            var h1 = ArrangeField(f, 0, y, colWidth);
            var h2 = f + 1 < fieldCount ? ArrangeField(f + 1, colWidth + ColumnGap, y, colWidth) : 0;
            y += Math.Max(h1, h2) + RowGap;
        }

        return new Size(arrangeSize.Width, Math.Max(arrangeSize.Height, y));
    }

    private double MeasureField(int fieldIndex, Size cellSize)
    {
        var i = fieldIndex * 3;
        Children[i].Measure(cellSize);
        Children[i + 1].Measure(cellSize);
        Children[i + 2].Measure(cellSize);
        return Children[i].DesiredSize.Height + Children[i + 1].DesiredSize.Height + Children[i + 2].DesiredSize.Height;
    }

    private double ArrangeField(int fieldIndex, double x, double y, double width)
    {
        var i = fieldIndex * 3;
        var h0 = Children[i].DesiredSize.Height;
        var h1 = Children[i + 1].DesiredSize.Height;
        var h2 = Children[i + 2].DesiredSize.Height;

        Children[i].Arrange(new Rect(x, y, width, h0));
        Children[i + 1].Arrange(new Rect(x, y + h0, width, h1));
        Children[i + 2].Arrange(new Rect(x, y + h0 + h1, width, h2));
        return h0 + h1 + h2;
    }
}

public sealed class NavIconConverter : IValueConverter
{
    public object Convert(object? value, Type targetType, object? parameter, CultureInfo culture)
    {
        var title = value as string ?? "";
        var mode = parameter as string ?? "Icon";

        if (mode == "Category")
        {
            return title switch
            {
                "Overview" => "OPERATIONS",
                "Shards" => "TOPOLOGY & ROUTING",
                "Divisions" => "DOMAINS & SCHEMA",
                _ => ""
            };
        }

        if (mode == "CategoryVisibility")
        {
            return title is "Overview" or "Shards" or "Divisions" ? Visibility.Visible : Visibility.Collapsed;
        }

        var path = title switch
        {
            "Overview" => "M 2 3 L 7 3 L 7 8 L 2 8 Z M 9 3 L 14 3 L 14 6 L 9 6 Z M 9 8 L 14 8 L 14 13 L 9 13 Z M 2 10 L 7 10 L 7 13 L 2 13 Z",
            "Shards" => "M 8 1.5 L 14 6.5 L 8 14.5 L 2 6.5 Z",
            "Machines" => "M 2 3 L 14 3 L 14 7 L 2 7 Z M 2 9 L 14 9 L 14 13 L 2 13 Z M 4 5 L 5 5 M 4 11 L 5 11",
            "Server nodes" => "M 5 5 L 11 5 L 11 11 L 5 11 Z M 8 2 L 8 5 M 8 11 L 8 14 M 2 8 L 5 8 M 11 8 L 14 8",
            "Connections" => "M 3 11 L 6 11 L 10 5 L 13 5 M 2 11 A 1.5 1.5 0 1 1 5 11 A 1.5 1.5 0 1 1 2 11 M 11 5 A 1.5 1.5 0 1 1 14 5 A 1.5 1.5 0 1 1 11 5",
            "Divisions" => "M 8 2 L 14 5 L 8 8 L 2 5 Z M 2 8.5 L 8 11.5 L 14 8.5 M 2 11.5 L 8 14.5 L 14 11.5",
            "Farms" => "M 2 13 L 2 6 L 8 2.5 L 14 6 L 14 13 Z M 6 13 L 6 9 L 10 9 L 10 13",
            "Farm content" => "M 3 3 L 13 3 L 13 13 L 3 13 Z M 6 7 L 10 7 M 6 10 L 10 10",
            "Modules" => "M 8 2 L 13.5 5 L 13.5 11 L 8 14 L 2.5 11 L 2.5 5 Z M 2.5 5 L 8 8 L 13.5 5 M 8 8 L 8 14",
            _ => "M 4 2.5 L 12 2.5 L 12 13.5 L 8 11 L 4 13.5 Z"
        };
        return Geometry.Parse(path);
    }

    public object ConvertBack(object? value, Type targetType, object? parameter, CultureInfo culture) => Binding.DoNothing;
}

public sealed class NavCountConverter : IMultiValueConverter
{
    public object Convert(object[] values, Type targetType, object? parameter, CultureInfo culture)
    {
        if (values.Length < 2 || values[0] is not string title || values[1] is not IReadOnlyDictionary<string, string> map)
            return "";
        return map.TryGetValue(title, out var badge) ? badge : "";
    }

    public object[] ConvertBack(object value, Type[] targetTypes, object parameter, CultureInfo culture) => [];
}

