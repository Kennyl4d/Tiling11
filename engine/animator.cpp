// Smoothly moves windows to their new tiles on a worker thread synchronised with DWM
// composition (one step per displayed frame). The thread sleeps on an event while idle,
// so it costs no CPU when nothing is moving.
//
// Smoothness rules:
//  - frames are computed for the moment they will be shown (next vertical blank), with a curve
//    chosen for its low top speed: no frame covers more than about 15% of the way at 60 Hz;
//  - a move that is repeated while it is already in progress is ignored, and a window that gets a
//    new target half-way keeps its speed: overlapping events never cause a jerk;
//  - a window that has not yet applied the previous frame is not sent a new one, so slow apps
//    never queue a backlog of moves. If it cannot keep up with being resized at every frame, it
//    gets its final size once and only its position is animated, which costs the app nothing;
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
std::vector<HWND> g_stop;  // windows whose move in progress must be dropped
bool g_cancel = false;     // drop every move in progress
HANDLE g_wake = nullptr;
HANDLE g_thread = nullptr;
std::atomic<bool> g_quit{false};
std::atomic<bool> g_busy{false};

const UINT kFlags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
const double kLagMs = 70;  // a window that applies nothing for this long stops being resized at every frame

void Place(HWND hwnd, const RECT& r) {
    SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, kFlags);
}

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

// Soft start and long deceleration. The initial slope is 1, which the speed hand-over relies on.
double Ease(double t) { return Bezier(t, 0.33, 0.33, 0.3, 1.0); }

struct Track {
    HWND hwnd;
    RECT to;
    double from[4];   // left, top, right, bottom
    double carry[4];  // extra initial speed (px per duration) inherited from an interrupted move
    LONGLONG start;   // QPC time of progress 0
    int duration;     // ms, 0 = finished
    RECT sent;        // last rect requested
    RECT seen;        // actual rect when that request was made
    LONGLONG sentAt;
    bool sizeOnce;    // the window is too slow to be resized at every frame
};

void EdgesAt(const Track& k, double t, double out[4]) {
    const double to[4] = {static_cast<double>(k.to.left), static_cast<double>(k.to.top), static_cast<double>(k.to.right),
                          static_cast<double>(k.to.bottom)};
    double e = t >= 1.0 ? 1.0 : Ease(t);
    double c = t >= 1.0 ? 0.0 : t * (1.0 - t) * (1.0 - t);
    for (int i = 0; i < 4; ++i) out[i] = k.from[i] + (to[i] - k.from[i]) * e + k.carry[i] * c;
}

struct Frame {
    LONGLONG shown;   // when the next frame will be on screen: the next vertical blank
    LONGLONG period;  // time between frames
};

Frame NextFrame(LONGLONG freq) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    DWM_TIMING_INFO ti{};
    ti.cbSize = sizeof(ti);
    if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &ti)) && ti.qpcRefreshPeriod > 0) {
        LONGLONG period = static_cast<LONGLONG>(ti.qpcRefreshPeriod);
        LONGLONG next = static_cast<LONGLONG>(ti.qpcVBlank);
        if (next < now.QuadPart) next += ((now.QuadPart - next) / period + 1) * period;
        return Frame{next, period};
    }
    return Frame{now.QuadPart, freq / 60};
}

