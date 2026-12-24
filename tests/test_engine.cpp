// End-to-end test of the engine on a real Windows desktop (run by CI).
// Usage: test_engine.exe <path to Tiling11.exe>
// It writes %APPDATA%\Tiling11\settings.ini and refuses to run if that file already exists.
#ifndef UNICODE
#define UNICODE
#endif
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond, what)                       \
    do {                                        \
        bool ok_ = (cond);                      \
        std::printf("%s %s\n", ok_ ? "ok  " : "FAIL", what); \
        if (!ok_) ++failures;                   \
    } while (0)

struct Limits {
    SIZE min{};
    bool reports = true;  // false: enforces the minimum without telling anybody
};
static std::map<HWND, Limits> g_limits;
static Limits g_creating;

static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto it = g_limits.find(h);
    const Limits& l = it == g_limits.end() ? g_creating : it->second;
    if (msg == WM_GETMINMAXINFO && l.reports && l.min.cx) {
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = POINT{l.min.cx, l.min.cy};
        return 0;
    }
    if (msg == WM_WINDOWPOSCHANGING && !l.reports) {
        auto* p = reinterpret_cast<WINDOWPOS*>(lp);
        if (!(p->flags & SWP_NOSIZE)) {
            p->cx = std::max<int>(p->cx, l.min.cx);
            p->cy = std::max<int>(p->cy, l.min.cy);
        }
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void Pump(DWORD ms) {
    DWORD end = GetTickCount() + ms;
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        LONG left = static_cast<LONG>(end - GetTickCount());
        if (left <= 0) return;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, std::min<DWORD>(static_cast<DWORD>(left), 10), QS_ALLINPUT);
    }
}

static HWND Open(const wchar_t* title, Limits l, int x = 60, int y = 60) {
    g_creating = l;
    HWND h = CreateWindowExW(0, L"Tiling11Test", title, WS_OVERLAPPEDWINDOW, x, y, 420, 320, nullptr, nullptr,
                             GetModuleHandleW(nullptr), nullptr);
    g_limits[h] = l;
    g_creating = Limits{};
    ShowWindow(h, SW_SHOWNORMAL);
    return h;
}

static RECT Visible(HWND h) {
    RECT r{};
    DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r));
    return r;
}

static void Dump(const std::vector<HWND>& wins) {
    for (HWND h : wins) {
        wchar_t t[32];
        GetWindowTextW(h, t, 32);
        RECT r = Visible(h);
        std::printf("     %-8ls %5ld,%5ld  %4ldx%ld\n", t, r.left, r.top, r.right - r.left, r.bottom - r.top);
    }
}

static bool AllVisible(const std::vector<HWND>& wins, const RECT& wa) {
    for (HWND h : wins) {
        RECT r = Visible(h);
        if (r.left < wa.left || r.top < wa.top || r.right > wa.right || r.bottom > wa.bottom) return false;
    }
    return true;
}

static bool NoOverlap(const std::vector<HWND>& wins) {
    for (size_t i = 0; i < wins.size(); ++i) {
        for (size_t j = i + 1; j < wins.size(); ++j) {
            RECT a = Visible(wins[i]), b = Visible(wins[j]), o;
            if (IntersectRect(&o, &a, &b)) return false;
        }
    }
    return true;
}

static std::wstring g_ini;
static void Set(const wchar_t* section, const wchar_t* key, int value) {
    WritePrivateProfileStringW(section, key, std::to_wstring(value).c_str(), g_ini.c_str());
}

