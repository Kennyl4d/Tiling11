using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;

namespace Tiling11.Settings;

public static class Program
{
    [STAThread]
    private static int Main(string[] args)
    {
        WinRT.ComWrappersSupport.InitializeComWrappers();
        bool headless = args.Contains("--install-update", StringComparer.OrdinalIgnoreCase);

        Mutex? single = null;
        if (!headless)
        {
            single = new Mutex(true, @"Local\Tiling11.Settings", out bool created);
            if (!created)
            {
                Native.ActivateExistingInstance();
                single.Dispose();
                return 0;
            }
        }

        Application.Start(_p =>
        {
            var context = new DispatcherQueueSynchronizationContext(DispatcherQueue.GetForCurrentThread());
            SynchronizationContext.SetSynchronizationContext(context);
            _ = new App();
        });
        GC.KeepAlive(single);
        return 0;
    }
}