DWORD WINAPI Worker(LPVOID) {
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    const double msPerTick = 1000.0 / static_cast<double>(freq.QuadPart);
    std::vector<Track> tracks;
    auto progress = [&](const Track& k, LONGLONG time) {
        return std::max(0.0, static_cast<double>(time - k.start) * msPerTick / k.duration);
    };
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
        std::vector<HWND> stop;
        int duration;
        bool cancel;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            items.swap(g_pending);
            stop.swap(g_stop);
            duration = g_duration;
            cancel = g_cancel;
            g_cancel = false;
        }
        if (cancel) tracks.clear();
        tracks.erase(std::remove_if(tracks.begin(), tracks.end(),
                                    [&](const Track& k) { return std::find(stop.begin(), stop.end(), k.hwnd) != stop.end(); }),
                     tracks.end());
        const Frame frame = NextFrame(freq.QuadPart);
        for (const MoveItem& m : items) {
            auto old = std::find_if(tracks.begin(), tracks.end(), [&](const Track& k) { return k.hwnd == m.hwnd; });
            if (m.instant) {
                if (old != tracks.end()) tracks.erase(old);
                Place(m.hwnd, m.to);
                continue;
            }
            if (old != tracks.end() && EqualRect(&old->to, &m.to)) continue;  // already on its way there
            Track k{};
            k.hwnd = m.hwnd;
            k.to = m.to;
            // The first frame already shows some movement instead of repeating the current position.
            k.start = frame.shown - frame.period;
            k.duration = std::max(1, duration);
            k.sent = k.seen = m.from;
            k.sentAt = frame.shown;
            k.from[0] = m.from.left;
            k.from[1] = m.from.top;
            k.from[2] = m.from.right;
            k.from[3] = m.from.bottom;
            if (old != tracks.end()) {
                // Continue from the current position at the current speed.
                double t = progress(*old, k.start), before[4];
                double dt = static_cast<double>(frame.period) * msPerTick / old->duration;
                EdgesAt(*old, t, k.from);
                EdgesAt(*old, std::max(0.0, t - dt), before);
                const LONG to[4] = {m.to.left, m.to.top, m.to.right, m.to.bottom};
                for (int i = 0; i < 4 && t > 0; ++i) {
                    double speed = (k.from[i] - before[i]) / (std::min(t, dt) * old->duration);  // px per ms
                    k.carry[i] = speed * k.duration - (to[i] - k.from[i]);  // the curve alone starts at slope 1
                }
                k.sent = old->sent;
                k.seen = old->seen;
                k.sentAt = old->sentAt;
                k.sizeOnce = old->sizeOnce;
                *old = k;
            } else {
                tracks.push_back(k);
            }
        }
        if (tracks.empty()) continue;
        g_busy = true;

        for (Track& k : tracks) {
            RECT cur;
            if (!IsWindow(k.hwnd) || IsHungAppWindow(k.hwnd) || !GetWindowRect(k.hwnd, &cur)) {
                k.duration = 0;  // finished: hung windows are left alone
                continue;
            }
            double t = progress(k, frame.shown);
            bool last = t >= 1.0;
            // Wait for the window to apply the previous step before sending the next one. The rect
            // changes at all (rather than matching) because apps may limit their size.
            bool applied = EqualRect(&cur, &k.sent) || !EqualRect(&cur, &k.seen);
            if (!applied) {
                if (static_cast<double>(frame.shown - k.sentAt) * msPerTick < kLagMs) continue;
                k.sizeOnce = true;
            }
            double e[4];
            EdgesAt(k, t, e);
            RECT r{std::lround(e[0]), std::lround(e[1]), std::lround(e[2]), std::lround(e[3])};
            if (last) {
                r = k.to;
            } else if (k.sizeOnce) {
                r.right = r.left + (k.to.right - k.to.left);
                r.bottom = r.top + (k.to.bottom - k.to.top);
            }
            if (last) k.duration = 0;
            if (EqualRect(&r, &k.sent)) continue;
            Place(k.hwnd, r);
            k.sent = r;
            k.seen = cur;
            k.sentAt = frame.shown;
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
    // The thread sleeps nearly all the time; when it does run, a late frame is a visible stutter.
    if (g_thread) SetThreadPriority(g_thread, THREAD_PRIORITY_HIGHEST);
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

void AnimatorStop(HWND hwnd) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_pending.erase(std::remove_if(g_pending.begin(), g_pending.end(), [&](const MoveItem& p) { return p.hwnd == hwnd; }),
                    g_pending.end());
    if (g_busy) g_stop.push_back(hwnd);
}

void AnimatorCancel() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_pending.clear();
    g_cancel = true;
}

bool AnimatorBusy() { return g_busy; }