static void Reload() {
    HWND engine = FindWindowW(L"Tiling11.EngineWindow", nullptr);
    PostMessageW(engine, RegisterWindowMessageW(L"Tiling11.Command"), 1, 0);
}

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t appdata[MAX_PATH];
    GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    std::wstring dir = std::wstring(appdata) + L"\\Tiling11";
    g_ini = dir + L"\\settings.ini";
    if (GetFileAttributesW(g_ini.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::printf("Tiling11 settings already exist: not touching them\n");
        return 2;
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    Set(L"Tiling", L"Layout", 0);
    Set(L"Tiling", L"MasterRatio", 50);
    Set(L"Games", L"PauseFullscreen", 0);
    Set(L"Games", L"DetectGames", 0);
    Set(L"General", L"StartWithWindows", 0);
    Set(L"General", L"CheckUpdates", 0);
    Set(L"General", L"ShowTrayIcon", 0);

    WNDCLASSW wc{};
    wc.lpfnWndProc = Proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = L"Tiling11Test";
    RegisterClassW(&wc);

    // Other windows on the desktop (the console of the CI agent) would be tiled too.
    EnumWindows(
        [](HWND h, LPARAM) -> BOOL {
            if (IsWindowVisible(h) && !IsIconic(h) && (GetWindowLongW(h, GWL_STYLE) & WS_THICKFRAME)) {
                ShowWindow(h, SW_MINIMIZE);
            }
            return TRUE;
        },
        0);
    Pump(500);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + std::wstring(argv[1]) + L"\"";
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return 2;
    Pump(1500);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int W = wa.right - wa.left, H = wa.bottom - wa.top;
    std::printf("work area %dx%d\n", W, H);

    std::vector<HWND> wins;
    wins.push_back(Open(L"A", {}));
    Pump(600);
    wins.push_back(Open(L"B", {}));
    Pump(600);
    wins.push_back(Open(L"C", {}));
    Pump(2500);
    Dump(wins);
    CHECK(AllVisible(wins, wa) && NoOverlap(wins), "three windows are tiled");
    RECT bigTile = Visible(wins[1]);

    // 1. A window that reports a minimum size too large for the last tile.
    Limits big;
    big.min = SIZE{W * 42 / 100, H * 40 / 100};
    HWND steam = Open(L"Steam", big);
    wins.push_back(steam);
    Pump(2500);
    Dump(wins);
    CHECK(AllVisible(wins, wa) && NoOverlap(wins), "window with a reported minimum size fits");
    RECT s = Visible(steam);
    CHECK(s.left == bigTile.left && s.top == bigTile.top, "it took the smallest tile that is large enough");

    // 2. Columns cannot hold it: another layout is used, and the chosen one comes back afterwards.
    Set(L"Tiling", L"Layout", 2);
    Reload();
    Pump(2000);
    Dump(wins);
    CHECK(AllVisible(wins, wa) && NoOverlap(wins), "layout changed because columns are too narrow");
    Set(L"Tiling", L"SmartFit", 0);
    Reload();
    Pump(2000);
    CHECK(!NoOverlap(wins) || !AllVisible(wins, wa), "with the option off the window does not fit (control)");
    Set(L"Tiling", L"SmartFit", 1);
    Reload();
    Pump(2000);
    CHECK(AllVisible(wins, wa) && NoOverlap(wins), "option on again");
    DestroyWindow(steam);
    wins.pop_back();
    Pump(1500);
    RECT a = Visible(wins[0]), b = Visible(wins[1]), c = Visible(wins[2]);
    Dump(wins);
    CHECK(a.top == b.top && b.top == c.top && a.bottom == c.bottom, "columns are back once the window is closed");

    // 3. A window that enforces its minimum size without reporting it.
    Set(L"Tiling", L"Layout", 0);
    Reload();
    Pump(1200);
    big.reports = false;
    HWND silent = Open(L"Silent", big);
    wins.push_back(silent);
    Pump(3500);
    Dump(wins);
    CHECK(AllVisible(wins, wa) && NoOverlap(wins), "window that refuses sizes silently fits");
    DestroyWindow(silent);
    wins.pop_back();
    Pump(1500);

    // 4. A browser tab torn off: the window appears and moves while the button is held down.
    std::vector<RECT> before;
    for (HWND h : wins) before.push_back(Visible(h));
    int x = wa.left + W / 3, y = wa.top + H / 3;
    SetCursorPos(x + 100, y + 100);
    mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    HWND tab = Open(L"Tab", {}, x, y);
    bool undisturbed = true;
    for (int i = 0; i < 60; ++i) {
        SetWindowPos(tab, nullptr, x + i, y + i, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        Pump(12);
        RECT r;
        GetWindowRect(tab, &r);
        undisturbed = undisturbed && r.left == x + i && r.top == y + i && r.right - r.left == 420;
        for (size_t w = 0; w < wins.size(); ++w) {
            RECT v = Visible(wins[w]);
            undisturbed = undisturbed && EqualRect(&v, &before[w]);
        }
    }
    CHECK(undisturbed, "nothing moves while a new window is being dragged");
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
    // Record the glide to the tile.
    std::vector<RECT> path;
    LARGE_INTEGER f, t0, t;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    double lastChange = 0;
    do {
        Pump(1);
        RECT r;
        GetWindowRect(tab, &r);
        QueryPerformanceCounter(&t);
        if (path.empty() || !EqualRect(&path.back(), &r)) {
            path.push_back(r);
            lastChange = static_cast<double>(t.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
        }
    } while ((t.QuadPart - t0.QuadPart) / f.QuadPart < 2);
    wins.push_back(tab);
    Dump(wins);
    double total = 0, largest = 0;
    for (size_t i = 1; i < path.size(); ++i) {
        double d = std::abs(path[i].left - path[i - 1].left) + std::abs(path[i].top - path[i - 1].top) +
                   std::abs(path[i].right - path[i - 1].right) + std::abs(path[i].bottom - path[i - 1].bottom);
        total += d;
        largest = std::max(largest, d);
    }
    std::printf("     glide: %d steps, largest %.0f%% of the way, settled after %.0f ms\n",
                static_cast<int>(path.size()) - 1, total > 0 ? largest * 100 / total : 0, lastChange);
    CHECK(AllVisible(wins, wa) && NoOverlap(wins), "the dropped window is tiled");
    CHECK(path.size() > 6 && largest < total * 0.35, "it glides to its tile without jumps");
    CHECK(lastChange < 700, "the animation is not restarted by later events");

    CHECK(WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT, "the engine is still running");
    PostMessageW(FindWindowW(L"Tiling11.EngineWindow", nullptr), WM_CLOSE, 0, 0);
    CHECK(WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0, "the engine closes cleanly");
    TerminateProcess(pi.hProcess, 1);
    DeleteFileW(g_ini.c_str());
    DeleteFileW((dir + L"\\hotkeys.status").c_str());
    std::printf(failures ? "%d checks failed\n" : "engine tests passed\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
