// Pure layout computation: no Windows dependencies, so it can be unit tested anywhere.
//
// Every layout is built from binary cuts ("splits"). Each split has a stable id within a
// layout/window count, so dragging the edge between two windows can override the ratio of
// exactly the split that produced that edge.
#pragma once
#include <functional>
#include <map>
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

// Values are stored in settings.ini: never renumber existing kinds.
enum Kind {
    Spiral = 0,       // dwindle, main window on the left
    Master = 1,       // main area on the left, stack on the right
    Columns = 2,
    Rows = 3,
    Grid = 4,
    SpiralRight = 5,  // dwindle, main window on the right
    MasterRight = 6,  // main area on the right, stack on the left
    Centered = 7,     // main area in the center, columns on both sides
    MasterTop = 8,    // main area on top, stack in columns below
    Fibonacci = 9,    // true spiral: left, top, right, bottom, ...
    KindCount = 10
};

// True for layouts that use the main area ratio.
bool UsesRatio(int kind);

struct Split {
    int id;
    bool vertical;  // true: the cut line is vertical (x = line), windows side by side
    Rect area;      // area that was cut (in gap-expanded coordinates)
    int line;       // cut position (x for vertical cuts, y for horizontal ones)
};

using Ratios = std::map<int, double>;  // split id -> ratio override (0..1)

struct Result {
    std::vector<Rect> tiles;    // visual tiles, in window order
    std::vector<Split> splits;  // cuts used to build the tiles
    int gapBefore = 0;          // tile edge = cut line + gapBefore (left/top side of a cut)
    int gapAfter = 0;           // tile edge = cut line - gapAfter (right/bottom side of a cut)
};

// Computes `count` visual tiles inside `area` (already reduced by the screen margins).
// `ratio` is the main area share (0.1 - 0.9). `gap` is the space between adjacent tiles;
// outer edges get no extra gap. `overrides` (optional) replaces the ratio of individual splits.
Result Compute(int kind, const Rect& area, int count, double ratio, int gap, const Ratios* overrides = nullptr);

struct Size {
    int w = 0, h = 0;  // 0 = no minimum
};

// Pixels by which a window with the given minimum size sticks out of a tile (0 = it fits).
int Overflow(const Rect& tile, const Size& min);

struct Fit {
    int kind = 0;           // layout to use
    std::vector<int> slot;  // slot[i] = tile given to window i
    long long overflow = 0; // total overflow left; 0 when every window fits
};

// Gives every window a tile that is large enough for its minimum size. `mins` lists the windows in
// their preferred order (window i wants tile i). A window that does not fit takes the smallest tile
// it fits in, moving as few other windows as possible. When no arrangement of the requested layout
// works, the most similar layout that does is used; if none works, the one with least overflow.
// `overrides` returns the manually changed split sizes of a layout (may return nullptr).
Fit FitWindows(int kind, const Rect& area, const std::vector<Size>& mins, double ratio, int gap,
               const std::function<const Ratios*(int)>& overrides);

}  // namespace layout
