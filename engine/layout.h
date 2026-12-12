// Pure layout computation: no Windows dependencies, so it can be unit tested anywhere.
#pragma once
#include <vector>

namespace layout {

struct Rect {
    int left = 0, top = 0, right = 0, bottom = 0;
    int Width() const { return right - left; }
    int Height() const { return bottom - top; }
    bool operator==(const Rect& o) const {
        return left == o.left && top == o.top && right == o.right && bottom == o.bottom;
    }
};

enum Kind {
    Spiral = 0,   // dwindle: each window splits the remaining space along its longer side
    Master = 1,   // one main area plus an evenly divided stack
    Columns = 2,
    Rows = 3,
    Grid = 4,
    KindCount = 5
};

// Computes `count` visual tiles inside `area` (already reduced by the screen margins).
// `ratio` is the main area share (0.1 - 0.9) used by Spiral and Master.
// `gap` is the space in pixels between adjacent tiles. Outer edges get no extra gap.
std::vector<Rect> Compute(int kind, const Rect& area, int count, double ratio, int gap);

}  // namespace layout
