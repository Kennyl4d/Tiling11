using Microsoft.UI.Xaml;

namespace Tiling11.Settings;

public partial class App : Application
{
    private readonly string[] _args = Environment.GetCommandLineArgs().Skip(1).ToArray();
    private MainWindow? _window;

    public App()
    {
        InitializeComponent();
    }

    protected override async void OnLaunched(LaunchActivatedEventArgs e)
    {
        if (_args.Contains("--install-update", StringComparer.OrdinalIgnoreCase))
        {
            // Started by the engine for an automatic update: no window at all.
            await Updater.RunHeadlessAsync();
            Exit();
            return;
        }

        string? page = null;
        int index = Array.FindIndex(_args, a => a.Equals("--page", StringComparison.OrdinalIgnoreCase));
        if (index >= 0 && index + 1 < _args.Length) page = _args[index + 1];

        _window = new MainWindow(page);
        _window.Activate();
    }
}
