#include "common.h"

#include <shlobj.h>

#include <algorithm>
#include <cwctype>

std::wstring ToLower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring ConfigDir() {
    PWSTR base = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &base))) {
        dir = base;
        dir += L"\\Tiling11";
    }
    CoTaskMemFree(base);
    return dir;
}

std::wstring ConfigPath() { return ConfigDir() + L"\\settings.ini"; }

std::wstring HotkeyStatusPath() { return ConfigDir() + L"\\hotkeys.status"; }

// Defaults use Ctrl + Alt + Win, a combination Windows itself does not use.
const wchar_t* const kHotkeyKeys[HK_COUNT] = {
    L"ToggleTiling",   L"NextLayout",     L"PreviousLayout", L"MoveWindowBack", L"MoveWindowForward", L"SwapWithMain",
    L"GrowMainArea",   L"ShrinkMainArea", L"ToggleFloating", L"Rearrange",      L"OpenSettings",
};

namespace {
constexpr UINT kDefaultMods = MOD_CONTROL | MOD_ALT | MOD_WIN;
constexpr UINT Hk(UINT vk) { return (kDefaultMods << 8) | vk; }
}  // namespace

const UINT kHotkeyDefaults[HK_COUNT] = {
    Hk('T'),      // pause / resume tiling
    Hk(VK_RIGHT), // next layout
    Hk(VK_LEFT),  // previous layout
    Hk(VK_UP),    // move window back (towards the main area)
    Hk(VK_DOWN),  // move window forward
    Hk(VK_RETURN),// swap with the main window
    Hk(VK_PRIOR), // enlarge main area (Page Up)
    Hk(VK_NEXT),  // shrink main area (Page Down)
    Hk('F'),      // float / tile the active window
    Hk('R'),      // rearrange windows
    Hk('S'),      // open settings
};

std::wstring ExeDir() {
    wchar_t path[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    std::wstring p(path, n);
    size_t slash = p.find_last_of(L'\\');
    return slash == std::wstring::npos ? p : p.substr(0, slash);
}

namespace {

int ReadInt(const std::wstring& file, const wchar_t* section, const wchar_t* key, int def, int lo, int hi) {
    int v = static_cast<int>(GetPrivateProfileIntW(section, key, def, file.c_str()));
    return std::max(lo, std::min(hi, v));
}

bool ReadBool(const std::wstring& file, const wchar_t* section, const wchar_t* key, bool def) {
    return GetPrivateProfileIntW(section, key, def ? 1 : 0, file.c_str()) != 0;
}

}  // namespace

Config LoadConfig() {
    Config c;
    const std::wstring f = ConfigPath();
    c.enabled = ReadBool(f, L"Tiling", L"Enabled", c.enabled);
    c.layout = ReadInt(f, L"Tiling", L"Layout", c.layout, 0, 9);
    c.masterRatio = ReadInt(f, L"Tiling", L"MasterRatio", c.masterRatio, 20, 80);
    c.newFirst = ReadBool(f, L"Tiling", L"NewWindowsFirst", c.newFirst);
    c.restoreMaximized = ReadBool(f, L"Tiling", L"RestoreMaximized", c.restoreMaximized);
    c.dragSwap = ReadBool(f, L"Tiling", L"DragSwap", c.dragSwap);
    c.maxWindows = ReadInt(f, L"Tiling", L"MaxWindows", c.maxWindows, 0, 32);
    c.smartFit = ReadBool(f, L"Tiling", L"SmartFit", c.smartFit);

    c.gap = ReadInt(f, L"Spacing", L"Gap", c.gap, 0, 100);
    c.marginTop = ReadInt(f, L"Spacing", L"MarginTop", c.marginTop, 0, 200);
    c.marginBottom = ReadInt(f, L"Spacing", L"MarginBottom", c.marginBottom, 0, 200);
    c.marginLeft = ReadInt(f, L"Spacing", L"MarginLeft", c.marginLeft, 0, 200);
    c.marginRight = ReadInt(f, L"Spacing", L"MarginRight", c.marginRight, 0, 200);
    c.autoHideReserve = ReadInt(f, L"Spacing", L"AutoHideTaskbarEdge", c.autoHideReserve, 1, 20);

    c.animate = ReadBool(f, L"Animation", L"Enabled", c.animate);
    c.animMs = ReadInt(f, L"Animation", L"DurationMs", c.animMs, 50, 600);

    c.pauseFullscreen = ReadBool(f, L"Games", L"PauseFullscreen", c.pauseFullscreen);
    c.detectGames = ReadBool(f, L"Games", L"DetectGames", c.detectGames);

    wchar_t buf[8192];
    GetPrivateProfileStringW(L"Exclusions", L"Processes", L"", buf, ARRAYSIZE(buf), f.c_str());
    std::wstring list = buf;
    size_t start = 0;
    while (start <= list.size()) {
        size_t end = list.find(L';', start);
        if (end == std::wstring::npos) end = list.size();
        std::wstring item = list.substr(start, end - start);
        while (!item.empty() && iswspace(item.back())) item.pop_back();
        while (!item.empty() && iswspace(item.front())) item.erase(item.begin());
        if (!item.empty()) c.excluded.push_back(ToLower(item));
        start = end + 1;
    }

    c.startWithWindows = ReadBool(f, L"General", L"StartWithWindows", c.startWithWindows);
    c.showTray = ReadBool(f, L"General", L"ShowTrayIcon", c.showTray);
    c.checkUpdates = ReadBool(f, L"General", L"CheckUpdates", c.checkUpdates);
    c.autoInstallUpdates = ReadBool(f, L"General", L"AutoInstallUpdates", c.autoInstallUpdates);

    c.hotkeys = ReadBool(f, L"Hotkeys", L"Enabled", c.hotkeys);
    for (int i = 0; i < HK_COUNT; ++i) {
        c.hotkey[i] = static_cast<UINT>(ReadInt(f, L"Hotkeys", kHotkeyKeys[i], static_cast<int>(kHotkeyDefaults[i]), 0, 0xFFF));
    }
    return c;
}

void WriteConfigBool(const wchar_t* section, const wchar_t* key, bool value) {
    CreateDirectoryW(ConfigDir().c_str(), nullptr);
    WritePrivateProfileStringW(section, key, value ? L"1" : L"0", ConfigPath().c_str());
}

void WriteConfigInt(const wchar_t* section, const wchar_t* key, int value) {
    CreateDirectoryW(ConfigDir().c_str(), nullptr);
    WritePrivateProfileStringW(section, key, std::to_wstring(value).c_str(), ConfigPath().c_str());
}

void ApplyAutostart(bool enable) {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
                      KEY_QUERY_VALUE | KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        wchar_t path[MAX_PATH * 2];
        DWORD n = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
        std::wstring value = L"\"" + std::wstring(path, n) + L"\"";
        wchar_t current[MAX_PATH * 2 + 4] = {};
        DWORD size = sizeof(current) - sizeof(wchar_t);
        DWORD type = 0;
        bool same = RegQueryValueExW(key, T11_RUN_VALUE, nullptr, &type, reinterpret_cast<BYTE*>(current), &size) ==
                        ERROR_SUCCESS &&
                    type == REG_SZ && value == current;
        if (!same) {
            RegSetValueExW(key, T11_RUN_VALUE, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                           static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
        }
    } else {
        RegDeleteValueW(key, T11_RUN_VALUE);
    }
    RegCloseKey(key);
}
