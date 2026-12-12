using System.Runtime.InteropServices;
using System.Text;

namespace Tiling11.Settings;

/// <summary>
/// Keyboard shortcuts. A shortcut is stored as (modifiers &lt;&lt; 8) | virtual key, 0 = not set,
/// with the RegisterHotKey MOD_* flags. Keep names, order and defaults in sync with engine/config.cpp.
/// </summary>
internal static partial class Hotkeys
{
    public const int Alt = 0x1, Ctrl = 0x2, Shift = 0x4, Win = 0x8;
    private const int DefaultMods = Ctrl | Alt | Win;  // a combination Windows itself does not use

    public sealed record Action(string IniKey, string TextKey, string Glyph, int Default);

    public static readonly Action[] All =
    {
        new("ToggleTiling", "hk_toggle", "", Make(DefaultMods, 'T')),
        new("NextLayout", "hk_next_layout", "", Make(DefaultMods, 0x27)),      // Right
        new("PreviousLayout", "hk_prev_layout", "", Make(DefaultMods, 0x25)),  // Left
        new("MoveWindowBack", "hk_move_prev", "", Make(DefaultMods, 0x26)),    // Up
        new("MoveWindowForward", "hk_move_next", "", Make(DefaultMods, 0x28)), // Down
        new("SwapWithMain", "hk_swap_main", "", Make(DefaultMods, 0x0D)),      // Enter
        new("GrowMainArea", "hk_grow_main", "", Make(DefaultMods, 0x21)),      // Page Up
        new("ShrinkMainArea", "hk_shrink_main", "", Make(DefaultMods, 0x22)),  // Page Down
        new("ToggleFloating", "hk_float", "", Make(DefaultMods, 'F')),
        new("Rearrange", "hk_retile", "", Make(DefaultMods, 'R')),
        new("OpenSettings", "hk_settings", "", Make(DefaultMods, 'S')),
    };

    public static int[] Defaults() => All.Select(a => a.Default).ToArray();

    public static int Make(int mods, int vk) => (mods << 8) | (vk & 0xFF);

    public static int Mods(int packed) => (packed >> 8) & (Alt | Ctrl | Shift | Win);

    public static int Key(int packed) => packed & 0xFF;

    // ------------------------------------------------------------------
    // Display
    // ------------------------------------------------------------------
    public static string Format(int packed)
    {
        if (Key(packed) == 0) return Strings.Get("shortcut_none");
        var parts = new List<string>();
        int mods = Mods(packed);
        if ((mods & Ctrl) != 0) parts.Add(Strings.Get("key_ctrl"));
        if ((mods & Win) != 0) parts.Add("Win");
        if ((mods & Alt) != 0) parts.Add("Alt");
        if ((mods & Shift) != 0) parts.Add(Strings.Get("key_shift"));
        parts.Add(KeyName(Key(packed)));
        return string.Join(" + ", parts);
    }

    private static string KeyName(int vk)
    {
        switch (vk)
        {
            case 0x25: return "←";
            case 0x26: return "↑";
            case 0x27: return "→";
            case 0x28: return "↓";
        }
        if (vk is >= 'A' and <= 'Z' or >= '0' and <= '9') return ((char)vk).ToString();
        if (vk is >= 0x70 and <= 0x87) return "F" + (vk - 0x6F);
        // Other keys: the name printed on the user's keyboard layout, in the user's language.
        uint scan = MapVirtualKeyW((uint)vk, 0 /* MAPVK_VK_TO_VSC */);
        bool extended = vk is 0x21 or 0x22 or 0x23 or 0x24 or 0x2D or 0x2E or 0x6F or 0x90 or 0x5D;
        int lparam = (int)(scan << 16) | (extended ? 1 << 24 : 0);
        Span<char> buffer = stackalloc char[64];
        int length = scan == 0 ? 0 : GetKeyName(lparam, buffer);
        if (length > 0)
        {
            string name = new(buffer[..length]);
            return name.Length > 1 ? char.ToUpper(name[0]) + name[1..].ToLowerInvariant() : name;
        }
        return $"0x{vk:X2}";
    }

    // ------------------------------------------------------------------
    // Validation
    // ------------------------------------------------------------------
    public static bool IsModifierKey(int vk) =>
        vk is 0x10 or 0x11 or 0x12 or 0x5B or 0x5C or 0xA0 or 0xA1 or 0xA2 or 0xA3 or 0xA4 or 0xA5 or 0x14 or 0x90 or 0x91;

