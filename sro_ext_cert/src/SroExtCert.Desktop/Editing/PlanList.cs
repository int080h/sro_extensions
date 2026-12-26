using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Media;

namespace SroExtCert.Desktop.Editing;

public sealed class DiffBadgeConverter : IValueConverter
{
    public object Convert(object? value, Type targetType, object? parameter, CultureInfo culture)
    {
        var text = value as string ?? "";
        var mode = parameter as string ?? "Text";
        if (string.IsNullOrWhiteSpace(text))
            return mode == "Visibility" ? Visibility.Collapsed : Brushes.Transparent;

        var isAdded = text.Contains(": added", StringComparison.OrdinalIgnoreCase) || text.StartsWith("Adds ", StringComparison.OrdinalIgnoreCase);
        var isRemoved = text.Contains(": removed", StringComparison.OrdinalIgnoreCase);
        var isChanged = text.Contains('→') || text.Contains("changed", StringComparison.OrdinalIgnoreCase);
        var isHeading = text == "Proposed changes";

        return mode switch
        {
            "Visibility" => Visibility.Visible,
            "BadgeText" => isHeading ? "DIFF" : isAdded ? "+ ADD" : isRemoved ? "− DEL" : isChanged ? "~ MOD" : "NOTE",
            "BadgeBg" => new SolidColorBrush(isHeading
                ? Color.FromRgb(30, 41, 59)
                : isAdded
                    ? Color.FromRgb(209, 250, 229)
                    : isRemoved
                        ? Color.FromRgb(255, 228, 230)
                        : isChanged
                            ? Color.FromRgb(224, 231, 255)
                            : Color.FromRgb(241, 245, 249)),
            "BadgeFg" => new SolidColorBrush(isHeading
                ? Color.FromRgb(248, 250, 252)
                : isAdded
                    ? Color.FromRgb(6, 95, 70)
                    : isRemoved
                        ? Color.FromRgb(159, 18, 57)
                        : isChanged
                            ? Color.FromRgb(55, 48, 163)
                            : Color.FromRgb(71, 85, 105)),
            _ => text
        };
    }

    public object ConvertBack(object? value, Type targetType, object? parameter, CultureInfo culture) => Binding.DoNothing;
}

internal static class PlanList
{
    private static readonly DiffBadgeConverter Converter = new();

    internal static void Wrap(ListBox list)
    {
        var grid = new FrameworkElementFactory(typeof(Grid));
        grid.SetValue(FrameworkElement.MarginProperty, new Thickness(0, 2, 0, 2));
        grid.SetBinding(UIElement.VisibilityProperty, new Binding(".") { Converter = Converter, ConverterParameter = "Visibility" });

        var col0 = new FrameworkElementFactory(typeof(ColumnDefinition));
        col0.SetValue(ColumnDefinition.WidthProperty, new GridLength(54));
        var col1 = new FrameworkElementFactory(typeof(ColumnDefinition));
        col1.SetValue(ColumnDefinition.WidthProperty, new GridLength(1, GridUnitType.Star));
        grid.AppendChild(col0);
        grid.AppendChild(col1);

        var badgeBorder = new FrameworkElementFactory(typeof(Border));
        badgeBorder.SetValue(Border.CornerRadiusProperty, new CornerRadius(4));
        badgeBorder.SetValue(Border.PaddingProperty, new Thickness(5, 2, 5, 2));
        badgeBorder.SetValue(FrameworkElement.MarginProperty, new Thickness(0, 1, 8, 0));
        badgeBorder.SetValue(FrameworkElement.VerticalAlignmentProperty, VerticalAlignment.Top);
        badgeBorder.SetBinding(Border.BackgroundProperty, new Binding(".") { Converter = Converter, ConverterParameter = "BadgeBg" });

        var badgeText = new FrameworkElementFactory(typeof(TextBlock));
        badgeText.SetValue(TextBlock.FontSizeProperty, 9.5d);
        badgeText.SetValue(TextBlock.FontWeightProperty, FontWeights.Bold);
        badgeText.SetValue(FrameworkElement.HorizontalAlignmentProperty, HorizontalAlignment.Center);
        badgeText.SetBinding(TextBlock.TextProperty, new Binding(".") { Converter = Converter, ConverterParameter = "BadgeText" });
        badgeText.SetBinding(TextBlock.ForegroundProperty, new Binding(".") { Converter = Converter, ConverterParameter = "BadgeFg" });
        badgeBorder.AppendChild(badgeText);
        grid.AppendChild(badgeBorder);

        var text = new FrameworkElementFactory(typeof(TextBlock));
        text.SetValue(Grid.ColumnProperty, 1);
        text.SetBinding(TextBlock.TextProperty, new Binding("."));
        text.SetValue(TextBlock.TextWrappingProperty, TextWrapping.Wrap);
        text.SetValue(TextBlock.FontSizeProperty, 12d);
        text.SetValue(TextBlock.ForegroundProperty, new SolidColorBrush(Color.FromRgb(15, 23, 42)));
        text.SetValue(FrameworkElement.VerticalAlignmentProperty, VerticalAlignment.Center);
        grid.AppendChild(text);

        list.ItemTemplate = new DataTemplate { VisualTree = grid };
        list.ItemContainerStyle = new Style(typeof(ListBoxItem))
        {
            Setters =
            {
                new Setter(Control.HorizontalContentAlignmentProperty, HorizontalAlignment.Stretch),
                new Setter(Control.PaddingProperty, new Thickness(8, 5, 8, 5))
            }
        };
        ScrollViewer.SetHorizontalScrollBarVisibility(list, ScrollBarVisibility.Disabled);
    }
}
