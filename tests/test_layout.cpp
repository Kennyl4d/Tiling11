// Unit tests for engine/layout.cpp. Build: g++ -std=c++17 tests/test_layout.cpp engine/layout.cpp
#include <cstdio>
#include <cstdlib>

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

int main() {
    const Rect area{8, 8, 1912, 1030};
    for (int kind = 0; kind < layout::KindCount; ++kind) {
        for (int n = 1; n <= 9; ++n) {
            for (int gap : {0, 7, 8}) {
                auto tiles = layout::Compute(kind, area, n, 0.55, gap);
                CHECK(static_cast<int>(tiles.size()) == n);
                long long sum = 0;
                for (int i = 0; i < n; ++i) {
                    CHECK(Inside(tiles[i], area));
                    CHECK(tiles[i].Width() > 0 && tiles[i].Height() > 0);
                    sum += 1LL * tiles[i].Width() * tiles[i].Height();
                    for (int j = i + 1; j < n; ++j) CHECK(!Overlap(tiles[i], tiles[j]));
                }
                if (gap == 0) CHECK(sum == 1LL * area.Width() * area.Height());  // no holes
            }
        }
    }
    // A single window fills the whole area.
    CHECK(layout::Compute(layout::Spiral, area, 1, 0.55, 8)[0] == area);
    // Two columns are exactly one gap apart and touch the outer edges.
    auto two = layout::Compute(layout::Columns, area, 2, 0.5, 8);
    CHECK(two[0].left == area.left && two[1].right == area.right);
    CHECK(two[1].left - two[0].right == 8);
    // Master: the main area follows the ratio.
    auto m = layout::Compute(layout::Master, Rect{0, 0, 1000, 500}, 3, 0.6, 0);
    CHECK(m[0].right == 600 && m[1].left == 600 && m[1].bottom == m[2].top);
    // Portrait master stacks vertically.
    auto p = layout::Compute(layout::Master, Rect{0, 0, 500, 1000}, 2, 0.5, 0);
    CHECK(p[0].bottom == 500 && p[1].top == 500 && p[1].left == 0);
    if (failures) return EXIT_FAILURE;
    std::printf("layout tests passed\n");
    return EXIT_SUCCESS;
}
