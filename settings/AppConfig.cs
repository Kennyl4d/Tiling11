using System.Text;

namespace Tiling11.Settings;

/// <summary>
/// Reads and writes %APPDATA%\Tiling11\settings.ini, the file the engine reads.
/// Keys, defaults and ranges must stay in sync with engine/config.cpp.
/// </summary>
internal sealed class AppConfig
{
    public bool Enabled = true;
    public int Layout;
    public int MasterRatio = 55;
    public bool NewWindowsFirst;
    public bool RestoreMaximized = true;
    public bool DragSwap = true;
    public int MaxWindows;
    public bool SmartFit = true;

    public int Gap = 8;
    public int MarginTop = 8, MarginBottom = 8, MarginLeft = 8, MarginRight = 8;
    public int AutoHideTaskbarEdge = 2;

    public bool AnimationEnabled = true;
    public int AnimationMs = 250;

    public bool PauseFullscreen = true;
    public bool DetectGames = true;

    public List<string> Excluded = new();

    public bool StartWithWindows = true;
    public bool ShowTrayIcon = true;
    public bool CheckUpdates = true;
    public bool AutoInstallUpdates = true;

    public bool HotkeysEnabled = true;
    public int[] Hotkeys = Settings.Hotkeys.Defaults();

    public static string Directory =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Tiling11");

    public static string FilePath => Path.Combine(Directory, "settings.ini");

    public static DateTime LastWriteUtc() => File.Exists(FilePath) ? File.GetLastWriteTimeUtc(FilePath) : DateTime.MinValue;

    public static AppConfig Load()
    {
        var ini = new Dictionary<string, Dictionary<string, string>>(StringComparer.OrdinalIgnoreCase);
        try
        {
            if (File.Exists(FilePath))
            {
                string section = "";
                // File.ReadAllLines detects the UTF-16 BOM written by Save() and by the engine.
                foreach (var raw in File.ReadAllLines(FilePath))
                {
                    var line = raw.Trim();
                    if (line.Length == 0 || line[0] == ';') continue;
                    if (line[0] == '[' && line[^1] == ']')
                    {
                        section = line[1..^1].Trim();
                        continue;
                    }
                    int eq = line.IndexOf('=');
                    if (eq <= 0) continue;
                    if (!ini.TryGetValue(section, out var keys))
                    {
                        keys = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                        ini[section] = keys;
                    }
                    keys[line[..eq].Trim()] = line[(eq + 1)..].Trim();
                }
            }
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }

        string? Str(string s, string k) => ini.TryGetValue(s, out var d) && d.TryGetValue(k, out var v) ? v : null;
        int Int(string s, string k, int def, int lo, int hi) =>
            int.TryParse(Str(s, k), out var v) ? Math.Clamp(v, lo, hi) : def;
        bool Bool(string s, string k, bool def) => int.TryParse(Str(s, k), out var v) ? v != 0 : def;

        var c = new AppConfig();
        c.Enabled = Bool("Tiling", "Enabled", c.Enabled);
        c.Layout = Int("Tiling", "Layout", c.Layout, 0, 9);
        c.MasterRatio = Int("Tiling", "MasterRatio", c.MasterRatio, 20, 80);
        c.NewWindowsFirst = Bool("Tiling", "NewWindowsFirst", c.NewWindowsFirst);
        c.RestoreMaximized = Bool("Tiling", "RestoreMaximized", c.RestoreMaximized);
        c.DragSwap = Bool("Tiling", "DragSwap", c.DragSwap);
        c.MaxWindows = Int("Tiling", "MaxWindows", c.MaxWindows, 0, 32);
        c.SmartFit = Bool("Tiling", "SmartFit", c.SmartFit);
        c.Gap = Int("Spacing", "Gap", c.Gap, 0, 100);
        c.MarginTop = Int("Spacing", "MarginTop", c.MarginTop, 0, 200);
        c.MarginBottom = Int("Spacing", "MarginBottom", c.MarginBottom, 0, 200);
        c.MarginLeft = Int("Spacing", "MarginLeft", c.MarginLeft, 0, 200);
        c.MarginRight = Int("Spacing", "MarginRight", c.MarginRight, 0, 200);
        c.AutoHideTaskbarEdge = Int("Spacing", "AutoHideTaskbarEdge", c.AutoHideTaskbarEdge, 1, 20);
        c.AnimationEnabled = Bool("Animation", "Enabled", c.AnimationEnabled);
        c.AnimationMs = Int("Animation", "DurationMs", c.AnimationMs, 50, 600);
        c.PauseFullscreen = Bool("Games", "PauseFullscreen", c.PauseFullscreen);
        c.DetectGames = Bool("Games", "DetectGames", c.DetectGames);
        c.Excluded = (Str("Exclusions", "Processes") ?? "")
            .Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .ToList();
        c.StartWithWindows = Bool("General", "StartWithWindows", c.StartWithWindows);
        c.ShowTrayIcon = Bool("General", "ShowTrayIcon", c.ShowTrayIcon);
        c.CheckUpdates = Bool("General", "CheckUpdates", c.CheckUpdates);
        c.AutoInstallUpdates = Bool("General", "AutoInstallUpdates", c.AutoInstallUpdates);
        c.HotkeysEnabled = Bool("Hotkeys", "Enabled", c.HotkeysEnabled);
        for (int i = 0; i < Settings.Hotkeys.All.Length; i++)
        {
            var a = Settings.Hotkeys.All[i];
            c.Hotkeys[i] = Int("Hotkeys", a.IniKey, a.Default, 0, 0xFFF);
        }
        return c;
    }

