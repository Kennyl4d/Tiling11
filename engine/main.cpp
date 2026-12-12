// Tiling11 engine: a hidden, event-driven process that arranges top-level windows.
// It reacts only to WinEvents and shell broadcasts (no polling), so it uses no CPU while idle.
#include "common.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

#include "layout.h"
#include "resource.h"

namespace {

const UINT WM_APP_TRAY = WM_APP + 1;
const UINT WM_APP_UPDATE = WM_APP + 2;

const UINT_PTR TIMER_RETILE = 1;
const UINT_PTR TIMER_RETILE_LATE = 2;
const UINT_PTR TIMER_UPDATE_FIRST = 3;
const UINT_PTR TIMER_UPDATE_DAILY = 4;

const UINT kDebounceMs = 50;
const UINT kLateMs = 450;  // second pass for apps that restore their own position after showing

struct TileInfo {
    HWND hwnd;
    RECT tile;  // visual rect (without invisible resize borders)
    RECT area;  // monitor area used for the layout
    HMONITOR monitor;
    int index;  // position on its monitor
};

struct PlacementState {
    RECT target{};    // window rect we asked for last time
    RECT observed{};  // window rect seen after that request settled
    bool pending = false;
};

HINSTANCE g_inst = nullptr;
HWND g_hwnd = nullptr;
UINT g_cmdMessage = 0;
UINT g_taskbarCreated = 0;
Config g_cfg;
double g_ratio = 0.55;
std::vector<HWND> g_order;
std::unordered_set<HWND> g_seen;
std::unordered_map<HWND, PlacementState> g_state;
std::vector<TileInfo> g_tiles;
HWND g_dragging = nullptr;
RECT g_dragStart{};
bool g_paused = false;
bool g_forcePending = false;
bool g_trayVisible = false;
bool g_firstPass = true;  // windows already open when Tiling11 starts keep their maximized state
std::wstring g_pendingUpdate;
std::vector<HWINEVENTHOOK> g_hooks;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
bool InOrder(HWND h) { return std::find(g_order.begin(), g_order.end(), h) != g_order.end(); }

double MonitorScale(HMONITOR mon) {
    UINT dx = 96, dy = 96;
    if (FAILED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy))) dx = 96;
    return dx / 96.0;
}

int Scaled(int value, double scale) { return static_cast<int>(std::lround(value * scale)); }

bool Near(const RECT& a, const RECT& b, int tol = 1) {
    return std::abs(a.left - b.left) <= tol && std::abs(a.top - b.top) <= tol && std::abs(a.right - b.right) <= tol &&
           std::abs(a.bottom - b.bottom) <= tol;
}

// Invisible resize borders: window rect minus the visible DWM frame.
RECT FrameInsets(HWND hwnd, const RECT& wr) {
    RECT fr;
    RECT insets{0, 0, 0, 0};
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &fr, sizeof(fr)))) {
        insets.left = fr.left - wr.left;
        insets.top = fr.top - wr.top;
        insets.right = wr.right - fr.right;
        insets.bottom = wr.bottom - fr.bottom;
        // Guard against nonsense values reported while a window is being created.
        if (insets.left < 0 || insets.left > 32 || insets.right < 0 || insets.right > 32 || insets.top < 0 ||
            insets.top > 32 || insets.bottom < 0 || insets.bottom > 32) {
            insets = RECT{0, 0, 0, 0};
        }
    }
    return insets;
}

struct TaskbarSearch {
    HMONITOR monitor;
    RECT monitorRect;
    bool edges[4];  // left, top, right, bottom
};

BOOL CALLBACK FindTaskbars(HWND hwnd, LPARAM lp) {
    auto* s = reinterpret_cast<TaskbarSearch*>(lp);
    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
    if (wcscmp(cls, L"Shell_TrayWnd") != 0 && wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0) return TRUE;
    if (MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) != s->monitor) return TRUE;
    RECT r;
    if (!GetWindowRect(hwnd, &r)) return TRUE;
    const RECT& m = s->monitorRect;
    int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    if (r.right - r.left >= r.bottom - r.top) {
        s->edges[cy < (m.top + m.bottom) / 2 ? 1 : 3] = true;
    } else {
        s->edges[cx < (m.left + m.right) / 2 ? 0 : 2] = true;
    }
    return TRUE;
}

