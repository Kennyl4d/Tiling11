// Tiling11 engine: a hidden, event-driven process that arranges top-level windows.
// It reacts only to WinEvents and shell broadcasts (no polling), so it uses no CPU while idle.
#include "common.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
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
const UINT_PTR TIMER_UPDATE_INSTALL = 5;
const UINT_PTR TIMER_RETILE_LATER = 6;
const UINT_PTR TIMER_DRAG = 7;
const UINT_PTR TIMER_HOTKEYS_RESUME = 8;
const UINT_PTR TIMER_SETTLE = 9;

const UINT kDebounceMs = 50;
const UINT kShowDebounceMs = 15;  // new windows are placed as early as possible
const UINT kLateMs = 450;         // second pass for apps that restore their own position after showing
const UINT kLaterMs = 1500;       // third pass for apps that set their title or style late
const UINT kDragStepMs = 8;       // live preview while dragging (coalesced, at most one step per timer)
const UINT kHeldMs = 40;           // retry while the user is still dragging a window
const UINT kSettleMs = 120;       // when moved windows are checked for a size they refused
const DWORD kMinSizeTtlMs = 10000;  // how long a minimum size reported by a window is trusted
const DWORD kPrePlaceMs = 1000;   // how long a window that is still hidden by its app may keep a slot

// Windows on one monitor and the layout computed for them.
struct Group {
    HMONITOR monitor = nullptr;
    RECT area{};  // tile area (work area minus margins)
    std::vector<HWND> order;  // windows in the order the user gave them
    std::vector<HWND> wins;   // window in each tile: differs from `order` when some need a larger tile
    int kind = 0;             // layout in use: differs from the chosen one when windows do not fit in it
    layout::Result res;
};

// Smallest size (whole window rect) a window accepts.
struct MinSize {
    SIZE reported{};  // answer to WM_GETMINMAXINFO
    SIZE learned{};   // size kept by the window when it was asked for a smaller one
    DWORD askedAt = 0;
    bool asked = false;
    UINT dpi = 0;
    int refusals = 0;
};

struct PlacementState {
    RECT target{};    // window rect we asked for last time
    RECT observed{};  // window rect seen after that request settled
    bool pending = false;
    int skips = 0;  // live drag steps skipped while the window was still applying the previous one
};

struct DragState {
    enum Mode { Unknown, Moving, Resizing };
    HWND hwnd = nullptr;
    Mode mode = Unknown;
    RECT startVisible{};       // visible frame at the start of the drag
    std::vector<Group> start;  // layout at the start of the drag
    int group = -1, index = -1;
    HWINEVENTHOOK hook = nullptr;
    HWND previewTarget = nullptr;
    int edgeSplit[4] = {-2, -2, -2, -2};  // split moved by each edge (left, top, right, bottom); -2 = not resolved
    bool timer = false;
};

enum HookMode { HOOKS_NONE, HOOKS_MINIMAL, HOOKS_FULL };

using OverrideKey = std::tuple<uintptr_t, int, int>;  // monitor, window count, layout

HINSTANCE g_inst = nullptr;
HWND g_hwnd = nullptr;
UINT g_cmdMessage = 0;
UINT g_taskbarCreated = 0;
Config g_cfg;
std::vector<HWND> g_order;
std::unordered_set<HWND> g_seen;
std::unordered_map<HWND, PlacementState> g_state;
std::vector<Group> g_groups;                         // last applied layout
std::map<OverrideKey, layout::Ratios> g_overrides;  // split sizes changed by dragging window edges
std::unordered_map<HWND, HMONITOR> g_monitorHint;    // monitor of windows just swapped across monitors
std::unordered_map<HWND, DWORD> g_prePlace;          // windows shown but still cloaked by their app
std::unordered_set<HWND> g_restoreNow;               // new maximized windows to restore into their tile
std::unordered_set<HWND> g_floating;                 // windows taken out of the layout with a shortcut
std::unordered_set<HWND> g_dragBorn;                 // new windows that appeared while being dragged (browser tabs)
std::unordered_map<HWND, MinSize> g_minSize;
bool g_hotkeysSuspended = false;
DragState g_drag;
bool g_paused = false;
bool g_forcePending = false;
bool g_trayVisible = false;
bool g_firstPass = true;  // windows already open when Tiling11 starts keep their maximized state
std::wstring g_pendingUpdate;
std::vector<HWINEVENTHOOK> g_hooks;
HookMode g_hookMode = HOOKS_NONE;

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
    if (!g_floating.count(hwnd) && IsTileCandidate(hwnd, g_cfg)) reinterpret_cast<EnumCtx*>(lp)->windows.push_back(hwnd);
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

RECT VisibleRect(HWND hwnd, const RECT& wr) {
    RECT in = FrameInsets(hwnd, wr);
    return RECT{wr.left + in.left, wr.top + in.top, wr.right - in.right, wr.bottom - in.bottom};
}

OverrideKey KeyOf(const Group& g) {
    return OverrideKey{reinterpret_cast<uintptr_t>(g.monitor), static_cast<int>(g.wins.size()), g.kind};
}

const layout::Ratios* FindOverrides(const OverrideKey& key) {
    auto it = g_overrides.find(key);
    return it == g_overrides.end() ? nullptr : &it->second;
}

layout::Rect ToLayout(const RECT& r) { return layout::Rect{r.left, r.top, r.right, r.bottom}; }

