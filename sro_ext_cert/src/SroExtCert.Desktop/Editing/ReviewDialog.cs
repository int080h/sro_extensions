using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace SroExtCert.Desktop.Editing;

internal sealed class ReviewDialog : Window
{
    public ReviewDialog(IReadOnlyList<string> changes, string path)
    {
        Title = "Review configuration changes";
        Width = 720;
        Height = 520;
        MinWidth = 600;
        MinHeight = 380;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        Background = new SolidColorBrush(Color.FromRgb(241, 245, 249));

        var panel = new DockPanel { Margin = new Thickness(18) };

        // Dark Header Banner
        var headerCard = new Border
        {
            Background = new SolidColorBrush(Color.FromRgb(15, 23, 42)),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(18, 14, 18, 14),
            Margin = new Thickness(0, 0, 0, 12)
        };
        var headerStack = new StackPanel();
        headerStack.Children.Add(new TextBlock { Text = "COMMIT & BACKUP VERIFICATION", FontSize = 9.5, FontWeight = FontWeights.Bold, Foreground = new SolidColorBrush(Color.FromRgb(148, 163, 184)) });
        headerStack.Children.Add(new TextBlock { Text = "Save " + changes.Count + " change(s)", FontSize = 20, FontWeight = FontWeights.Bold, Foreground = Brushes.White, Margin = new Thickness(0, 2, 0, 4) });
        headerStack.Children.Add(new TextBlock { Text = "A timestamped backup will be created automatically before replacing:\n" + path, FontSize = 11.5, Foreground = new SolidColorBrush(Color.FromRgb(203, 213, 225)), TextWrapping = TextWrapping.Wrap });
        headerCard.Child = headerStack;
        DockPanel.SetDock(headerCard, Dock.Top);
        panel.Children.Add(headerCard);

        // Action Buttons Footer
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(0, 12, 0, 0) };
        DockPanel.SetDock(buttons, Dock.Bottom);
        buttons.Children.Add(new Button { Content = "Keep editing", IsCancel = true });
        var save = new Button { Content = "Save configuration", Style = (Style)Application.Current.FindResource("Primary"), IsDefault = true, Margin = new Thickness(0) };
        save.Click += (_, _) => DialogResult = true;
        buttons.Children.Add(save);
        panel.Children.Add(buttons);

        // Diff List Card
        var list = new ListBox { ItemsSource = changes, BorderThickness = new Thickness(0), Background = Brushes.Transparent, Padding = new Thickness(4) };
        PlanList.Wrap(list);
        panel.Children.Add(new Border
        {
            Background = Brushes.White,
            BorderBrush = new SolidColorBrush(Color.FromRgb(226, 232, 240)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(8),
            Child = list
        });
        Content = panel;
    }
}
