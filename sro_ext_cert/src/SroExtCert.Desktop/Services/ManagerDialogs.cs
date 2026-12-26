using System.Windows;
using SroExtCert.Desktop.Editing;
namespace SroExtCert.Desktop.Services;

internal interface IManagerDialogs
{
    MessageBoxResult Ask(Window owner, string message, string title, MessageBoxButton buttons);
    void Error(Window owner, string message);
    bool Review(Window owner, IReadOnlyList<string> changes, string path);
}
internal sealed class ManagerDialogs : IManagerDialogs
{
    public MessageBoxResult Ask(Window owner, string message, string title, MessageBoxButton buttons) => MessageBox.Show(owner, message, title, buttons, MessageBoxImage.Question);
    public void Error(Window owner, string message) => MessageBox.Show(owner, message, "SRO Cert Manager", MessageBoxButton.OK, MessageBoxImage.Information);
    public bool Review(Window owner, IReadOnlyList<string> changes, string path) => new ReviewDialog(changes, path) { Owner = owner }.ShowDialog() == true;
}