layout::Result ComputeGroup(const Group& g) {
    return layout::Compute(g.kind, ToLayout(g.area), static_cast<int>(g.wins.size()), g_cfg.masterRatio / 100.0,
                           Scaled(g_cfg.gap, MonitorScale(g.monitor)), FindOverrides(KeyOf(g)));
}

// Asks a window for its minimum size. The answer is cached; a busy window is asked again later.
void AskMinSize(HWND hwnd) {
    MinSize& m = g_minSize[hwnd];
    DWORD now = GetTickCount();
    UINT dpi = GetDpiForWindow(hwnd);
    if (dpi != m.dpi) {
        m = MinSize{};
        m.dpi = dpi;
    }
    if (m.asked && now - m.askedAt < kMinSizeTtlMs) return;
    if (IsHungAppWindow(hwnd)) return;
    MINMAXINFO info{};
    info.ptMaxSize = POINT{GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    info.ptMaxTrackSize = POINT{GetSystemMetrics(SM_CXMAXTRACK), GetSystemMetrics(SM_CYMAXTRACK)};
    info.ptMinTrackSize = POINT{GetSystemMetrics(SM_CXMINTRACK), GetSystemMetrics(SM_CYMINTRACK)};
    DWORD_PTR result = 0;
    if (!SendMessageTimeoutW(hwnd, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&info), SMTO_ABORTIFHUNG | SMTO_BLOCK,
                             40, &result)) {
        return;
    }
    m.asked = true;
    m.askedAt = now;
    auto sane = [](LONG v) { return v > 0 && v < 16000 ? v : 0; };
    m.reported = SIZE{sane(info.ptMinTrackSize.x), sane(info.ptMinTrackSize.y)};
}

// Minimum visible size (without the invisible borders), as the layout needs it.
layout::Size MinVisible(HWND hwnd) {
    auto it = g_minSize.find(hwnd);
    if (!g_cfg.smartFit || it == g_minSize.end()) return layout::Size{};
    const MinSize& m = it->second;
    RECT wr, in{};
    if (!IsZoomed(hwnd) && !IsIconic(hwnd) && GetWindowRect(hwnd, &wr)) in = FrameInsets(hwnd, wr);
    int w = std::max(m.reported.cx, m.learned.cx), h = std::max(m.reported.cy, m.learned.cy);
    return layout::Size{std::max(0, w - static_cast<int>(in.left + in.right)),
                        std::max(0, h - static_cast<int>(in.top + in.bottom))};
}

// Chooses the tile of every window (and, when needed, another layout) so that each one is
// completely visible. `order` itself is left alone: windows go back once there is room.
void FitGroup(Group& g, int kind) {
    g.kind = kind;
    g.wins = g.order;
    if (!g_cfg.smartFit || g.order.empty()) return;
    std::vector<layout::Size> mins;
    for (HWND h : g.order) mins.push_back(MinVisible(h));
    layout::Fit fit = layout::FitWindows(
        kind, ToLayout(g.area), mins, g_cfg.masterRatio / 100.0, Scaled(g_cfg.gap, MonitorScale(g.monitor)),
        [&](int k) {
            return FindOverrides(OverrideKey{reinterpret_cast<uintptr_t>(g.monitor), static_cast<int>(g.order.size()), k});
        });
    g.kind = fit.kind;
    for (size_t i = 0; i < g.order.size(); ++i) g.wins[fit.slot[i]] = g.order[i];
}

// Makes the arrangement on screen the preferred one, before the user changes it by hand.
void AdoptArrangement(const Group& g) {
    size_t next = 0;
    std::unordered_set<HWND> members(g.wins.begin(), g.wins.end());
    std::vector<HWND> alive;
    for (HWND h : g.wins) {
        if (InOrder(h)) alive.push_back(h);
    }
    for (HWND& h : g_order) {
        if (members.count(h) && next < alive.size()) h = alive[next++];
    }
}

struct ArrangeOptions {
    bool force = false;
    bool keepTiles = false;  // every window stays in the tile it has (edges are being dragged)
    bool live = false;     // live drag step: windows move at once and slow windows are not flooded
    HWND skip = nullptr;   // window being dragged by the user: never moved
    const std::unordered_set<HWND>* instant = nullptr;  // windows placed without animation
    int animMs = 0;
};

