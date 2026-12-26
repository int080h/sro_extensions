using System.Windows;
namespace SroExtCert.Desktop;

public partial class App : Application
{
    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        string? path = null;
        if (e.Args.Length == 2 && e.Args[0] == "--config") path = System.IO.Path.GetFullPath(e.Args[1]);
        var window = new MainWindow(path);
        MainWindow = window; window.Show();
    }
}
