using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using SroExtCert.Editing;

namespace SroExtCert.Desktop.Editing;

internal sealed class ConfigurationPlanDialog : Window
{
    internal ConfigurationPlanDialog(ConfigurationPlan plan)
    {
        Title = "Optimize setup";
        Width = 800;
        Height = 560;
        MinWidth = 600;
        MinHeight = 400;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        Background = new SolidColorBrush(Color.FromRgb(241, 245, 249));

        var panel = new DockPanel { Margin = new Thickness(18) };

        // Header Banner
        var headerCard = new Border
        {
            Background = new SolidColorBrush(Color.FromRgb(15, 23, 42)),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(18, 14, 18, 14),
            Margin = new Thickness(0, 0, 0, 12)
        };
        var header = new StackPanel();
        header.Children.Add(new TextBlock { Text = "AUTOMATED TOPOLOGY & BINDING ADVISOR", FontSize = 9.5, FontWeight = FontWeights.Bold, Foreground = new SolidColorBrush(Color.FromRgb(148, 163, 184)) });
        header.Children.Add(new TextBlock
        {
            Text = plan.Changes.Count == 0 ? "Your setup is consistent" : "Review " + plan.Changes.Count + " setup improvement(s)",
            FontSize = 20,
            FontWeight = FontWeights.Bold,
            Foreground = Brushes.White,
            Margin = new Thickness(0, 2, 0, 6)
        });
        foreach (var note in plan.Notes)
        {
            header.Children.Add(new TextBlock
            {
                Text = "• " + note,
                Foreground = new SolidColorBrush(Color.FromRgb(203, 213, 225)),
                FontSize = 11.5,
                TextWrapping = TextWrapping.Wrap,
                Margin = new Thickness(0, 2, 0, 2)
            });
        }
        headerCard.Child = header;
        DockPanel.SetDock(headerCard, Dock.Top);
        panel.Children.Add(headerCard);

        // Footer Buttons
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(0, 12, 0, 0) };
        DockPanel.SetDock(buttons, Dock.Bottom);
        panel.Children.Add(buttons);
        buttons.Children.Add(new Button { Content = "Close", IsCancel = true });
        var apply = new Button
        {
            Content = "Apply to draft",
            Style = (Style)Application.Current.FindResource("Primary"),
            IsEnabled = plan.Changes.Count > 0,
            IsDefault = true,
            Margin = new Thickness(0)
        };
        apply.Click += (_, _) => DialogResult = true;
        buttons.Children.Add(apply);

        // Diff List Card
        var list = new ListBox { ItemsSource = plan.Changes, BorderThickness = new Thickness(0), Background = Brushes.Transparent };
        PlanList.Wrap(list);
        panel.Children.Add(new Border
        {
            Background = Brushes.White,
            BorderBrush = new SolidColorBrush(Color.FromRgb(226, 232, 240)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(10),
            Child = list
        });
        Content = panel;
    }
}
