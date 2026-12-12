// Decides which windows take part in the layout and detects games and full-screen apps.
#include "common.h"

#include <dwmapi.h>
#include <shellapi.h>

#include <unordered_map>
#include <unordered_set>

namespace {

std::unordered_map<HWND, WindowFacts> g_facts;
std::unordered_set<std::wstring> g_knownGames;  // lower-case full paths from the Game Bar database
FILETIME g_gameDbStamp{};                       // last write time of the Game Bar database key
DWORD g_ownIntegrity = 0;

const wchar_t* const kIgnoredClasses[] = {
    L"Shell_TrayWnd",
    L"Shell_SecondaryTrayWnd",
    L"Progman",
    L"WorkerW",
    L"Windows.UI.Core.CoreWindow",
    L"XamlExplorerHostIslandWindow",
    L"MultitaskingViewFrame",
    L"ForegroundStaging",
    L"NotifyIconOverflowWindow",
    L"TopLevelWindowForOverflowXamlIsland",
    L"Windows.Internal.Shell.TabProxyWindow",
    L"Shell_InputSwitchTopLevelWindow",
    L"OperationStatusWindow",
    L"#32770",  // dialog boxes float
    L"Ghost",   // stand-in shown by Windows for a window that stopped responding
};

// Window classes created only by game engines. Generic toolkits such as SDL or GLFW are not listed:
// they are also used by ordinary apps (the Steam client window is an SDL window).
const wchar_t* const kGameClasses[] = {
    L"UnityWndClass", L"UnrealWindow",    L"LaunchUnrealUWindowsClient", L"Valve001",
    L"CryENGINE",     L"RiotWindowClass", L"OgreD3D11Wnd",               L"OgreGLWindow",
};

DWORD IntegrityOf(HANDLE process) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return MAXDWORD;
    DWORD rid = MAXDWORD;
    BYTE buf[128];
    DWORD len = 0;
    if (GetTokenInformation(token, TokenIntegrityLevel, buf, sizeof(buf), &len)) {
        auto* label = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buf);
        PSID sid = label->Label.Sid;
        rid = *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
    }
    CloseHandle(token);
    return rid;
}

bool ClassIn(const wchar_t* cls, const wchar_t* const* list, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (wcscmp(cls, list[i]) == 0) return true;
    }
    return false;
}

// UWP apps are hosted by ApplicationFrameHost.exe; the real process owns the CoreWindow child.
DWORD ResolvePid(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
    if (wcscmp(cls, L"ApplicationFrameWindow") == 0) {
        struct Ctx {
            DWORD host;
            DWORD found;
        } ctx{pid, 0};
        EnumChildWindows(
            hwnd,
            [](HWND child, LPARAM lp) -> BOOL {
                auto* c = reinterpret_cast<Ctx*>(lp);
                wchar_t ccls[64] = {};
                GetClassNameW(child, ccls, ARRAYSIZE(ccls));
                if (wcscmp(ccls, L"Windows.UI.Core.CoreWindow") == 0) {
                    DWORD p = 0;
                    GetWindowThreadProcessId(child, &p);
                    if (p && p != c->host) {
                        c->found = p;
                        return FALSE;
                    }
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&ctx));
        if (ctx.found) pid = ctx.found;
    }
    return pid;
}

// Games are recognised through the Game Bar database (the list Windows itself uses for Game Mode),
// not by install folder: launchers and tools installed next to games (for example Steam tools in
// steamapps\\common) are ordinary windows and must be tiled.
void LoadGameDatabase() {
    HKEY root;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"System\\GameConfigStore\\Children", 0, KEY_READ, &root) != ERROR_SUCCESS) {
        return;
    }
    FILETIME stamp{};
    RegQueryInfoKeyW(root, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                     &stamp);
    if (CompareFileTime(&stamp, &g_gameDbStamp) == 0 && !g_knownGames.empty()) {
        RegCloseKey(root);
        return;
    }
    g_gameDbStamp = stamp;
    g_knownGames.clear();
    wchar_t name[256];
    for (DWORD i = 0;; ++i) {
        DWORD nameLen = ARRAYSIZE(name);
        if (RegEnumKeyExW(root, i, name, &nameLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        wchar_t path[MAX_PATH * 2] = {};
        DWORD size = sizeof(path) - sizeof(wchar_t);
        if (RegGetValueW(root, name, L"MatchedExeFullPath", RRF_RT_REG_SZ, nullptr, path, &size) == ERROR_SUCCESS &&
            path[0]) {
            g_knownGames.insert(ToLower(path));
        }
    }
    RegCloseKey(root);
}

bool IsGameClass(const wchar_t* cls) { return ClassIn(cls, kGameClasses, ARRAYSIZE(kGameClasses)); }

}  // namespace

void InitGameDatabase() {
    LoadGameDatabase();
    g_ownIntegrity = IntegrityOf(GetCurrentProcess());
}

bool IsCloaked(HWND hwnd) {
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0;
}