// Area available for tiles on a monitor. The work area already excludes a visible taskbar of any
// size (default or small). With an auto-hidden taskbar the work area is the whole monitor, so a thin
// strip is left free on the taskbar edge: the taskbar can still be revealed with the pointer and no
// tiled window ever looks like a full-screen app to the shell.
RECT TileArea(HMONITOR mon, double scale) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    RECT rc = mi.rcWork;

    APPBARDATA abd{sizeof(abd)};
    UINT state = static_cast<UINT>(SHAppBarMessage(ABM_GETSTATE, &abd));
    if (state & ABS_AUTOHIDE) {
        TaskbarSearch s{mon, mi.rcMonitor, {false, false, false, false}};
        EnumWindows(FindTaskbars, reinterpret_cast<LPARAM>(&s));
        int reserve = std::max(1, Scaled(g_cfg.autoHideReserve, scale));
        if (s.edges[0]) rc.left = std::max(rc.left, mi.rcMonitor.left + reserve);
        if (s.edges[1]) rc.top = std::max(rc.top, mi.rcMonitor.top + reserve);
        if (s.edges[2]) rc.right = std::min(rc.right, mi.rcMonitor.right - reserve);
        if (s.edges[3]) rc.bottom = std::min(rc.bottom, mi.rcMonitor.bottom - reserve);
    }

    rc.left += Scaled(g_cfg.marginLeft, scale);
    rc.top += Scaled(g_cfg.marginTop, scale);
    rc.right -= Scaled(g_cfg.marginRight, scale);
    rc.bottom -= Scaled(g_cfg.marginBottom, scale);
    return rc;
}

void ScheduleRetile(UINT ms, bool force) {
    if (force) g_forcePending = true;
    SetTimer(g_hwnd, TIMER_RETILE, ms, nullptr);
}

void LaunchSettings(const wchar_t* args) {
    std::wstring dir = ExeDir() + L"\\settings";
    std::wstring exe = dir + L"\\" T11_SETTINGS_EXE;
    ShellExecuteW(nullptr, L"open", exe.c_str(), args, dir.c_str(), SW_SHOWNORMAL);
}

// ---------------------------------------------------------------------------
// Tray icon
// ---------------------------------------------------------------------------
void FillTrayData(NOTIFYICONDATAW& nid) {
    nid = NOTIFYICONDATAW{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = 1;
}

void UpdateTrayTip() {
    if (!g_trayVisible) return;
    NOTIFYICONDATAW nid;
    FillTrayData(nid);
    nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    bool paused = !g_cfg.enabled || g_paused;
    wcsncpy_s(nid.szTip, paused ? Tr(S_TRAY_PAUSED_TOOLTIP) : L"Tiling11", _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayAdd() {
    if (g_trayVisible || !g_cfg.showTray) return;
    NOTIFYICONDATAW nid;
    FillTrayData(nid);
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    if (FAILED(LoadIconMetric(g_inst, MAKEINTRESOURCEW(IDI_APP), LIM_SMALL, &nid.hIcon))) {
        nid.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(IDI_APP));
    }
    wcsncpy_s(nid.szTip, L"Tiling11", _TRUNCATE);
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid);
        g_trayVisible = true;
        UpdateTrayTip();
    }
    if (nid.hIcon) DestroyIcon(nid.hIcon);
}

void TrayRemove() {
    if (!g_trayVisible) return;
    NOTIFYICONDATAW nid;
    FillTrayData(nid);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_trayVisible = false;
}