    public void Save()
    {
        static string B(bool v) => v ? "1" : "0";
        var sb = new StringBuilder();
        sb.AppendLine("[Tiling]");
        sb.AppendLine($"Enabled={B(Enabled)}");
        sb.AppendLine($"Layout={Layout}");
        sb.AppendLine($"MasterRatio={MasterRatio}");
        sb.AppendLine($"NewWindowsFirst={B(NewWindowsFirst)}");
        sb.AppendLine($"RestoreMaximized={B(RestoreMaximized)}");
        sb.AppendLine($"DragSwap={B(DragSwap)}");
        sb.AppendLine($"MaxWindows={MaxWindows}");
        sb.AppendLine($"SmartFit={B(SmartFit)}");
        sb.AppendLine();
        sb.AppendLine("[Spacing]");
        sb.AppendLine($"Gap={Gap}");
        sb.AppendLine($"MarginTop={MarginTop}");
        sb.AppendLine($"MarginBottom={MarginBottom}");
        sb.AppendLine($"MarginLeft={MarginLeft}");
        sb.AppendLine($"MarginRight={MarginRight}");
        sb.AppendLine($"AutoHideTaskbarEdge={AutoHideTaskbarEdge}");
        sb.AppendLine();
        sb.AppendLine("[Animation]");
        sb.AppendLine($"Enabled={B(AnimationEnabled)}");
        sb.AppendLine($"DurationMs={AnimationMs}");
        sb.AppendLine();
        sb.AppendLine("[Games]");
        sb.AppendLine($"PauseFullscreen={B(PauseFullscreen)}");
        sb.AppendLine($"DetectGames={B(DetectGames)}");
        sb.AppendLine();
        sb.AppendLine("[Exclusions]");
        sb.AppendLine($"Processes={string.Join(";", Excluded)}");
        sb.AppendLine();
        sb.AppendLine("[General]");
        sb.AppendLine($"StartWithWindows={B(StartWithWindows)}");
        sb.AppendLine($"ShowTrayIcon={B(ShowTrayIcon)}");
        sb.AppendLine($"CheckUpdates={B(CheckUpdates)}");
        sb.AppendLine($"AutoInstallUpdates={B(AutoInstallUpdates)}");
        sb.AppendLine();
        sb.AppendLine("[Hotkeys]");
        sb.AppendLine($"Enabled={B(HotkeysEnabled)}");
        for (int i = 0; i < Settings.Hotkeys.All.Length; i++)
        {
            sb.AppendLine($"{Settings.Hotkeys.All[i].IniKey}={Hotkeys[i]}");
        }

        System.IO.Directory.CreateDirectory(Directory);
        // UTF-16 LE with BOM: the format GetPrivateProfileString reads natively.
        string temp = FilePath + ".tmp";
        File.WriteAllText(temp, sb.ToString(), Encoding.Unicode);
        File.Move(temp, FilePath, overwrite: true);
    }
}
