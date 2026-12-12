// Smoothly moves windows to their new tiles on a worker thread synchronised with DWM
// composition (one step per displayed frame). The thread sleeps on an event while idle,
// so it costs no CPU when nothing is moving.
#include "common.h"

#include <dwmapi.h>

#include <atomic>
#include <cmath>
#include <mutex>

namespace {

std::mutex g_mutex;
std::vector<MoveItem> g_pending;
int g_duration = 0;
HANDLE g_wake = nullptr;
HANDLE g_thread = nullptr;
std::atomic<unsigned> g_generation{0};
std::atomic<bool> g_quit{false};
std::atomic<bool> g_busy{false};

const UINT kFlags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;

void Place(HWND hwnd, const RECT& r) {
    SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, kFlags);
}

int Lerp(int a, int b, double t) { return a + static_cast<int>(std::lround((b - a) * t)); }

DWORD WINAPI Worker(LPVOID) {
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    for (;;) {
        WaitForSingleObject(g_wake, INFINITE);
        if (g_quit) return 0;
        std::vector<MoveItem> items;
        int duration;
        unsigned generation;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            items.swap(g_pending);
            duration = g_duration;
            generation = g_generation;
        }
        if (items.empty()) continue;
        g_busy = true;
        std::vector<RECT> last(items.size());
        for (size_t i = 0; i < items.size(); ++i) last[i] = items[i].from;

        LARGE_INTEGER start, now;
        QueryPerformanceCounter(&start);
        for (;;) {
            if (g_quit || g_generation != generation) break;
            QueryPerformanceCounter(&now);
            double t = static_cast<double>(now.QuadPart - start.QuadPart) * 1000.0 /
                       static_cast<double>(freq.QuadPart) / duration;
            bool done = t >= 1.0;
            double e = done ? 1.0 : 1.0 - std::pow(1.0 - t, 3.0);  // ease-out cubic
            for (size_t i = 0; i < items.size(); ++i) {
                const MoveItem& m = items[i];
                RECT r{Lerp(m.from.left, m.to.left, e), Lerp(m.from.top, m.to.top, e),
                       Lerp(m.from.right, m.to.right, e), Lerp(m.from.bottom, m.to.bottom, e)};
                if (!EqualRect(&r, &last[i])) {
                    Place(m.hwnd, r);
                    last[i] = r;
                }
            }
            if (done) break;
            if (FAILED(DwmFlush())) Sleep(8);  // wait for the next composed frame
        }
        g_busy = false;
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
    if (durationMs <= 0 || !g_thread) {
        AnimatorCancel();
        for (const MoveItem& m : items) Place(m.hwnd, m.to);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_pending = std::move(items);
        g_duration = durationMs;
        ++g_generation;
    }
    SetEvent(g_wake);
}

void AnimatorCancel() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_pending.clear();
    ++g_generation;
}

bool AnimatorBusy() { return g_busy; }