void TrayBalloon(const std::wstring& title, const std::wstring& text) {
    if (!g_trayVisible) return;
    NOTIFYICONDATAW nid;
    FillTrayData(nid);
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

enum MenuId { MENU_SETTINGS = 100, MENU_RETILE, MENU_PAUSE, MENU_EXIT };

void ShowTrayMenu(int x, int y) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, MENU_SETTINGS, Tr(S_TRAY_SETTINGS));
    AppendMenuW(menu, MF_STRING | (g_cfg.enabled ? 0 : MF_GRAYED), MENU_RETILE, Tr(S_TRAY_RETILE));
    AppendMenuW(menu, MF_STRING | (g_cfg.enabled ? 0 : MF_CHECKED), MENU_PAUSE, Tr(S_TRAY_PAUSE));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, MENU_EXIT, Tr(S_TRAY_EXIT));
    SetMenuDefaultItem(menu, MENU_SETTINGS, FALSE);
    SetForegroundWindow(g_hwnd);
    UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    TrackPopupMenuEx(menu, align | TPM_BOTTOMALIGN | TPM_RIGHTBUTTON, x, y, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

// ---------------------------------------------------------------------------
// Tiling
// ---------------------------------------------------------------------------
struct EnumCtx {
    std::vector<HWND> windows;
};

BOOL CALLBACK CollectCandidates(HWND hwnd, LPARAM lp) {
    if (IsTileCandidate(hwnd, g_cfg)) reinterpret_cast<EnumCtx*>(lp)->windows.push_back(hwnd);
    return TRUE;
}

// Maximized windows keep their slot: only their restore rectangle is updated, so that
// un-maximizing puts them straight back into the layout.
void UpdateRestoreRect(HWND hwnd, const RECT& windowRect) {
    if (IsHungAppWindow(hwnd)) return;
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(hwnd, &wp)) return;
    // rcNormalPosition uses workspace coordinates, relative to the primary monitor's work area.
    MONITORINFO pmi{sizeof(pmi)};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &pmi);
    int dx = pmi.rcWork.left - pmi.rcMonitor.left, dy = pmi.rcWork.top - pmi.rcMonitor.top;
    RECT normal{windowRect.left - dx, windowRect.top - dy, windowRect.right - dx, windowRect.bottom - dy};
    if (EqualRect(&normal, &wp.rcNormalPosition)) return;
    wp.rcNormalPosition = normal;
    wp.flags = 0;
    wp.showCmd = SW_SHOWMAXIMIZED;
    SetWindowPlacement(hwnd, &wp);
}

void Retile(bool force) {
    if (g_dragging) {
        // Safety net in case the end of a drag was never reported.
        bool mouseDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000);
        if (IsWindow(g_dragging) && mouseDown) return;
        g_dragging = nullptr;
    }
    if (!g_cfg.enabled) return;

    bool wasPaused = g_paused;
    g_paused = ShouldPauseForForeground(g_cfg);
    if (wasPaused != g_paused) UpdateTrayTip();
    if (g_paused) return;  // a game or a full-screen app is in front: touch nothing

    if (!g_pendingUpdate.empty()) {
        std::wstring version = g_pendingUpdate;
        g_pendingUpdate.clear();
        TrayBalloon(Tr(S_NOTIFY_UPDATE_TITLE), TrFormat(S_NOTIFY_UPDATING, version));
        LaunchSettings(L"--install-update");
    }

    ForgetDeadWindows();
    EnumCtx ctx;
    EnumWindows(CollectCandidates, reinterpret_cast<LPARAM>(&ctx));
    std::unordered_set<HWND> present(ctx.windows.begin(), ctx.windows.end());

    // Drop windows that disappeared, keep the order of the others. Windows cloaked because they are
    // on another virtual desktop keep their place, so switching desktops does not reshuffle them.
    auto keep = [&](HWND h) { return present.count(h) || (IsWindow(h) && IsWindowVisible(h) && IsCloaked(h)); };
    g_order.erase(std::remove_if(g_order.begin(), g_order.end(), [&](HWND h) { return !keep(h); }), g_order.end());
    for (auto it = g_state.begin(); it != g_state.end();) {
        it = keep(it->first) ? std::next(it) : g_state.erase(it);
    }
    for (auto it = g_seen.begin(); it != g_seen.end();) {
        it = IsWindow(*it) ? std::next(it) : g_seen.erase(it);
    }

    // New windows, newest last (EnumWindows lists the topmost, i.e. most recent, first).
    bool restoredSomething = false;
    std::vector<HWND> fresh;
    for (auto it = ctx.windows.rbegin(); it != ctx.windows.rend(); ++it) {
        if (InOrder(*it)) continue;
        bool firstSight = g_seen.insert(*it).second;
        if (firstSight && !g_firstPass && g_cfg.restoreMaximized && IsZoomed(*it)) {
            ShowWindowAsync(*it, SW_RESTORE);
            restoredSomething = true;
        }
        fresh.push_back(*it);
    }
    g_firstPass = false;
    if (g_cfg.newFirst) {
        g_order.insert(g_order.begin(), fresh.rbegin(), fresh.rend());
    } else {
        g_order.insert(g_order.end(), fresh.begin(), fresh.end());
    }

    // Group visible (non-minimized) windows by monitor, preserving order.
    std::vector<std::pair<HMONITOR, std::vector<HWND>>> groups;
    for (HWND h : g_order) {
        if (!present.count(h) || IsIconic(h)) continue;
        HMONITOR mon = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
        auto g = std::find_if(groups.begin(), groups.end(), [&](const auto& p) { return p.first == mon; });
        if (g == groups.end()) {
            groups.push_back({mon, {}});
            g = groups.end() - 1;
        }
        g->second.push_back(h);
    }

    std::vector<MoveItem> moves;
    std::vector<TileInfo> tiles;
    bool busy = AnimatorBusy();
    for (auto& group : groups) {
        std::vector<HWND>& wins = group.second;
        if (g_cfg.maxWindows > 0 && static_cast<int>(wins.size()) > g_cfg.maxWindows) wins.resize(g_cfg.maxWindows);
        double scale = MonitorScale(group.first);
        RECT area = TileArea(group.first, scale);
        layout::Rect la{area.left, area.top, area.right, area.bottom};
        std::vector<layout::Rect> rects =
            layout::Compute(g_cfg.layout, la, static_cast<int>(wins.size()), g_ratio, Scaled(g_cfg.gap, scale));
        for (size_t i = 0; i < rects.size(); ++i) {
            HWND h = wins[i];
            RECT tile{rects[i].left, rects[i].top, rects[i].right, rects[i].bottom};
            tiles.push_back(TileInfo{h, tile, area, group.first, static_cast<int>(i)});

            RECT wr;
            if (!GetWindowRect(h, &wr)) continue;
            RECT in = FrameInsets(h, wr);
            RECT desired{tile.left - in.left, tile.top - in.top, tile.right + in.right, tile.bottom + in.bottom};

            if (IsZoomed(h)) {
                UpdateRestoreRect(h, desired);
                continue;
            }
            PlacementState& st = g_state[h];
            if (Near(wr, desired)) {
                st = PlacementState{desired, wr, false};
                continue;
            }
            if (!force && EqualRect(&st.target, &desired)) {
                if (st.pending) {
                    if (busy) continue;  // still animating towards the target
                    st.pending = false;
                    st.observed = wr;  // settled where the app allowed (e.g. minimum size)
                    continue;
                }
                if (EqualRect(&st.observed, &wr)) continue;  // unchanged since it settled
            }
            st.target = desired;
            st.pending = true;
            if (IsHungAppWindow(h)) continue;
            moves.push_back(MoveItem{h, wr, desired});
        }
    }
    g_tiles = std::move(tiles);
    AnimatorRun(std::move(moves), g_cfg.animate ? g_cfg.animMs : 0);
    if (restoredSomething) ScheduleRetile(150, true);
}

