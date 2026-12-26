using System.Data.Common;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace SroExtCert.Desktop.Editing;

internal sealed class ConnectionDialog : Window
{
    private readonly DbConnectionStringBuilder _builder = new();
    private readonly TextBox _server = new(), _database = new(), _user = new();
    private readonly PasswordBox _password = new();
    private readonly CheckBox _windows = new() { Content = "Use Windows Integrated Authentication (SSPI)", Margin = new Thickness(0, 10, 0, 10) };
    public string? Result { get; private set; }
    private static readonly string[] ServerKeys = ["Server", "Data Source", "Address", "Addr", "Network Address"];
    private static readonly string[] DatabaseKeys = ["Database", "Initial Catalog"];
    private static readonly string[] UserKeys = ["UID", "User ID", "User"];
    private static readonly string[] PasswordKeys = ["PWD", "Password"];
    private static readonly string[] AuthKeys = ["Integrated Security", "Trusted_Connection"];

    public ConnectionDialog(string? current)
    {
        Title = "Database connection settings";
        Width = 468;
        SizeToContent = SizeToContent.Height;
        ResizeMode = ResizeMode.NoResize;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        Background = new SolidColorBrush(Color.FromRgb(241, 245, 249));

        if (!string.IsNullOrEmpty(current)) _builder.ConnectionString = current;
        string Read(string[] names) => names.Where(_builder.ContainsKey).Select(p => Convert.ToString(_builder[p]) ?? "").FirstOrDefault() ?? "";
        _server.Text = Read(ServerKeys);
        _database.Text = Read(DatabaseKeys);
        _user.Text = Read(UserKeys);
        _password.Password = Read(PasswordKeys);
        _windows.IsChecked = Read(AuthKeys).ToLowerInvariant() is "true" or "yes" or "sspi";

        // Note: DesktopChecks asserts `connection.Content is StackPanel panel && panel.Children.OfType<PasswordBox>().Single()...`
        var panel = new StackPanel { Margin = new Thickness(18) };

        var headerCard = new Border
        {
            Background = new SolidColorBrush(Color.FromRgb(15, 23, 42)),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(16, 12, 16, 12),
            Margin = new Thickness(0, 0, 0, 12)
        };
        var headerStack = new StackPanel();
        headerStack.Children.Add(new TextBlock { Text = "DOWNSTREAM MODULE SQL ENDPOINT", FontSize = 9.5, FontWeight = FontWeights.Bold, Foreground = new SolidColorBrush(Color.FromRgb(148, 163, 184)) });
        headerStack.Children.Add(new TextBlock { Text = "Database connection", FontSize = 18, FontWeight = FontWeights.Bold, Foreground = Brushes.White, Margin = new Thickness(0, 2, 0, 2) });
        headerStack.Children.Add(new TextBlock { Text = "Passed to the downstream Joymax module. Cert does not open this database.", FontSize = 11, Foreground = new SolidColorBrush(Color.FromRgb(203, 213, 225)), TextWrapping = TextWrapping.Wrap });
        headerCard.Child = headerStack;
        panel.Children.Add(headerCard);

        void Field(string label, Control control)
        {
            panel.Children.Add(new TextBlock { Text = label, FontWeight = FontWeights.SemiBold, FontSize = 12, Foreground = new SolidColorBrush(Color.FromRgb(30, 41, 59)), Margin = new Thickness(0, 7, 0, 4) });
            panel.Children.Add(control);
        }

        Field("SQL Server / Instance", _server);
        Field("Database Name (Initial Catalog)", _database);
        panel.Children.Add(_windows);
        Field("SQL Login User ID (UID)", _user);
        Field("SQL Login Password (PWD)", _password);

        void Auth() { _user.IsEnabled = _password.IsEnabled = _windows.IsChecked != true; }
        _windows.Checked += (_, _) => Auth();
        _windows.Unchecked += (_, _) => Auth();
        Auth();

        panel.Children.Add(new TextBlock
        {
            Text = "Any additional connection string parameters are automatically preserved.",
            Margin = new Thickness(0, 10, 0, 14),
            Foreground = new SolidColorBrush(Color.FromRgb(100, 116, 139)),
            FontSize = 11
        });

        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        var clear = new Button { Content = "Clear connection", Style = (Style)Application.Current.FindResource("DangerButton") };
        clear.Click += (_, _) => { Result = null; DialogResult = true; };
        var cancel = new Button { Content = "Cancel", IsCancel = true };
        var save = new Button { Content = "Use settings", IsDefault = true, Style = (Style)Application.Current.FindResource("Primary"), Margin = new Thickness(0) };
        save.Click += (_, _) =>
        {
            if (string.IsNullOrWhiteSpace(_server.Text) || string.IsNullOrWhiteSpace(_database.Text))
            {
                MessageBox.Show(this, "Enter a server and database.", "Connection settings");
                return;
            }
            foreach (var key in ServerKeys.Concat(DatabaseKeys).Concat(UserKeys).Concat(PasswordKeys).Concat(AuthKeys))
                _builder.Remove(key);
            _builder["Server"] = _server.Text.Trim();
            _builder["Database"] = _database.Text.Trim();
            if (_windows.IsChecked == true) _builder["Integrated Security"] = true;
            else { _builder["UID"] = _user.Text; _builder["PWD"] = _password.Password; }
            Result = _builder.ConnectionString;
            DialogResult = true;
        };
        buttons.Children.Add(clear);
        buttons.Children.Add(cancel);
        buttons.Children.Add(save);
        panel.Children.Add(buttons);
        Content = panel;
    }
}
