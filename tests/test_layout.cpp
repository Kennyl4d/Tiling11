// Unit tests for engine/layout.cpp. Build: g++ -std=c++17 tests/test_layout.cpp engine/layout.cpp
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../engine/layout.h"

using layout::Rect;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static bool Inside(const Rect& r, const Rect& a) {
    return r.left >= a.left && r.top >= a.top && r.right <= a.right && r.bottom <= a.bottom;
}

static bool Overlap(const Rect& a, const Rect& b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

static std::vector<Rect> Tiles(int kind, const Rect& area, int n, double ratio, int gap,
                               const layout::Ratios* ov = nullptr) {
    return layout::Compute(kind, area, n, ratio, gap, ov).tiles;
}

static void CheckValid(int kind, const Rect& area, int n, int gap, const layout::Ratios* ov = nullptr) {
    layout::Result r = layout::Compute(kind, area, n, 0.55, gap, ov);
    const std::vector<Rect>& tiles = r.tiles;
    CHECK(static_cast<int>(tiles.size()) == n);
    CHECK(static_cast<int>(r.splits.size()) == n - 1);
    long long sum = 0;
    for (int i = 0; i < static_cast<int>(tiles.size()); ++i) {
        CHECK(Inside(tiles[i], area));
        CHECK(tiles[i].Width() > 0 && tiles[i].Height() > 0);
        sum += 1LL * tiles[i].Width() * tiles[i].Height();
        for (int j = i + 1; j < static_cast<int>(tiles.size()); ++j) CHECK(!Overlap(tiles[i], tiles[j]));
    }
    if (gap == 0) CHECK(sum == 1LL * area.Width() * area.Height());  // no holes
    // Every cut separates its two sides by exactly one gap.
    for (const layout::Split& s : r.splits) {
        int before = 0, after = 0;
        for (const Rect& t : tiles) {
            if (s.vertical) {
                if (t.right == s.line - r.gapAfter && t.top >= s.area.top && t.bottom <= s.area.bottom) ++before;
                if (t.left == s.line + r.gapBefore && t.top >= s.area.top && t.bottom <= s.area.bottom) ++after;
            } else {
                if (t.bottom == s.line - r.gapAfter && t.left >= s.area.left && t.right <= s.area.right) ++before;
                if (t.top == s.line + r.gapBefore && t.left >= s.area.left && t.right <= s.area.right) ++after;
            }
        }
        CHECK(before > 0 && after > 0);
    }
}

int main() {
    const Rect area{8, 8, 1912, 1030};
    const Rect portrait{0, 0, 1080, 1900};
    for (int kind = 0; kind < layout::KindCount; ++kind) {
        for (int n = 1; n <= 9; ++n) {
            for (int gap : {0, 1, 7, 8}) {
                CheckValid(kind, area, n, gap);
                CheckValid(kind, portrait, n, gap);
            }
        }
    }
    // A single window fills the whole area.
    CHECK(Tiles(layout::Spiral, area, 1, 0.55, 8)[0] == area);
    // Two columns are exactly one gap apart and touch the outer edges.
    auto two = Tiles(layout::Columns, area, 2, 0.5, 8);
    CHECK(two[0].left == area.left && two[1].right == area.right);
    CHECK(two[1].left - two[0].right == 8);
    // A gap change of one pixel is visible.
    auto g7 = Tiles(layout::Columns, area, 2, 0.5, 7);
    CHECK(g7[1].left - g7[0].right == 7);
    // Master: the main area follows the ratio.
    auto m = Tiles(layout::Master, Rect{0, 0, 1000, 500}, 3, 0.6, 0);
    CHECK(m[0].right == 600 && m[1].left == 600 && m[1].bottom == m[2].top);
    // Portrait master stacks vertically.
    auto p = Tiles(layout::Master, Rect{0, 0, 500, 1000}, 2, 0.5, 0);
    CHECK(p[0].bottom == 500 && p[1].top == 500 && p[1].left == 0);
    // Master right: main area on the right side.
    auto mr = Tiles(layout::MasterRight, Rect{0, 0, 1000, 500}, 3, 0.6, 0);
    CHECK(mr[0].left == 400 && mr[0].right == 1000 && mr[1].right == 400 && mr[2].right == 400);
    // Master top: main area on top, the others side by side below.
    auto mt = Tiles(layout::MasterTop, Rect{0, 0, 1000, 500}, 3, 0.6, 0);
    CHECK(mt[0].bottom == 300 && mt[1].top == 300 && mt[1].right == mt[2].left);
    // Spiral right: the first window is on the right.
    auto sr = Tiles(layout::SpiralRight, Rect{0, 0, 1000, 500}, 2, 0.6, 0);
    CHECK(sr[0].left == 400 && sr[0].right == 1000 && sr[1].left == 0);
    // Centered: two windows side by side, three or more with the main window in the middle.
    auto c2 = Tiles(layout::Centered, Rect{0, 0, 1000, 500}, 2, 0.6, 0);
    CHECK(c2[0].left == 0 && c2[0].right == 600 && c2[1].left == 600);
    auto c3 = Tiles(layout::Centered, Rect{0, 0, 1000, 500}, 3, 0.6, 0);
    CHECK(c3[0].left == 200 && c3[0].right == 800 && c3[1].left == 800 && c3[2].right == 200);
    auto c5 = Tiles(layout::Centered, Rect{0, 0, 1000, 500}, 5, 0.6, 0);
    CHECK(c5[1].left == 800 && c5[3].left == 800 && c5[1].bottom == c5[3].top);  // right column
    CHECK(c5[2].right == 200 && c5[4].right == 200 && c5[2].bottom == c5[4].top);  // left column
    // Fibonacci: left, top, right, bottom, ...
    auto f = Tiles(layout::Fibonacci, Rect{0, 0, 1000, 1000}, 5, 0.5, 0);
    CHECK(f[0].left == 0 && f[0].right == 500);
    CHECK(f[1].top == 0 && f[1].bottom == 500 && f[1].left == 500);
    CHECK(f[2].right == 1000 && f[2].top == 500 && f[2].left == 750);
    CHECK(f[3].bottom == 1000 && f[3].top == 750 && f[3].right == 750);
    // Overriding a cut moves exactly the edge it produced.
    layout::Ratios ov{{0, 0.3}};
    auto o = Tiles(layout::Master, Rect{0, 0, 1000, 500}, 3, 0.6, 0, &ov);
    CHECK(o[0].right == 300 && o[1].left == 300 && o[1].bottom == 250);
    for (int kind = 0; kind < layout::KindCount; ++kind) {
        layout::Ratios all{{0, 0.2}, {1, 0.8}, {2, 0.35}, {3, 0.65}};
        CheckValid(kind, area, 6, 8, &all);
    }
    // Ratio-based layouts are exactly the ones with a main window.
    CHECK(layout::UsesRatio(layout::Spiral) && !layout::UsesRatio(layout::Grid) && layout::UsesRatio(layout::Centered));
    // --- Windows with a minimum size ---
    using layout::Size;
    auto noOverrides = [](int) -> const layout::Ratios* { return nullptr; };
    const Rect hd{8, 8, 2552, 1384};
    // Everything fits: nothing moves.
    layout::Fit same = layout::FitWindows(layout::Spiral, hd, std::vector<Size>(4, Size{500, 300}), 0.5, 8, noOverrides);
    CHECK(same.kind == layout::Spiral && same.slot == (std::vector<int>{0, 1, 2, 3}) && same.overflow == 0);
    // Steam in the last, too small tile of a spiral takes the top right one, the smallest that is
    // large enough, and exchanges places with the window that was there.
    std::vector<Size> steam{{500, 300}, {500, 300}, {200, 200}, {1010, 600}};
    layout::Fit sf = layout::FitWindows(layout::Spiral, hd, steam, 0.5, 8, noOverrides);
    CHECK(sf.kind == layout::Spiral && sf.slot == (std::vector<int>{0, 3, 2, 1}) && sf.overflow == 0);
    // Three such windows do not fit in columns: the layout changes.
    layout::Fit cf = layout::FitWindows(layout::Columns, hd, {{500, 300}, {500, 300}, {1010, 600}}, 0.5, 8, noOverrides);
    CHECK(cf.kind != layout::Columns && cf.overflow == 0);
    // Manual split sizes are taken into account.
    layout::Ratios narrow{{0, 0.8}};
    layout::Fit nf = layout::FitWindows(layout::Master, hd, {{300, 300}, {1010, 600}}, 0.5, 8,
                                        [&](int k) { return k == layout::Master ? &narrow : nullptr; });
    CHECK(nf.kind == layout::Master && nf.slot == (std::vector<int>{1, 0}));
    // Any combination: a valid permutation, and never worse than leaving the windows where they are.
    unsigned seed = 1;
    auto rnd = [&](int n) { seed = seed * 1103515245u + 12345u; return static_cast<int>((seed >> 16) % static_cast<unsigned>(n)); };
    for (int round = 0; round < 3000; ++round) {
        int kind = rnd(layout::KindCount), n = 1 + rnd(9);
        const Rect& a = rnd(2) ? hd : portrait;
        std::vector<Size> mins;
        for (int i = 0; i < n; ++i) mins.push_back(rnd(3) ? Size{150 + rnd(300), 100 + rnd(200)} : Size{600 + rnd(3000), 400 + rnd(500)});
        layout::Fit fit = layout::FitWindows(kind, a, mins, 0.55, 8, noOverrides);
        CHECK(fit.kind >= 0 && fit.kind < layout::KindCount && static_cast<int>(fit.slot.size()) == n);
        std::vector<int> count(n, 0);
        for (int s : fit.slot) {
            CHECK(s >= 0 && s < n);
            if (s >= 0 && s < n) ++count[s];
        }
        for (int c : count) CHECK(c == 1);
        auto before = Tiles(kind, a, n, 0.55, 8), after = Tiles(fit.kind, a, n, 0.55, 8);
        long long was = 0, now = 0;
        for (int i = 0; i < n; ++i) {
            Size need{std::min(mins[i].w, a.Width()), std::min(mins[i].h, a.Height())};
            was += layout::Overflow(before[i], need);
            now += layout::Overflow(after[fit.slot[i]], need);
        }
        CHECK(now == fit.overflow && now <= was);
        if (was == 0) CHECK(fit.kind == kind);
        // Stable: applying the result as the new order changes nothing more.
        std::vector<Size> shown(n);
        for (int i = 0; i < n; ++i) shown[fit.slot[i]] = mins[i];
        if (fit.overflow == 0) {
            layout::Fit again = layout::FitWindows(fit.kind, a, shown, 0.55, 8, noOverrides);
            CHECK(again.kind == fit.kind);
            for (int i = 0; i < n; ++i) CHECK(again.slot[i] == i);
        }
    }
    if (failures) return EXIT_FAILURE;
    std::printf("layout tests passed\n");
    return EXIT_SUCCESS;
}