void OnDragEnd(HWND hwnd) {
    RECT now;
    if (!GetWindowRect(hwnd, &now)) return;
    int dw = (now.right - now.left) - (g_dragStart.right - g_dragStart.left);
    int dh = (now.bottom - now.top) - (g_dragStart.bottom - g_dragStart.top);
    bool resized = std::abs(dw) > 2 || std::abs(dh) > 2;

    auto self = std::find_if(g_tiles.begin(), g_tiles.end(), [&](const TileInfo& t) { return t.hwnd == hwnd; });
    if (!resized && g_cfg.dragSwap) {
        POINT pt;
        GetCursorPos(&pt);
        for (const TileInfo& t : g_tiles) {
            if (t.hwnd != hwnd && PtInRect(&t.tile, pt)) {
                auto a = std::find(g_order.begin(), g_order.end(), hwnd);
                auto b = std::find(g_order.begin(), g_order.end(), t.hwnd);
                if (a != g_order.end() && b != g_order.end()) std::iter_swap(a, b);
                break;
            }
        }
    } else if (resized && self != g_tiles.end() &&
               (g_cfg.layout == layout::Master || (g_cfg.layout == layout::Spiral && self->index == 0))) {
        // Resizing the main window (or a stack window in Master) changes the main area size.
        RECT vis = now;
        RECT in = FrameInsets(hwnd, now);
        vis.left += in.left;
        vis.top += in.top;
        vis.right -= in.right;
        vis.bottom -= in.bottom;
        const RECT& a = self->area;
        int halfGap = Scaled(g_cfg.gap, MonitorScale(self->monitor)) / 2;
        bool landscape = (a.right - a.left) >= (a.bottom - a.top);
        double ratio = g_ratio;
        if (landscape) {
            double w = std::max<LONG>(1, a.right - a.left);
            ratio = self->index == 0 ? (vis.right + halfGap - a.left) / w : (vis.left - halfGap - a.left) / w;
        } else {
            double h = std::max<LONG>(1, a.bottom - a.top);
            ratio = self->index == 0 ? (vis.bottom + halfGap - a.top) / h : (vis.top - halfGap - a.top) / h;
        }
        g_ratio = std::max(0.2, std::min(0.8, ratio));
    }
    ScheduleRetile(10, true);
}

