#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif

#include <windows.h>

#include <string>
#include <vector>

#include "i18n_data.h"
#include "version.h"

// ---------------------------------------------------------------------------
// Shared constants (also used by the settings app and the installer)
// ---------------------------------------------------------------------------
#define T11_ENGINE_CLASS L"Tiling11.EngineWindow"
#define T11_ENGINE_MUTEX L"Local\\Tiling11.Engine"
#define T11_COMMAND_MESSAGE L"Tiling11.Command"
#define T11_SETTINGS_EXE L"Tiling11.Settings.exe"
#define T11_RUN_VALUE L"Tiling11"
#define T11_RELEASES_HOST L"api.github.com"
#define T11_RELEASES_PATH L"/repos/Kennyl4d/Tiling11/releases/latest"

// wParam values of the registered command message.
enum EngineCommand {
    CMD_RELOAD_CONFIG = 1,
    CMD_RETILE = 2,
    CMD_OPEN_SETTINGS = 3,
    CMD_HOTKEYS_SUSPEND = 4,  // the settings app is recording a new shortcut
    CMD_HOTKEYS_RESUME = 5,
};

// Keyboard shortcuts. Stored in [Hotkeys] as (modifiers << 8) | virtual key, 0 = not set;
// modifiers are the RegisterHotKey MOD_* flags. Keep in sync with settings/Hotkeys.cs.
enum HotkeyAction {
    HK_TOGGLE,
    HK_NEXT_LAYOUT,
    HK_PREV_LAYOUT,
    HK_MOVE_PREV,
    HK_MOVE_NEXT,
    HK_SWAP_MAIN,
    HK_GROW_MAIN,
    HK_SHRINK_MAIN,
    HK_FLOAT,
    HK_RETILE,
    HK_SETTINGS,
    HK_COUNT
};
extern const wchar_t* const kHotkeyKeys[HK_COUNT];
extern const UINT kHotkeyDefaults[HK_COUNT];

// ---------------------------------------------------------------------------
// Configuration (settings.ini in %APPDATA%\Tiling11)
// ---------------------------------------------------------------------------
struct Config {
    bool enabled = true;
    int layout = 0;
    int masterRatio = 55;  // percent
    bool newFirst = false;
    bool restoreMaximized = true;
    bool dragSwap = true;
    int maxWindows = 0;  // 0 = unlimited
    bool smartFit = true;  // give windows with a large minimum size a tile (or a layout) they fit in

    int gap = 8;
    int marginTop = 8, marginBottom = 8, marginLeft = 8, marginRight = 8;
    int autoHideReserve = 2;

    bool animate = true;
    int animMs = 250;

    bool pauseFullscreen = true;
    bool detectGames = true;

    std::vector<std::wstring> excluded;  // lower-case executable names

    bool startWithWindows = true;
    bool showTray = true;
    bool checkUpdates = true;
    bool autoInstallUpdates = true;

    bool hotkeys = true;
    UINT hotkey[HK_COUNT] = {};
};

// config.cpp
std::wstring ConfigDir();
std::wstring ConfigPath();
Config LoadConfig();
void WriteConfigBool(const wchar_t* section, const wchar_t* key, bool value);
void WriteConfigInt(const wchar_t* section, const wchar_t* key, int value);
std::wstring HotkeyStatusPath();  // names of shortcuts another app already uses
void ApplyAutostart(bool enable);
std::wstring ExeDir();
std::wstring ToLower(std::wstring s);

// i18n.cpp
void InitLanguage();
const wchar_t* Tr(StringId id);
std::wstring TrFormat(StringId id, const std::wstring& arg0);

// winfilter.cpp
struct WindowFacts {
    DWORD pid = 0;
    std::wstring exe;    // lower-case file name, e.g. "notepad.exe"
    std::wstring path;   // lower-case full path
    bool blocked = false;  // higher integrity level: we are not allowed to move it
    bool game = false;
};
void InitGameDatabase();
bool IsCloaked(HWND hwnd);
DWORD CloakReason(HWND hwnd);  // DWM_CLOAKED_* flags, 0 when visible
// Style, visibility, class and process checks. With allowAppCloaked, a window the app itself still
// keeps cloaked (about to appear) is accepted too, so it can be placed before it is first drawn.
bool IsTileCandidate(HWND hwnd, const Config& cfg, bool allowAppCloaked = false);
const WindowFacts& GetFacts(HWND hwnd);
void ForgetDeadWindows();
bool IsFullscreenWindow(HWND hwnd);
bool IsGameWindow(HWND hwnd);
bool ShouldPauseForForeground(const Config& cfg);

// animator.cpp
struct MoveItem {
    HWND hwnd;
    RECT from;  // window rect (GetWindowRect coordinates)
    RECT to;
    bool instant;  // placed at once: windows that are just opening play the system open animation
};
void AnimatorInit();
void AnimatorShutdown();
void AnimatorRun(std::vector<MoveItem> items, int durationMs);
void AnimatorStop(HWND hwnd);  // drops the move in progress of one window
void AnimatorCancel();
bool AnimatorBusy();

// updater.cpp
void UpdaterStartCheck(HWND notifyWindow, UINT notifyMessage);  // async, posts result
bool IsNewerVersion(const std::wstring& remote, const std::wstring& local);