// Computes the layout of every group and moves the windows that are not in their tile.
// Returns true when a live step had to leave a slow window behind (call again later).
bool Arrange(std::vector<Group>& groups, const ArrangeOptions& o) {
    std::vector<MoveItem> moves;
    bool busy = AnimatorBusy();
    bool behind = false;
    for (Group& g : groups) {
        if (!o.keepTiles) FitGroup(g, g_cfg.layout);
        g.res = ComputeGroup(g);
        for (size_t i = 0; i < g.res.tiles.size() && i < g.wins.size(); ++i) {
            HWND h = g.wins[i];
            if (h == o.skip) continue;
            layout::Rect t = g.res.tiles[i];
            if (g_cfg.smartFit && !o.live) {
                // No tile is large enough: overlap a neighbour rather than leave the screen.
                layout::Size min = MinVisible(h);
                if (min.w > t.Width() && min.w <= g.area.right - g.area.left) {
                    t.left = std::min<int>(t.left, g.area.right - min.w);
                    t.right = t.left + min.w;
                }
                if (min.h > t.Height() && min.h <= g.area.bottom - g.area.top) {
                    t.top = std::min<int>(t.top, g.area.bottom - min.h);
                    t.bottom = t.top + min.h;
                }
            }
            RECT wr;
            if (!GetWindowRect(h, &wr)) continue;
            RECT in = FrameInsets(h, wr);
            RECT desired{t.left - in.left, t.top - in.top, t.right + in.right, t.bottom + in.bottom};

            if (IsZoomed(h)) {
                UpdateRestoreRect(h, desired);
                // A window that opened maximized is restored straight into its tile, so the
                // system restore animation ends exactly where the window belongs.
                if (g_restoreNow.erase(h)) ShowWindowAsync(h, SW_RESTORE);
                continue;
            }
            PlacementState& st = g_state[h];
            if (EqualRect(&wr, &desired)) {
                st = PlacementState{desired, wr, false, 0};
                continue;
            }
            if (!o.force && EqualRect(&st.target, &desired)) {
                if (st.pending) {
                    if (busy) continue;  // still animating towards the target
                    st.pending = false;
                    st.observed = wr;  // settled where the app allowed (e.g. minimum size)
                    continue;
                }
                if (EqualRect(&st.observed, &wr)) continue;  // unchanged since it settled
            }
            if (o.live && st.pending && (wr.left != st.target.left || wr.top != st.target.top) && st.skips < 3) {
                ++st.skips;  // still applying the previous step
                behind = true;
                continue;
            }
            st.skips = 0;
            st.target = desired;
            st.pending = true;
            if (IsHungAppWindow(h)) continue;
            bool instant = o.instant && o.instant->count(h);
            moves.push_back(MoveItem{h, wr, desired, instant});
        }
    }
    if (!moves.empty() && !o.live && g_cfg.smartFit) SetTimer(g_hwnd, TIMER_SETTLE, o.animMs + kSettleMs, nullptr);
    AnimatorRun(std::move(moves), o.animMs);
    return behind;
}

// Some apps enforce a minimum size they do not report. Once the windows have come to rest, a window
// found larger than its tile twice in a row has refused the size: remember it and arrange again.
void CheckSettled() {
    KillTimer(g_hwnd, TIMER_SETTLE);
    if (g_drag.hwnd || g_paused || !g_cfg.enabled || !g_cfg.smartFit) return;
    if (AnimatorBusy()) {
        SetTimer(g_hwnd, TIMER_SETTLE, kSettleMs, nullptr);
        return;
    }
    bool again = false, learned = false;
    for (const Group& g : g_groups) {
        // Apps such as terminals round their size to whole characters: that is not a refusal.
        int slack = Scaled(16, MonitorScale(g.monitor));
        for (HWND h : g.wins) {
            auto st = g_state.find(h);
            auto min = g_minSize.find(h);
            RECT wr;
            if (st == g_state.end() || min == g_minSize.end() || IsZoomed(h) || IsIconic(h) || IsHungAppWindow(h) ||
                !GetWindowRect(h, &wr)) {
                continue;
            }
            const RECT& want = st->second.target;
            LONG w = wr.right - wr.left, ht = wr.bottom - wr.top;
            bool wide = w > want.right - want.left + slack, tall = ht > want.bottom - want.top + slack;
            MinSize& m = min->second;
            if (wr.left != want.left || wr.top != want.top || (!wide && !tall)) {
                m.refusals = 0;
                continue;
            }
            if (++m.refusals < 2) {
                again = true;
                continue;
            }
            m.refusals = 0;
            if (wide && w > m.learned.cx) {
                m.learned.cx = w;
                learned = true;
            }
            if (tall && ht > m.learned.cy) {
                m.learned.cy = ht;
                learned = true;
            }
        }
    }
    if (learned) ScheduleRetile(0, true);
    if (again) SetTimer(g_hwnd, TIMER_SETTLE, kSettleMs, nullptr);
}

void SetHookMode(HookMode mode);

bool MouseButtonDown() {
    return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000);
}

void EndDrag() {
    if (g_drag.hook) UnhookWinEvent(g_drag.hook);
    KillTimer(g_hwnd, TIMER_DRAG);
    g_drag = DragState{};
}