void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD) {
    if (!hwnd || idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
    switch (event) {
        case EVENT_SYSTEM_MOVESIZESTART:
            if (InOrder(hwnd)) {
                AnimatorCancel();
                KillTimer(g_hwnd, TIMER_RETILE);
                g_dragging = hwnd;
                GetWindowRect(hwnd, &g_dragStart);
            }
            break;
        case EVENT_SYSTEM_MOVESIZEEND:
            if (hwnd == g_dragging) {
                g_dragging = nullptr;
                OnDragEnd(hwnd);
            }
            break;
        case EVENT_SYSTEM_FOREGROUND:
            ScheduleRetile(kDebounceMs, false);
            break;
        case EVENT_OBJECT_DESTROY:
        case EVENT_OBJECT_HIDE:
        case EVENT_OBJECT_CLOAKED:
        case EVENT_SYSTEM_MINIMIZESTART:
            if (InOrder(hwnd)) ScheduleRetile(kDebounceMs, true);
            break;
        case EVENT_OBJECT_SHOW:
        case EVENT_OBJECT_UNCLOAKED:
        case EVENT_SYSTEM_MINIMIZEEND: {
            if (GetAncestor(hwnd, GA_ROOT) != hwnd) break;
            LONG style = GetWindowLongW(hwnd, GWL_STYLE);
            LONG ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
            if (!(style & WS_THICKFRAME) || (ex & WS_EX_TOOLWINDOW)) break;  // menus, tooltips, popups
            ScheduleRetile(kDebounceMs, true);
            SetTimer(g_hwnd, TIMER_RETILE_LATE, kLateMs, nullptr);
            break;
        }
    }
}

void InstallHooks() {
    const DWORD ranges[][2] = {
        {EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
        {EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND},
        {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND},
        {EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE},
        {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED},
    };
    for (const auto& r : ranges) {
        HWINEVENTHOOK h = SetWinEventHook(r[0], r[1], nullptr, WinEventProc, 0, 0,
                                          WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (h) g_hooks.push_back(h);
    }
}

void RemoveHooks() {
    for (HWINEVENTHOOK h : g_hooks) UnhookWinEvent(h);
    g_hooks.clear();
}

void ApplyConfig(const Config& next, bool initial) {
    bool layoutChanged = initial || next.layout != g_cfg.layout || next.masterRatio != g_cfg.masterRatio;
    g_cfg = next;
    if (layoutChanged) g_ratio = g_cfg.masterRatio / 100.0;
    ApplyAutostart(g_cfg.startWithWindows);
    if (g_cfg.showTray) {
        TrayAdd();
    } else {
        TrayRemove();
    }
    UpdateTrayTip();
    if (!g_cfg.enabled) AnimatorCancel();
    KillTimer(g_hwnd, TIMER_UPDATE_FIRST);
    KillTimer(g_hwnd, TIMER_UPDATE_DAILY);
    if (g_cfg.checkUpdates) {
        SetTimer(g_hwnd, TIMER_UPDATE_FIRST, initial ? 60 * 1000 : 5 * 60 * 1000, nullptr);
        SetTimer(g_hwnd, TIMER_UPDATE_DAILY, 24 * 60 * 60 * 1000, nullptr);
    }
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_cmdMessage && g_cmdMessage) {
        switch (wp) {
            case CMD_RELOAD_CONFIG:
                ApplyConfig(LoadConfig(), false);
                ScheduleRetile(kDebounceMs, true);
                break;
            case CMD_RETILE:
                ScheduleRetile(0, true);
                break;
            case CMD_OPEN_SETTINGS:
                LaunchSettings(nullptr);
                break;
        }
        return 0;
    }
    if (msg == g_taskbarCreated && g_taskbarCreated) {  // Explorer restarted
        g_trayVisible = false;
        TrayAdd();
        ScheduleRetile(500, true);
        return 0;
    }
    switch (msg) {
        case WM_TIMER:
            switch (wp) {
                case TIMER_RETILE: {
                    KillTimer(hwnd, TIMER_RETILE);
                    bool force = g_forcePending;
                    g_forcePending = false;
                    Retile(force);
                    break;
                }
                case TIMER_RETILE_LATE:
                    KillTimer(hwnd, TIMER_RETILE_LATE);
                    ScheduleRetile(0, true);
                    break;
                case TIMER_UPDATE_FIRST:
                    KillTimer(hwnd, TIMER_UPDATE_FIRST);
                    [[fallthrough]];
                case TIMER_UPDATE_DAILY:
                    if (g_cfg.checkUpdates) UpdaterStartCheck(hwnd, WM_APP_UPDATE);
                    break;
            }
            return 0;
        case WM_APP_UPDATE: {
            std::wstring* version = reinterpret_cast<std::wstring*>(lp);
            if (version) {
                if (g_cfg.autoInstallUpdates) {
                    g_pendingUpdate = *version;  // installed at the next tiling pass outside games
                    ScheduleRetile(kDebounceMs, false);
                } else {
                    TrayBalloon(Tr(S_NOTIFY_UPDATE_TITLE), TrFormat(S_NOTIFY_UPDATE_BODY, *version));
                }
                delete version;
            }
            return 0;
        }
        case WM_APP_TRAY:
            switch (LOWORD(lp)) {
                case NIN_SELECT:
                case NIN_KEYSELECT:
                    LaunchSettings(nullptr);
                    break;
                case NIN_BALLOONUSERCLICK:
                    LaunchSettings(L"--page about");
                    break;
                case WM_CONTEXTMENU:
                    ShowTrayMenu(static_cast<short>(LOWORD(wp)), static_cast<short>(HIWORD(wp)));
                    break;
            }
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case MENU_SETTINGS:
                    LaunchSettings(nullptr);
                    break;
                case MENU_RETILE:
                    ScheduleRetile(0, true);
                    break;
                case MENU_PAUSE:
                    g_cfg.enabled = !g_cfg.enabled;
                    WriteConfigBool(L"Tiling", L"Enabled", g_cfg.enabled);
                    UpdateTrayTip();
                    if (g_cfg.enabled) {
                        ScheduleRetile(0, true);
                    } else {
                        AnimatorCancel();
                    }
                    break;
                case MENU_EXIT:
                    DestroyWindow(hwnd);
                    break;
            }
            return 0;
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:  // includes SPI_SETWORKAREA: taskbar auto-hide or size changed
        case WM_DPICHANGED:
            ScheduleRetile(300, true);
            return 0;
        case WM_POWERBROADCAST:
            if (wp == PBT_APMRESUMEAUTOMATIC) ScheduleRetile(1500, true);
            return TRUE;
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_ENDSESSION:
            if (wp) DestroyWindow(hwnd);
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            RemoveHooks();
            AnimatorShutdown();
            TrayRemove();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    g_inst = inst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    g_cmdMessage = RegisterWindowMessageW(T11_COMMAND_MESSAGE);

    HANDLE mutex = CreateMutexW(nullptr, TRUE, T11_ENGINE_MUTEX);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // Already running: starting Tiling11 again opens its settings.
        HWND other = FindWindowW(T11_ENGINE_CLASS, nullptr);
        if (other) PostMessageW(other, g_cmdMessage, CMD_OPEN_SETTINGS, 0);
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    InitLanguage();
    InitGameDatabase();
    AnimatorInit();

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    wc.lpszClassName = T11_ENGINE_CLASS;
    RegisterClassExW(&wc);
    // A hidden top-level window (not message-only) so that shell broadcasts such as
    // WM_SETTINGCHANGE and TaskbarCreated are received.
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, T11_ENGINE_CLASS, L"Tiling11", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                             inst, nullptr);
    if (!g_hwnd) return 1;
    ChangeWindowMessageFilterEx(g_hwnd, g_cmdMessage, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(g_hwnd, g_taskbarCreated, MSGFLT_ALLOW, nullptr);

    bool firstRun = GetFileAttributesW(ConfigPath().c_str()) == INVALID_FILE_ATTRIBUTES;
    ApplyConfig(LoadConfig(), true);
    if (firstRun) {
        WriteConfigBool(L"General", L"StartWithWindows", g_cfg.startWithWindows);
        LaunchSettings(nullptr);
    }
    InstallHooks();
    ScheduleRetile(0, true);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (mutex) CloseHandle(mutex);
    return 0;
}