const WindowFacts& GetFacts(HWND hwnd) {
    auto it = g_facts.find(hwnd);
    if (it != g_facts.end()) return it->second;

    // Anti-cheat friendly: processes are opened only with PROCESS_QUERY_LIMITED_INFORMATION (the
    // right Task Manager uses) to read the executable path, and the handle is closed immediately.
    // The security token of a game is never queried: games are never moved, so there is no need.
    WindowFacts f;
    f.pid = ResolvePid(hwnd);
    wchar_t cls[96] = {};
    GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
    f.game = IsGameClass(cls);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, f.pid);
    if (process) {
        wchar_t path[MAX_PATH * 2];
        DWORD len = ARRAYSIZE(path);
        if (QueryFullProcessImageNameW(process, 0, path, &len)) {
            f.path = ToLower(std::wstring(path, len));
            size_t slash = f.path.find_last_of(L'\\');
            f.exe = slash == std::wstring::npos ? f.path : f.path.substr(slash + 1);
        }
        if (!f.game && !f.path.empty()) {
            LoadGameDatabase();  // cheap when unchanged: compares the key's last write time
            f.game = g_knownGames.count(f.path) != 0;
        }
        if (!f.game) {
            DWORD integrity = IntegrityOf(process);
            // MAXDWORD means the token could not be read: typical of elevated processes.
            f.blocked = integrity == MAXDWORD || (g_ownIntegrity != MAXDWORD && integrity > g_ownIntegrity);
        }
        CloseHandle(process);
    } else {
        f.blocked = true;
    }
    return g_facts.emplace(hwnd, std::move(f)).first->second;
}

void ForgetDeadWindows() {
    for (auto it = g_facts.begin(); it != g_facts.end();) {
        if (!IsWindow(it->first)) {
            it = g_facts.erase(it);
        } else {
            ++it;
        }
    }
}

bool IsFullscreenWindow(HWND hwnd) {
    if (!hwnd || hwnd == GetShellWindow() || hwnd == GetDesktopWindow()) return false;
    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 || wcscmp(cls, L"Shell_TrayWnd") == 0 ||
        wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        return false;
    }
    LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    if ((style & WS_CAPTION) == WS_CAPTION) return false;
    RECT r;
    if (!GetWindowRect(hwnd, &r)) return false;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    return r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right &&
           r.bottom >= mi.rcMonitor.bottom;
}

bool IsGameWindow(HWND hwnd) { return GetFacts(hwnd).game; }

bool ShouldPauseForForeground(const Config& cfg) {
    HWND fg = GetForegroundWindow();
    if (cfg.pauseFullscreen) {
        QUERY_USER_NOTIFICATION_STATE state;
        if (SUCCEEDED(SHQueryUserNotificationState(&state)) &&
            (state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE)) {
            return true;
        }
        if (IsFullscreenWindow(fg)) return true;
    }
    if (cfg.detectGames && fg && IsGameWindow(GetAncestor(fg, GA_ROOT))) return true;
    return false;
}

DWORD CloakReason(HWND hwnd) {
    DWORD cloaked = 0;
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) return 0;
    return cloaked;
}

bool IsTileCandidate(HWND hwnd, const Config& cfg, bool allowAppCloaked) {
    if (!IsWindowVisible(hwnd) || GetAncestor(hwnd, GA_ROOT) != hwnd) return false;
    LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    LONG ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
    if (style & WS_CHILD) return false;
    if (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST)) return false;
    if (!(style & WS_THICKFRAME)) return false;  // fixed-size windows float
    if (!(style & WS_MAXIMIZEBOX) && (style & WS_CAPTION) != WS_CAPTION) return false;
    HWND owner = GetWindow(hwnd, GW_OWNER);
    if (owner && !((ex & WS_EX_APPWINDOW) && (style & WS_MAXIMIZEBOX))) return false;
    if (GetWindowTextLengthW(hwnd) == 0) return false;
    DWORD cloak = CloakReason(hwnd);
    if (cloak && !(allowAppCloaked && cloak == DWM_CLOAKED_APP)) return false;
    // Tiny windows (splash and helper windows) float; minimized windows keep their slot.
    RECT wr;
    if (!IsIconic(hwnd) && (!GetWindowRect(hwnd, &wr) || wr.right - wr.left < 40 || wr.bottom - wr.top < 30)) {
        return false;
    }

    wchar_t cls[96] = {};
    GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
    if (ClassIn(cls, kIgnoredClasses, ARRAYSIZE(kIgnoredClasses))) return false;
    if (IsFullscreenWindow(hwnd)) return false;

    const WindowFacts& f = GetFacts(hwnd);
    if (f.blocked) return false;
    if (f.pid == GetCurrentProcessId()) return false;
    if (f.exe == L"tiling11.settings.exe") return false;
    for (const std::wstring& e : cfg.excluded) {
        if (f.exe == e) return false;
    }
    if (cfg.detectGames && f.game) return false;
    return true;
}