void Retile(bool force) {
    if (g_drag.hwnd) {
        // Try again after the drag. This is also the safety net if its end is never reported (a browser
        // tab dropped back into another window destroys the window that was being dragged).
        if (IsWindow(g_drag.hwnd) && MouseButtonDown()) {
            ScheduleRetile(kHeldMs, force);
            return;
        }
        EndDrag();
    }
    if (!g_cfg.enabled) {
        SetHookMode(HOOKS_NONE);
        return;
    }

    bool wasPaused = g_paused;
    g_paused = ShouldPauseForForeground(g_cfg);
    if (wasPaused != g_paused) UpdateTrayTip();
    if (g_paused) {
        // A game or a full-screen app is in front: touch nothing and listen only for the
        // foreground change that ends the pause.
        SetHookMode(HOOKS_MINIMAL);
        return;
    }
    SetHookMode(HOOKS_FULL);
    if (wasPaused) force = true;  // windows may have opened or closed during the pause

    ForgetDeadWindows();
    EnumCtx ctx;
    EnumWindows(CollectCandidates, reinterpret_cast<LPARAM>(&ctx));
    std::unordered_set<HWND> present(ctx.windows.begin(), ctx.windows.end());

    // Windows that are shown but still cloaked by their app (File Explorer, modern apps) get their
    // slot before they are first drawn, so their open animation already plays inside the tile.
    DWORD now = GetTickCount();
    for (auto it = g_prePlace.begin(); it != g_prePlace.end();) {
        HWND h = it->first;
        bool waiting = now - it->second < kPrePlaceMs && IsWindow(h) && CloakReason(h) == DWM_CLOAKED_APP;
        if (!waiting) {
            it = g_prePlace.erase(it);
            continue;
        }
        if (!present.count(h) && IsTileCandidate(h, g_cfg, true)) {
            ctx.windows.insert(ctx.windows.begin(), h);
            present.insert(h);
        }
        ++it;
    }

    // A window born under the pointer with a button held down is a tab being torn off a browser (or
    // terminal, editor...). Leave everything alone until the user drops it: moving it now would fight
    // with the drag. It then glides from where it was dropped to its tile.
    for (auto it = g_dragBorn.begin(); it != g_dragBorn.end();) {
        it = IsWindow(*it) ? std::next(it) : g_dragBorn.erase(it);
    }
    if (!g_firstPass && MouseButtonDown()) {
        bool held = false;
        for (HWND h : ctx.windows) {
            if (InOrder(h)) continue;
            g_dragBorn.insert(h);
            held = true;
        }
        if (held) {
            ScheduleRetile(kHeldMs, force);
            return;
        }
    }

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
    for (auto it = g_restoreNow.begin(); it != g_restoreNow.end();) {
        it = IsWindow(*it) ? std::next(it) : g_restoreNow.erase(it);
    }
    for (auto it = g_floating.begin(); it != g_floating.end();) {
        it = IsWindow(*it) ? std::next(it) : g_floating.erase(it);
    }
    for (auto it = g_minSize.begin(); it != g_minSize.end();) {
        it = IsWindow(it->first) ? std::next(it) : g_minSize.erase(it);
    }

    // New windows, newest last (EnumWindows lists the topmost, i.e. most recent, first). They are
    // placed at once rather than animated: the system is already playing their open animation.
    std::unordered_set<HWND> instant;
    std::vector<HWND> fresh;
    for (auto it = ctx.windows.rbegin(); it != ctx.windows.rend(); ++it) {
        if (InOrder(*it)) continue;
        bool firstSight = g_seen.insert(*it).second;
        if (firstSight && !g_firstPass && g_cfg.restoreMaximized && IsZoomed(*it)) g_restoreNow.insert(*it);
        if (!g_firstPass && !g_dragBorn.erase(*it)) instant.insert(*it);
        fresh.push_back(*it);
    }
    g_firstPass = false;
    if (g_cfg.newFirst) {
        g_order.insert(g_order.begin(), fresh.rbegin(), fresh.rend());
    } else {
        g_order.insert(g_order.end(), fresh.begin(), fresh.end());
    }

    // Group visible (non-minimized) windows by monitor, preserving order.
    std::vector<Group> groups;
    for (HWND h : g_order) {
        if (!present.count(h) || IsIconic(h)) continue;
        auto hint = g_monitorHint.find(h);
        HMONITOR mon = hint != g_monitorHint.end() ? hint->second : MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
        auto g = std::find_if(groups.begin(), groups.end(), [&](const Group& x) { return x.monitor == mon; });
        if (g == groups.end()) {
            groups.push_back(Group{});
            g = groups.end() - 1;
            g->monitor = mon;
            g->area = TileArea(mon, MonitorScale(mon));
        }
        if (g_cfg.maxWindows <= 0 || static_cast<int>(g->order.size()) < g_cfg.maxWindows) {
            g->order.push_back(h);
            if (g_cfg.smartFit) AskMinSize(h);
        }
    }
    g_monitorHint.clear();

    ArrangeOptions o;
    o.force = force;
    o.instant = &instant;
    o.animMs = g_cfg.animate ? g_cfg.animMs : 0;
    bool restoring = !g_restoreNow.empty();
    Arrange(groups, o);
    g_groups = std::move(groups);
    if (restoring) ScheduleRetile(250, true);
}

// ---------------------------------------------------------------------------
// Dragging: live resizing of neighbouring windows and live swap preview
// ---------------------------------------------------------------------------
void CALLBACK DragEventProc(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD) {
    if (hwnd != g_drag.hwnd || idObject != OBJID_WINDOW || idChild != CHILDID_SELF || g_drag.timer) return;
    g_drag.timer = true;
    SetTimer(g_hwnd, TIMER_DRAG, kDragStepMs, nullptr);
}

