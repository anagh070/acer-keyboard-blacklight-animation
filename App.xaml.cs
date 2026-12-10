using System.Windows;
using System.Windows.Threading;

namespace KeyboardBacklightApp;

public partial class App : Application
{
    public App()
    {
        DispatcherUnhandledException += OnDispatcherUnhandledException;
        AppDomain.CurrentDomain.UnhandledException += OnDomainUnhandledException;
    }

    private void OnDispatcherUnhandledException(object sender, DispatcherUnhandledExceptionEventArgs e)
    {
        if (MainWindow is MainWindow main)
        {
            main.EmergencyStopAndRestore();
        }
        MessageBox.Show(
            $"An unexpected error occurred and the keyboard backlight was restored:\n\n{e.Exception.Message}",
            "Keyboard Backlight Controller",
            MessageBoxButton.OK,
            MessageBoxImage.Error);
        e.Handled = true;
        Shutdown(1);
    }

    private void OnDomainUnhandledException(object sender, UnhandledExceptionEventArgs e)
    {
        try
        {
            if (MainWindow is MainWindow main)
            {
                main.EmergencyStopAndRestore();
            }
        }
        catch
        {
            // Best-effort cleanup on fatal domain exception.
        }
    }
}
