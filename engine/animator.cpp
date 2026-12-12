// Smoothly moves windows to their new tiles on a worker thread synchronised with DWM
// composition (one step per displayed frame). The thread sleeps on an event while idle,
// so it costs no CPU when nothing is moving.
//
// Smoothness rules:
//  - frames are computed for the moment they will be shown (next vertical blank), with the
//    deceleration curve Windows uses for its own window transitions;
//  - a window that has not yet applied the previous frame is not sent a new one, so slow apps
//    never queue a backlog of moves (which shows up as stutter and redraw glitches);
//  - windows that are just opening are placed at once, letting the system open animation play
//    undisturbed.
#include "common.h"

#include <dwmapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace {

std::mutex g_mutex;
std::vector<MoveItem> g_pending;  // new moves, picked up by the worker at its next frame
int g_duration = 0;
bool g_cancel = false;  // drop every move in progress
HANDLE g_wake = nullptr;
HANDLE g_thread = nullptr;
std::atomic<bool> g_quit{false};
std::atomic<bool> g_busy{false};

const UINT kFlags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
const int kMaxSkips = 3;  // frames a slow window may lag before it is sent the current frame anyway

void Place(HWND hwnd, const RECT& r) {
    SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, kFlags);
}

int Lerp(int a, int b, double e) { return a + static_cast<int>(std::lround((b - a) * e)); }

// Cubic Bézier easing with control points (x1, y1) and (x2, y2), as in CSS/XAML key splines.
double Bezier(double t, double x1, double y1, double x2, double y2) {
    auto curve = [](double s, double p1, double p2) {
        double u = 1.0 - s;
        return 3 * u * u * s * p1 + 3 * u * s * s * p2 + s * s * s;
    };
    double lo = 0.0, hi = 1.0, s = t;
    for (int i = 0; i < 24; ++i) {  // bisection on x(s) = t
        s = (lo + hi) / 2;
        if (curve(s, x1, x2) < t) {
            lo = s;
        } else {
            hi = s;
        }
    }
    return curve(s, y1, y2);
}

// Deceleration curve of Windows 11 window and panel transitions.
double Ease(double t) { return Bezier(t, 0.1, 0.9, 0.2, 1.0); }

struct Track {
    MoveItem m;
    LONGLONG start;  // QPC time of the first frame
    int duration;    // ms
    RECT sent;       // last rect requested
    int skips;       // consecutive frames skipped while waiting for the window
};

// Time at which the next frame will be on screen: the next vertical blank.
LONGLONG NextFrameTime() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    DWM_TIMING_INFO ti{};
    ti.cbSize = sizeof(ti);
    if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &ti)) && ti.qpcRefreshPeriod > 0) {
        LONGLONG period = static_cast<LONGLONG>(ti.qpcRefreshPeriod);
        LONGLONG next = static_cast<LONGLONG>(ti.qpcVBlank);
        if (next < now.QuadPart) next += ((now.QuadPart - next) / period + 1) * period;
        return next;
    }
    return now.QuadPart;
}

DWORD WINAPI Worker(LPVOID) {
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    std::vector<Track> tracks;
    for (;;) {
        if (tracks.empty()) {
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (g_pending.empty()) g_busy = false;
            }
            WaitForSingleObject(g_wake, INFINITE);
        }
        if (g_quit) return 0;

        // New moves replace the move in progress of the same window; other windows keep going.
        std::vector<MoveItem> items;
        int duration;
        bool cancel;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            items.swap(g_pending);
            duration = g_duration;
            cancel = g_cancel;
            g_cancel = false;
        }
        if (cancel) tracks.clear();
        LONGLONG frame = NextFrameTime();
        for (const MoveItem& m : items) {
            tracks.erase(std::remove_if(tracks.begin(), tracks.end(), [&](const Track& k) { return k.m.hwnd == m.hwnd; }),
                         tracks.end());
            if (m.instant) {
                Place(m.hwnd, m.to);
            } else {
                tracks.push_back(Track{m, frame, duration, m.from, 0});
            }
        }
        if (tracks.empty()) continue;
        g_busy = true;

        for (Track& k : tracks) {
            const MoveItem& m = k.m;
            double t = static_cast<double>(frame - k.start) * 1000.0 / static_cast<double>(freq.QuadPart) / k.duration;
            if (t < 0) t = 0;
            bool last = t >= 1.0;
            double e = last ? 1.0 : Ease(t);
            RECT r{Lerp(m.from.left, m.to.left, e), Lerp(m.from.top, m.to.top, e), Lerp(m.from.right, m.to.right, e),
                   Lerp(m.from.bottom, m.to.bottom, e)};
            if (!IsWindow(m.hwnd) || IsHungAppWindow(m.hwnd)) {
                k.duration = 0;  // finished: hung windows are left alone
                continue;
            }
            if (EqualRect(&r, &k.sent)) {
                if (last) k.duration = 0;
                continue;
            }
            // Wait for the window to apply the previous step (its position, which apps never clamp)
            // before sending the next one. A window that never catches up gets its target anyway.
            RECT cur;
            bool applied = GetWindowRect(m.hwnd, &cur) && cur.left == k.sent.left && cur.top == k.sent.top;
            if (!applied && k.skips < kMaxSkips && t < 2.0) {
                ++k.skips;
                continue;
            }
            Place(m.hwnd, r);
            k.sent = r;
            k.skips = 0;
            if (last) k.duration = 0;
        }
        tracks.erase(std::remove_if(tracks.begin(), tracks.end(), [](const Track& k) { return k.duration == 0; }),
                     tracks.end());
        if (!tracks.empty() && FAILED(DwmFlush())) Sleep(8);  // wait for the next composed frame
    }
}

}  // namespace

void AnimatorInit() {
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_thread = CreateThread(nullptr, 64 * 1024, Worker, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
}

void AnimatorShutdown() {
    g_quit = true;
    if (g_wake) SetEvent(g_wake);
    if (g_thread) {
        WaitForSingleObject(g_thread, 2000);
        CloseHandle(g_thread);
    }
    if (g_wake) CloseHandle(g_wake);
    g_thread = g_wake = nullptr;
}

void AnimatorRun(std::vector<MoveItem> items, int durationMs) {
    if (items.empty()) return;
    if (!g_thread) {
        for (const MoveItem& m : items) Place(m.hwnd, m.to);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        // Moves not yet picked up are superseded by newer ones for the same window.
        for (MoveItem& m : items) {
            g_pending.erase(std::remove_if(g_pending.begin(), g_pending.end(),
                                           [&](const MoveItem& p) { return p.hwnd == m.hwnd; }),
                            g_pending.end());
            if (durationMs <= 0) m.instant = true;
            g_pending.push_back(m);
        }
        if (durationMs > 0) g_duration = durationMs;
        g_busy = true;
    }
    SetEvent(g_wake);
}

void AnimatorCancel() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_pending.clear();
    g_cancel = true;
}

bool AnimatorBusy() { return g_busy; }
