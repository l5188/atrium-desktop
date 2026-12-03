using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Atrium.Settings;

// The menu bar's page: its controls only; MainWindow.MenuBar.cs fills and wires them.
public sealed partial class MenuBarPage : UserControl
{
    public MenuBarPage()
    {
        InitializeComponent();
    }

    private void OnLocalizeTemplate(object sender, RoutedEventArgs e)
    {
        if (sender is DependencyObject root) Loc.Localize(root);
    }
}