void OnMoveSizeStart(HWND hwnd) {
    if (!g_cfg.enabled || g_paused) return;
    EndDrag();
    if (!InOrder(hwnd)) {
        // Not tiled (yet), for example a browser tab that has just become a window: nothing is
        // arranged until it is dropped.
        g_drag.hwnd = hwnd;
        g_dragBorn.insert(hwnd);
        return;
    }
    AnimatorStop(hwnd);
    KillTimer(g_hwnd, TIMER_RETILE);
    g_drag.hwnd = hwnd;
    RECT wr{};
    GetWindowRect(hwnd, &wr);
    g_drag.startVisible = VisibleRect(hwnd, wr);
    g_drag.start = g_groups;
    for (size_t gi = 0; gi < g_drag.start.size(); ++gi) {
        const auto& wins = g_drag.start[gi].wins;
        auto it = std::find(wins.begin(), wins.end(), hwnd);
        if (it != wins.end()) {
            g_drag.group = static_cast<int>(gi);
            g_drag.index = static_cast<int>(it - wins.begin());
        }
    }
    if (g_drag.group < 0) return;  // floating window (over the per-monitor limit)
    if (IsZoomed(hwnd)) g_drag.mode = DragState::Moving;  // dragging a maximized window restores it
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    // Location changes are watched only for the dragged window's process and only during the drag.
    g_drag.hook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, DragEventProc,
                                  pid, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

// Split whose cut produced the given edge of a tile (0 left, 1 top, 2 right, 3 bottom), or -1.
int FindSplit(const layout::Result& r, const layout::Rect& tile, int edge) {
    layout::Rect ex{tile.left - r.gapBefore, tile.top - r.gapBefore, tile.right + r.gapAfter,
                    tile.bottom + r.gapAfter};
    bool vertical = edge == 0 || edge == 2;
    int line = edge == 0 ? ex.left : edge == 1 ? ex.top : edge == 2 ? ex.right : ex.bottom;
    for (const layout::Split& s : r.splits) {
        if (s.vertical != vertical || std::abs(s.line - line) > 1) continue;
        if (s.area.left <= ex.left + 1 && s.area.top <= ex.top + 1 && s.area.right >= ex.right - 1 &&
            s.area.bottom >= ex.bottom - 1) {
            return s.id;
        }
    }
    return -1;
}

const layout::Split* SplitById(const layout::Result& r, int id) {
    for (const layout::Split& s : r.splits) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

// The user drags an edge of a tiled window: the cut that produced that edge follows it, and the
// windows sharing it are resized at the same time.
bool ResizeStep(const RECT& visible) {
    Group& g = g_drag.start[g_drag.group];
    const layout::Rect& tile = g.res.tiles[g_drag.index];
    const LONG now[4] = {visible.left, visible.top, visible.right, visible.bottom};
    const LONG was[4] = {g_drag.startVisible.left, g_drag.startVisible.top, g_drag.startVisible.right,
                         g_drag.startVisible.bottom};
    std::vector<std::pair<int, int>> moved;  // split id, edge
    for (int e = 0; e < 4; ++e) {
        if (now[e] == was[e] && g_drag.edgeSplit[e] == -2) continue;
        if (g_drag.edgeSplit[e] == -2) g_drag.edgeSplit[e] = FindSplit(g.res, tile, e);
        if (g_drag.edgeSplit[e] >= 0) moved.push_back({g_drag.edgeSplit[e], e});
    }
    if (moved.empty()) return false;
    std::sort(moved.begin(), moved.end());  // outer cuts first: they define the area of inner ones
    // Windows cannot be squeezed below their minimum size: the edge stops there.
    auto squeezed = [&]() {
        long long sum = 0;
        layout::Result r = ComputeGroup(g);
        for (size_t i = 0; i < r.tiles.size() && i < g.wins.size(); ++i) {
            if (g.wins[i] != g_drag.hwnd) sum += layout::Overflow(r.tiles[i], MinVisible(g.wins[i]));
        }
        return sum;
    };
    layout::Ratios& ov = g_overrides[KeyOf(g)];
    for (const auto& m : moved) {
        layout::Result r = ComputeGroup(g);
        const layout::Split* s = SplitById(r, m.first);
        if (!s) continue;
        int e = m.second;
        double line = e == 0   ? now[0] - r.gapBefore
                      : e == 1 ? now[1] - r.gapBefore
                      : e == 2 ? now[2] + r.gapAfter
                               : now[3] + r.gapAfter;
        double share = s->vertical ? (line - s->area.left) / std::max(1, s->area.Width())
                                   : (line - s->area.top) / std::max(1, s->area.Height());
        double good = s->vertical ? static_cast<double>(s->line - s->area.left) / std::max(1, s->area.Width())
                                  : static_cast<double>(s->line - s->area.top) / std::max(1, s->area.Height());
        long long before = squeezed();
        double wanted = std::max(0.05, std::min(0.95, share));
        ov[m.first] = wanted;
        if (squeezed() > before) {
            for (int i = 0; i < 12; ++i) {
                double mid = (good + wanted) / 2;
                ov[m.first] = mid;
                (squeezed() > before ? wanted : good) = mid;
            }
            ov[m.first] = good;
        }
    }
    std::vector<Group> one{g};
    ArrangeOptions o;
    o.force = true;
    o.keepTiles = true;
    o.live = true;
    o.skip = g_drag.hwnd;
    return Arrange(one, o);
}

HWND TileUnderCursor() {
    POINT pt;
    if (!GetCursorPos(&pt)) return nullptr;
    for (const Group& g : g_drag.start) {
        for (size_t i = 0; i < g.res.tiles.size() && i < g.wins.size(); ++i) {
            const layout::Rect& t = g.res.tiles[i];
            if (g.wins[i] != g_drag.hwnd && pt.x >= t.left && pt.x < t.right && pt.y >= t.top && pt.y < t.bottom) {
                return g.wins[i];
            }
        }
    }
    return nullptr;
}

// Groups of the drag start with the dragged window and `target` exchanged.
std::vector<Group> SwappedGroups(HWND target) {
    std::vector<Group> groups = g_drag.start;
    if (!target) return groups;
    for (Group& g : groups) {
        bool involved = std::find(g.wins.begin(), g.wins.end(), g_drag.hwnd) != g.wins.end() ||
                        std::find(g.wins.begin(), g.wins.end(), target) != g.wins.end();
        if (!involved) continue;
        g.order = g.wins;  // exchange what the user sees
        for (HWND& h : g.order) {
            if (h == g_drag.hwnd) {
                h = target;
            } else if (h == target) {
                h = g_drag.hwnd;
            }
        }
    }
    return groups;
}

// While a window is moved over another tile, the windows already show the swap that a drop makes.
void PreviewStep() {
    HWND target = TileUnderCursor();
    if (target == g_drag.previewTarget) return;
    g_drag.previewTarget = target;
    std::vector<Group> groups = SwappedGroups(target);
    ArrangeOptions o;
    o.force = true;
    o.skip = g_drag.hwnd;
    o.animMs = g_cfg.animate ? std::min(g_cfg.animMs, 200) : 0;
    Arrange(groups, o);
}

void DragStep() {
    if (!g_drag.hwnd || g_drag.group < 0) return;
    RECT wr;
    if (!IsWindow(g_drag.hwnd) || !GetWindowRect(g_drag.hwnd, &wr)) return;
    RECT vis = VisibleRect(g_drag.hwnd, wr);
    if (g_drag.mode == DragState::Unknown) {
        const RECT& s = g_drag.startVisible;
        if (vis.right - vis.left != s.right - s.left || vis.bottom - vis.top != s.bottom - s.top) {
            g_drag.mode = DragState::Resizing;
        } else if (vis.left != s.left || vis.top != s.top) {
            g_drag.mode = DragState::Moving;
        } else {
            return;
        }
    }
    bool again = false;
    if (g_drag.mode == DragState::Resizing) {
        again = ResizeStep(vis);
    } else if (g_cfg.dragSwap) {
        PreviewStep();
    }
    if (again && !g_drag.timer) {
        g_drag.timer = true;
        SetTimer(g_hwnd, TIMER_DRAG, kDragStepMs, nullptr);
    }
}

void OnMoveSizeEnd(HWND hwnd) {
    if (hwnd != g_drag.hwnd) return;
    if (g_drag.group >= 0) {
        KillTimer(g_hwnd, TIMER_DRAG);
        g_drag.timer = false;
        if (g_drag.mode == DragState::Resizing) {
            DragStep();  // final size
            AdoptArrangement(g_drag.start[g_drag.group]);  // keep every window where it is now
        } else if (g_drag.mode == DragState::Moving && g_cfg.dragSwap) {
            HWND target = TileUnderCursor();
            if (target && InOrder(hwnd) && InOrder(target)) {
                for (const Group& g : g_drag.start) {
                    if (std::find(g.wins.begin(), g.wins.end(), hwnd) != g.wins.end() ||
                        std::find(g.wins.begin(), g.wins.end(), target) != g.wins.end()) {
                        AdoptArrangement(g);
                    }
                }
                std::iter_swap(std::find(g_order.begin(), g_order.end(), hwnd),
                               std::find(g_order.begin(), g_order.end(), target));
                // Across monitors each window takes the other's monitor, wherever it was dropped.
                for (const Group& g : SwappedGroups(target)) {
                    for (HWND h : g.order) {
                        if (h == hwnd || h == target) g_monitorHint[h] = g.monitor;
                    }
                }
            }
        }
    }
    EndDrag();
    ScheduleRetile(10, true);
}

void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD) {
    if (!hwnd || idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
    switch (event) {
        case EVENT_SYSTEM_MOVESIZESTART:
            OnMoveSizeStart(hwnd);
            break;
        case EVENT_SYSTEM_MOVESIZEEND:
            OnMoveSizeEnd(hwnd);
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
            if (event == EVENT_OBJECT_SHOW && !InOrder(hwnd) && CloakReason(hwnd) == DWM_CLOAKED_APP &&
                IsTileCandidate(hwnd, g_cfg, true)) {
                g_prePlace[hwnd] = GetTickCount();
                ScheduleRetile(0, true);
            } else {
                ScheduleRetile(kShowDebounceMs, true);
            }
            SetTimer(g_hwnd, TIMER_RETILE_LATE, kLateMs, nullptr);
            SetTimer(g_hwnd, TIMER_RETILE_LATER, kLaterMs, nullptr);
            break;
        }
    }
}

// Full hooks while tiling; while a game or full-screen app is in front only the events that can
// end the pause are received, so Tiling11 does no work at all during play; none while disabled.
void SetHookMode(HookMode mode) {
    if (mode == g_hookMode) return;
    for (HWINEVENTHOOK h : g_hooks) UnhookWinEvent(h);
    g_hooks.clear();
    g_hookMode = mode;
    if (mode == HOOKS_NONE) return;
    std::vector<std::pair<DWORD, DWORD>> ranges = {
        {EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
        {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND},
    };
    if (mode == HOOKS_FULL) {
        ranges.push_back({EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND});
        ranges.push_back({EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE});
        ranges.push_back({EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED});
    }
    for (const auto& r : ranges) {
        HWINEVENTHOOK h = SetWinEventHook(r.first, r.second, nullptr, WinEventProc, 0, 0,
                                          WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (h) g_hooks.push_back(h);
    }
}

void SetEnabled(bool enabled) {
    g_cfg.enabled = enabled;
    UpdateTrayTip();
    if (enabled) {
        SetHookMode(HOOKS_FULL);
        ScheduleRetile(0, true);
    } else {
        EndDrag();
        AnimatorCancel();
        SetHookMode(HOOKS_NONE);
    }
}

void ResetManualSizes() { g_overrides.clear(); }

// "Rearrange windows": start again from the plain layout and from what the windows report.
void Rearrange() {
    ResetManualSizes();
    g_minSize.clear();
    ScheduleRetile(0, true);
}

// Updates are installed only when no game or full-screen app is in front, even while tiling is off.
void TryInstallUpdate() {
    KillTimer(g_hwnd, TIMER_UPDATE_INSTALL);
    if (g_pendingUpdate.empty()) return;
    Config strict = g_cfg;
    strict.pauseFullscreen = true;
    strict.detectGames = true;
    if (ShouldPauseForForeground(strict) || g_drag.hwnd) {
        SetTimer(g_hwnd, TIMER_UPDATE_INSTALL, 60 * 1000, nullptr);
        return;
    }
    std::wstring version = g_pendingUpdate;
    g_pendingUpdate.clear();
    TrayBalloon(Tr(S_NOTIFY_UPDATE_TITLE), TrFormat(S_NOTIFY_UPDATING, version));
    LaunchSettings(L"--install-update");
}

// ---------------------------------------------------------------------------
// Keyboard shortcuts (RegisterHotKey: no keyboard hook, nothing runs until a shortcut is pressed)
// ---------------------------------------------------------------------------
void UnregisterHotkeys() {
    for (int i = 0; i < HK_COUNT; ++i) UnregisterHotKey(g_hwnd, 1 + i);
}

// Registers the configured shortcuts and records those another app already owns, so the settings
// app can point them out.
void RegisterHotkeys() {
    UnregisterHotkeys();
    std::wstring failed;
    if (g_cfg.hotkeys && !g_hotkeysSuspended) {
        for (int i = 0; i < HK_COUNT; ++i) {
            UINT packed = g_cfg.hotkey[i];
            UINT vk = packed & 0xFF, mods = (packed >> 8) & (MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN);
            if (!vk) continue;
            if (!RegisterHotKey(g_hwnd, 1 + i, mods | MOD_NOREPEAT, vk)) {
                if (!failed.empty()) failed += L';';
                failed += kHotkeyKeys[i];
            }
        }
    }
    if (g_hotkeysSuspended) return;  // keep the last report while the settings app is recording
    std::wstring path = HotkeyStatusPath();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        std::string ascii;  // key names are plain ASCII
        for (wchar_t c : failed) ascii += static_cast<char>(c);
        DWORD written = 0;
        WriteFile(file, ascii.data(), static_cast<DWORD>(ascii.size()), &written, nullptr);
        CloseHandle(file);
    }
}

void SuspendHotkeys(bool suspend) {
    g_hotkeysSuspended = suspend;
    KillTimer(g_hwnd, TIMER_HOTKEYS_RESUME);
    // Safety net: shortcuts come back even if the settings app never says recording ended.
    if (suspend) SetTimer(g_hwnd, TIMER_HOTKEYS_RESUME, 60 * 1000, nullptr);
    RegisterHotkeys();
}

HWND ActiveWindow() {
    HWND fg = GetForegroundWindow();
    return fg ? GetAncestor(fg, GA_ROOT) : nullptr;
}

// Monitor group and index of a tiled window in the last applied layout.
bool FindTile(HWND hwnd, size_t& group, size_t& index) {
    for (size_t g = 0; g < g_groups.size(); ++g) {
        const auto& wins = g_groups[g].wins;
        auto it = std::find(wins.begin(), wins.end(), hwnd);
        if (it != wins.end()) {
            group = g;
            index = static_cast<size_t>(it - wins.begin());
            return true;
        }
    }
    return false;
}

void SwapInOrder(HWND a, HWND b) {
    auto ia = std::find(g_order.begin(), g_order.end(), a);
    auto ib = std::find(g_order.begin(), g_order.end(), b);
    if (ia == g_order.end() || ib == g_order.end() || ia == ib) return;
    std::iter_swap(ia, ib);
    ScheduleRetile(0, true);
}

void ChangeLayout(int step) {
    // Skip layouts that would be replaced at once because the open windows do not fit in them.
    const Group* shown = nullptr;
    size_t gi = 0, wi = 0;
    if (FindTile(ActiveWindow(), gi, wi)) {
        shown = &g_groups[gi];
    } else if (!g_groups.empty()) {
        shown = &g_groups[0];
    }
    int next = g_cfg.layout;
    for (int i = 0; i < layout::KindCount; ++i) {
        next = (next + step + layout::KindCount) % layout::KindCount;
        if (!shown || !g_cfg.enabled) break;
        Group trial = *shown;
        FitGroup(trial, next);
        if (trial.kind == next && next != shown->kind) break;
    }
    g_cfg.layout = next;
    WriteConfigInt(L"Tiling", L"Layout", g_cfg.layout);
    ResetManualSizes();
    ScheduleRetile(0, true);
}

void ChangeRatio(int step) {
    int next = std::max(20, std::min(80, g_cfg.masterRatio + step));
    if (next == g_cfg.masterRatio) return;
    g_cfg.masterRatio = next;
    WriteConfigInt(L"Tiling", L"MasterRatio", next);
    ResetManualSizes();
    ScheduleRetile(0, true);
}

// Takes the active window out of the layout (centered on its monitor) or puts it back.
void ToggleFloating() {
    HWND h = ActiveWindow();
    if (!h) return;
    if (g_floating.erase(h)) {
        ScheduleRetile(0, true);
        return;
    }
    if (!InOrder(h)) return;
    g_floating.insert(h);
    g_state.erase(h);
    if (!IsZoomed(h) && !IsIconic(h)) {
        MONITORINFO mi{sizeof(mi)};
        RECT wr;
        if (GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi) && GetWindowRect(h, &wr)) {
            const RECT& wa = mi.rcWork;
            int w = (wa.right - wa.left) * 3 / 5, ht = (wa.bottom - wa.top) * 7 / 10;
            int x = wa.left + ((wa.right - wa.left) - w) / 2, y = wa.top + ((wa.bottom - wa.top) - ht) / 2;
            RECT in = FrameInsets(h, wr);
            RECT to{x - in.left, y - in.top, x + w + in.right, y + ht + in.bottom};
            AnimatorRun({MoveItem{h, wr, to, false}}, g_cfg.animate ? g_cfg.animMs : 0);
        }
    }
    ScheduleRetile(0, true);
}

void OnHotkey(int action) {
    // Window actions need active tiling; the others always work (even during a pause).
    bool tiling = g_cfg.enabled && !g_paused && !g_drag.hwnd;
    switch (action) {
        case HK_TOGGLE:
            WriteConfigBool(L"Tiling", L"Enabled", !g_cfg.enabled);
            SetEnabled(!g_cfg.enabled);
            break;
        case HK_NEXT_LAYOUT:
            ChangeLayout(1);
            break;
        case HK_PREV_LAYOUT:
            ChangeLayout(-1);
            break;
        case HK_GROW_MAIN:
            ChangeRatio(5);
            break;
        case HK_SHRINK_MAIN:
            ChangeRatio(-5);
            break;
        case HK_RETILE:
            Rearrange();
            break;
        case HK_SETTINGS:
            LaunchSettings(nullptr);
            break;
        case HK_FLOAT:
            if (tiling) ToggleFloating();
            break;
        case HK_MOVE_PREV:
        case HK_MOVE_NEXT:
        case HK_SWAP_MAIN: {
            if (!tiling) break;
            HWND h = ActiveWindow();
            size_t g = 0, i = 0;
            if (!h || !FindTile(h, g, i)) break;
            const auto& wins = g_groups[g].wins;
            size_t n = wins.size();
            if (n < 2) break;
            size_t other;
            if (action == HK_SWAP_MAIN) {
                other = i == 0 ? 1 : 0;  // the main window swaps with the next one
            } else if (action == HK_MOVE_PREV) {
                other = (i + n - 1) % n;
            } else {
                other = (i + 1) % n;
            }
            HWND with = wins[other];
            AdoptArrangement(g_groups[g]);
            SwapInOrder(h, with);
            break;
        }
    }
}

void ApplyConfig(const Config& next, bool initial) {
    bool layoutChanged = !initial && (next.layout != g_cfg.layout || next.masterRatio != g_cfg.masterRatio);
    bool enabledChanged = !initial && next.enabled != g_cfg.enabled;
    g_cfg = next;
    if (layoutChanged) ResetManualSizes();
    ApplyAutostart(g_cfg.startWithWindows);
    if (g_cfg.showTray) {
        TrayAdd();
    } else {
        TrayRemove();
    }
    UpdateTrayTip();
    if (initial || enabledChanged) SetEnabled(g_cfg.enabled);
    RegisterHotkeys();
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
                Rearrange();
                break;
            case CMD_OPEN_SETTINGS:
                LaunchSettings(nullptr);
                break;
            case CMD_HOTKEYS_SUSPEND:
            case CMD_HOTKEYS_RESUME:
                SuspendHotkeys(wp == CMD_HOTKEYS_SUSPEND);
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
                case TIMER_RETILE_LATER:
                    KillTimer(hwnd, wp);
                    ScheduleRetile(0, true);
                    break;
                case TIMER_DRAG:
                    KillTimer(hwnd, TIMER_DRAG);
                    g_drag.timer = false;
                    DragStep();
                    break;
                case TIMER_UPDATE_INSTALL:
                    TryInstallUpdate();
                    break;
                case TIMER_SETTLE:
                    CheckSettled();
                    break;
                case TIMER_HOTKEYS_RESUME:
                    SuspendHotkeys(false);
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
                    g_pendingUpdate = *version;  // installed as soon as no game is in front
                    SetTimer(hwnd, TIMER_UPDATE_INSTALL, 3000, nullptr);
                } else {
                    TrayBalloon(Tr(S_NOTIFY_UPDATE_TITLE), TrFormat(S_NOTIFY_UPDATE_BODY, *version));
                }
                delete version;
            }
            return 0;
        }
        case WM_HOTKEY:
            if (wp >= 1 && wp <= HK_COUNT) OnHotkey(static_cast<int>(wp) - 1);
            return 0;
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
                    Rearrange();
                    break;
                case MENU_PAUSE:
                    WriteConfigBool(L"Tiling", L"Enabled", !g_cfg.enabled);
                    SetEnabled(!g_cfg.enabled);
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
            UnregisterHotkeys();
            EndDrag();
            SetHookMode(HOOKS_NONE);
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
    ScheduleRetile(0, true);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (mutex) CloseHandle(mutex);
    return 0;
}