    // Shortcuts that Windows keeps for itself (with modifiers in the MOD_* encoding).
    private static readonly HashSet<int> Reserved = new()
    {
        Make(Ctrl | Alt, 0x2E),         // Ctrl+Alt+Del
        Make(Ctrl | Shift, 0x1B),       // Ctrl+Shift+Esc
        Make(Alt, 0x09), Make(Alt | Shift, 0x09), Make(Ctrl | Alt, 0x09),  // Alt+Tab
        Make(Alt, 0x73), Make(Alt, 0x1B), Make(Ctrl, 0x1B),
        Make(Win | Shift, 'S'), Make(Win | Shift, 'M'), Make(Win | Shift, 'C'), Make(Win | Shift, 'R'),
        Make(Win | Shift, 0x25), Make(Win | Shift, 0x26), Make(Win | Shift, 0x27), Make(Win | Shift, 0x28),
        Make(Win | Ctrl, 'D'), Make(Win | Ctrl, 0x73), Make(Win | Ctrl, 0x25), Make(Win | Ctrl, 0x27),
        Make(Win | Ctrl, 0x0D), Make(Win | Ctrl, 'C'), Make(Win | Ctrl, 'F'), Make(Win | Ctrl, 'Q'),
        Make(Win | Ctrl, 'N'), Make(Win | Ctrl, 'O'), Make(Win | Ctrl, 'S'), Make(Win | Ctrl, 'V'),
        Make(Win | Ctrl | Shift, 'B'),
        Make(Win | Alt, 'B'), Make(Win | Alt, 'D'), Make(Win | Alt, 'G'), Make(Win | Alt, 'H'),
        Make(Win | Alt, 'K'), Make(Win | Alt, 'R'), Make(Win | Alt, 'T'), Make(Win | Alt, 0x2C),
        Make(Win | Alt, 0x26), Make(Win | Alt, 0x28), Make(Win | Alt, 0x0D),
    };

    /// <summary>Returns the text key of the reason a shortcut cannot be used, or null when it is fine.</summary>
    public static string? Problem(int packed)
    {
        int mods = Mods(packed), vk = Key(packed);
        if (vk == 0) return null;
        if (Reserved.Contains(packed)) return "shortcut_err_reserved";
        // Win plus one key belongs to Windows (Win+E, Win+D, Win+arrows...).
        if (mods == Win) return "shortcut_err_reserved";
        int count = ((mods & Ctrl) != 0 ? 1 : 0) + ((mods & Alt) != 0 ? 1 : 0) + ((mods & Shift) != 0 ? 1 : 0) +
                    ((mods & Win) != 0 ? 1 : 0);
        if (count < 2) return "shortcut_err_modifier";
        // Ctrl+Alt is AltGr on many keyboards: Ctrl+Alt+E types € on Italian and German layouts.
        bool characterKey = vk is (>= '0' and <= '9') or (>= 'A' and <= 'Z') or (>= 0xBA and <= 0xE2);
        if ((mods & (Ctrl | Alt)) == (Ctrl | Alt) && (mods & Win) == 0 && characterKey) return "shortcut_err_altgr";
        return null;
    }

    /// <summary>Shortcuts the engine could not register because another app owns them.</summary>
    public static HashSet<string> ReadConflicts()
    {
        try
        {
            string path = Path.Combine(AppConfig.Directory, "hotkeys.status");
            if (!File.Exists(path)) return new();
            return File.ReadAllText(path, Encoding.ASCII)
                .Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
                .ToHashSet(StringComparer.OrdinalIgnoreCase);
        }
        catch (IOException) { return new(); }
        catch (UnauthorizedAccessException) { return new(); }
    }

    // ------------------------------------------------------------------
    // Keyboard state while recording
    // ------------------------------------------------------------------
    public static int CurrentModifiers()
    {
        static bool Down(int vk) => (GetKeyState(vk) & 0x8000) != 0;
        int mods = 0;
        if (Down(0x11)) mods |= Ctrl;
        if (Down(0x12)) mods |= Alt;
        if (Down(0x10)) mods |= Shift;
        if (Down(0x5B) || Down(0x5C)) mods |= Win;
        return mods;
    }

    [LibraryImport("user32.dll")]
    private static partial short GetKeyState(int vk);

    [LibraryImport("user32.dll")]
    private static partial uint MapVirtualKeyW(uint code, uint mapType);

    [LibraryImport("user32.dll")]
    private static unsafe partial int GetKeyNameTextW(int lParam, char* buffer, int size);

    private static unsafe int GetKeyName(int lParam, Span<char> buffer)
    {
        fixed (char* p = buffer) return GetKeyNameTextW(lParam, p, buffer.Length);
    }
}
