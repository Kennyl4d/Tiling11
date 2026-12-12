using System.Diagnostics;
using System.Runtime.InteropServices;

namespace Tiling11.Settings;

internal static partial class Native
{
    public const int SW_RESTORE = 9;

    [LibraryImport("user32.dll", EntryPoint = "FindWindowW", StringMarshalling = StringMarshalling.Utf16)]
    public static partial nint FindWindow(string? className, string? windowName);

    [LibraryImport("user32.dll", EntryPoint = "RegisterWindowMessageW", StringMarshalling = StringMarshalling.Utf16)]
    public static partial uint RegisterWindowMessage(string name);

    [LibraryImport("user32.dll", EntryPoint = "PostMessageW")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool PostMessage(nint hwnd, uint msg, nint wParam, nint lParam);

    [LibraryImport("user32.dll")]
    public static partial uint GetDpiForWindow(nint hwnd);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool SetForegroundWindow(nint hwnd);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool ShowWindow(nint hwnd, int cmd);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool IsIconic(nint hwnd);

    /// <summary>Brings an already running settings window to the front.</summary>
    public static void ActivateExistingInstance()
    {
        using var self = Process.GetCurrentProcess();
        foreach (var p in Process.GetProcessesByName(self.ProcessName))
        {
            using (p)
            {
                if (p.Id == self.Id) continue;
                nint hwnd = p.MainWindowHandle;
                if (hwnd == 0) continue;
                if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
                SetForegroundWindow(hwnd);
                return;
            }
        }
    }
}

/// <summary>Talks to the running engine (Tiling11.exe) through its hidden window.</summary>
internal static class Engine
{
    private const string WindowClass = "Tiling11.EngineWindow";
    public const int ReloadConfig = 1;
    public const int Retile = 2;
    public const int HotkeysSuspend = 4;
    public const int HotkeysResume = 5;

    private static readonly uint CommandMessage = Native.RegisterWindowMessage("Tiling11.Command");

    public static bool IsRunning => Native.FindWindow(WindowClass, null) != 0;

    public static void Send(int command)
    {
        nint hwnd = Native.FindWindow(WindowClass, null);
        if (hwnd != 0) Native.PostMessage(hwnd, CommandMessage, command, 0);
    }

    public static string ExecutablePath =>
        Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "Tiling11.exe"));

    public static bool Start()
    {
        try
        {
            var exe = ExecutablePath;
            if (!File.Exists(exe)) return false;
            Process.Start(new ProcessStartInfo(exe) { UseShellExecute = true, WorkingDirectory = Path.GetDirectoryName(exe)! })?.Dispose();
            return true;
        }
        catch (System.ComponentModel.Win32Exception)
        {
            return false;
        }
    }
}
