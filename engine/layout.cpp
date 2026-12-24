#include "layout.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace layout {
namespace {

class Builder {
public:
    Builder(const Ratios* overrides, std::vector<Split>& splits) : overrides_(overrides), splits_(splits) {}

    // Cuts `r` in two. `share` is the size of the first part (left or top) as a fraction.
    void Cut(const Rect& r, bool vertical, double share, Rect& first, Rect& second) {
        int id = next_++;
        if (overrides_) {
            auto it = overrides_->find(id);
            if (it != overrides_->end()) share = it->second;
        }
        share = std::max(0.05, std::min(0.95, share));
        first = second = r;
        int line;
        if (vertical) {
            line = r.left + static_cast<int>(std::lround(r.Width() * share));
            first.right = second.left = line;
        } else {
            line = r.top + static_cast<int>(std::lround(r.Height() * share));
            first.bottom = second.top = line;
        }
        splits_.push_back(Split{id, vertical, r, line});
    }

    // Divides `r` into `n` equal parts with a chain of cuts.
    void Even(const Rect& r, int n, bool vertical, std::vector<Rect>& out) {
        Rect rest = r;
        for (int i = 0; i < n - 1; ++i) {
            Rect a, b;
            Cut(rest, vertical, 1.0 / (n - i), a, b);
            out.push_back(a);
            rest = b;
        }
        if (n > 0) out.push_back(rest);
    }

private:
    const Ratios* overrides_;
    std::vector<Split>& splits_;
    int next_ = 0;
};

bool Landscape(const Rect& r) { return r.Width() >= r.Height(); }

// Dwindle: each window takes part of the remaining space, cutting along its longer side.
// `mirror` puts the window on the right side of vertical cuts.
void Dwindle(Builder& b, const Rect& area, int count, double ratio, bool mirror, std::vector<Rect>& out) {
    Rect rest = area;
    for (int i = 0; i < count - 1; ++i) {
        double share = (i == 0) ? ratio : 0.5;
        Rect first, second;
        if (Landscape(rest)) {
            if (mirror) {
                b.Cut(rest, true, 1.0 - share, first, second);
                out.push_back(second);
                rest = first;
            } else {
                b.Cut(rest, true, share, first, second);
                out.push_back(first);
                rest = second;
            }
        } else {
            b.Cut(rest, false, share, first, second);
            out.push_back(first);
            rest = second;
        }
    }
    out.push_back(rest);
}

// Fibonacci: the remaining space turns clockwise (left, top, right, bottom, ...).
void FibonacciSpiral(Builder& b, const Rect& area, int count, double ratio, std::vector<Rect>& out) {
    Rect rest = area;
    for (int i = 0; i < count - 1; ++i) {
        double share = (i == 0) ? ratio : 0.5;
        Rect first, second;
        switch (i % 4) {
            case 0:  // window on the left
                b.Cut(rest, true, share, first, second);
                out.push_back(first);
                rest = second;
                break;
            case 1:  // window on top
                b.Cut(rest, false, share, first, second);
                out.push_back(first);
                rest = second;
                break;
            case 2:  // window on the right
                b.Cut(rest, true, 1.0 - share, first, second);
                out.push_back(second);
                rest = first;
                break;
            default:  // window at the bottom
                b.Cut(rest, false, 1.0 - share, first, second);
                out.push_back(second);
                rest = first;
                break;
        }
    }
    out.push_back(rest);
}

void MasterStack(Builder& b, const Rect& area, int count, double ratio, int side, std::vector<Rect>& out) {
    // side: 0 = main on the left (top in portrait), 1 = right (bottom in portrait), 2 = top
    bool vertical = side == 2 ? false : Landscape(area);
    Rect first, second, main, stack;
    if (side == 1) {
        b.Cut(area, vertical, 1.0 - ratio, first, second);
        stack = first;
        main = second;
    } else {
        b.Cut(area, vertical, ratio, first, second);
        main = first;
        stack = second;
    }
    out.push_back(main);
    b.Even(stack, count - 1, !vertical, out);
}

// Main area in the center; the other windows alternate right and left, stacked on each side.
void CenteredMaster(Builder& b, const Rect& area, int count, double ratio, std::vector<Rect>& out) {
    bool vertical = Landscape(area);
    if (count == 2) {
        Rect main, side;
        b.Cut(area, vertical, ratio, main, side);
        out.push_back(main);
        out.push_back(side);
        return;
    }
    double sideShare = (1.0 - ratio) / 2.0;
    Rect left, rest, main, right;
    b.Cut(area, vertical, sideShare, left, rest);
    b.Cut(rest, vertical, ratio / (ratio + sideShare), main, right);
    int rightCount = count / 2;            // windows 1, 3, 5, ...
    int leftCount = (count - 1) - rightCount;  // windows 2, 4, 6, ...
    std::vector<Rect> rightTiles, leftTiles;
    b.Even(right, rightCount, !vertical, rightTiles);
    b.Even(left, leftCount, !vertical, leftTiles);
    out.push_back(main);
    size_t r = 0, l = 0;
    for (int i = 1; i < count; ++i) {
        if (i % 2 == 1) {
            out.push_back(rightTiles[r++]);
        } else {
            out.push_back(leftTiles[l++]);
        }
    }
}

// Minimum cost assignment of rows to columns (Hungarian algorithm, O(n^3)).
std::vector<int> Assign(const std::vector<std::vector<long long>>& cost) {
    const int n = static_cast<int>(cost.size());
    const long long inf = std::numeric_limits<long long>::max() / 4;
    std::vector<long long> u(n + 1), v(n + 1);
    std::vector<int> row(n + 1), way(n + 1);  // row[j] = row assigned to column j (1-based)
    for (int i = 1; i <= n; ++i) {
        row[0] = i;
        int j0 = 0;
        std::vector<long long> least(n + 1, inf);
        std::vector<char> used(n + 1, 0);
        do {
            used[j0] = 1;
            int i0 = row[j0], j1 = 0;
            long long delta = inf;
            for (int j = 1; j <= n; ++j) {
                if (used[j]) continue;
                long long c = cost[i0 - 1][j - 1] - u[i0] - v[j];
                if (c < least[j]) {
                    least[j] = c;
                    way[j] = j0;
                }
                if (least[j] < delta) {
                    delta = least[j];
                    j1 = j;
                }
            }
            for (int j = 0; j <= n; ++j) {
                if (used[j]) {
                    u[row[j]] += delta;
                    v[j] -= delta;
                } else {
                    least[j] -= delta;
                }
            }
            j0 = j1;
        } while (row[j0] != 0);
        do {
            int j1 = way[j0];
            row[j0] = row[j1];
            j0 = j1;
        } while (j0);
    }
    std::vector<int> result(n);
    for (int j = 1; j <= n; ++j) result[row[j] - 1] = j - 1;
    return result;
}

// Best placement of the windows within one computed layout.
Fit FitTiles(int kind, const Rect& area, const std::vector<Rect>& tiles, const std::vector<Size>& mins) {
    const int n = static_cast<int>(mins.size());
    Fit fit;
    fit.kind = kind;
    fit.slot.resize(n);
    bool ok = true;
    for (int i = 0; i < n; ++i) {
        fit.slot[i] = i;
        ok = ok && Overflow(tiles[i], mins[i]) == 0;
    }
    if (ok) return fit;
    // By priority: least overflow, smallest tile for the windows that do not fit in their own,
    // fewest windows moved, shortest moves.
    const double total = std::max(1.0, static_cast<double>(area.Width()) * area.Height());
    std::vector<std::vector<long long>> cost(n, std::vector<long long>(n));
    for (int i = 0; i < n; ++i) {
        bool misfit = Overflow(tiles[i], mins[i]) > 0;
        for (int s = 0; s < n; ++s) {
            long long c = Overflow(tiles[s], mins[i]) * 1000000000LL;
            if (misfit) {
                double share = static_cast<double>(tiles[s].Width()) * tiles[s].Height() / total;
                c += std::llround(share * 200) * 100000LL;
            }
            if (s != i) c += 100 + std::abs(s - i);
            cost[i][s] = c;
        }
    }
    fit.slot = Assign(cost);
    for (int i = 0; i < n; ++i) fit.overflow += Overflow(tiles[fit.slot[i]], mins[i]);
    return fit;
}

// Layouts to try when one cannot hold the windows, most similar first.
const int kAlternatives[KindCount][KindCount - 1] = {
    /* Spiral      */ {Fibonacci, SpiralRight, Master, MasterRight, Centered, MasterTop, Grid, Columns, Rows},
    /* Master      */ {Spiral, Fibonacci, MasterRight, SpiralRight, Centered, MasterTop, Grid, Columns, Rows},
    /* Columns     */ {Centered, Master, MasterRight, Spiral, SpiralRight, Fibonacci, Grid, MasterTop, Rows},
    /* Rows        */ {MasterTop, Grid, Master, MasterRight, Spiral, SpiralRight, Fibonacci, Centered, Columns},
    /* Grid        */ {MasterTop, Master, MasterRight, Spiral, SpiralRight, Fibonacci, Centered, Columns, Rows},
    /* SpiralRight */ {MasterRight, Spiral, Fibonacci, Master, Centered, MasterTop, Grid, Columns, Rows},
    /* MasterRight */ {SpiralRight, Master, Spiral, Fibonacci, Centered, MasterTop, Grid, Columns, Rows},
    /* Centered    */ {Master, MasterRight, Spiral, SpiralRight, Fibonacci, Columns, MasterTop, Grid, Rows},
    /* MasterTop   */ {Grid, Rows, Master, MasterRight, Spiral, SpiralRight, Fibonacci, Centered, Columns},
    /* Fibonacci   */ {Spiral, SpiralRight, Master, MasterRight, Centered, MasterTop, Grid, Columns, Rows},
};

void GridLayout(Builder& b, const Rect& area, int count, std::vector<Rect>& out) {
    int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
    int rows = (count + cols - 1) / cols;
    if (!Landscape(area)) {  // portrait: more rows than columns
        std::swap(cols, rows);
        rows = (count + cols - 1) / cols;
    }
    std::vector<Rect> rowRects;
    b.Even(area, rows, false, rowRects);
    int placed = 0;
    for (int r = 0; r < rows; ++r) {
        int inRow = (r == rows - 1) ? count - placed : cols;
        b.Even(rowRects[r], inRow, true, out);
        placed += inRow;
    }
}

}  // namespace

bool UsesRatio(int kind) { return kind != Columns && kind != Rows && kind != Grid; }

int Overflow(const Rect& tile, const Size& min) {
    const int slack = 2;  // rounding of display scaling
    int w = min.w - tile.Width(), h = min.h - tile.Height();
    return (w > slack ? w : 0) + (h > slack ? h : 0);
}

Fit FitWindows(int kind, const Rect& area, const std::vector<Size>& mins, double ratio, int gap,
               const std::function<const Ratios*(int)>& overrides) {
    if (kind < 0 || kind >= KindCount) kind = Spiral;
    // A window larger than the whole screen cannot fit anywhere: ask for as much as there is.
    std::vector<Size> need = mins;
    for (Size& m : need) {
        m.w = std::min(m.w, area.Width());
        m.h = std::min(m.h, area.Height());
    }
    auto attempt = [&](int k) {
        Result r = Compute(k, area, static_cast<int>(need.size()), ratio, gap, overrides ? overrides(k) : nullptr);
        if (r.tiles.size() != need.size()) {  // no usable area
            Fit f;
            f.kind = k;
            for (size_t i = 0; i < need.size(); ++i) f.slot.push_back(static_cast<int>(i));
            return f;
        }
        return FitTiles(k, area, r.tiles, need);
    };
    Fit best = attempt(kind);
    for (int k : kAlternatives[kind]) {
        if (best.overflow == 0) break;
        Fit f = attempt(k);
        if (f.overflow < best.overflow) best = f;
    }
    return best;
}

Result Compute(int kind, const Rect& area, int count, double ratio, int gap, const Ratios* overrides) {
    Result res;
    if (count <= 0 || area.Width() <= 0 || area.Height() <= 0) return res;
    ratio = std::max(0.1, std::min(0.9, ratio));
    if (gap < 0) gap = 0;
    // Expand the area by half a gap on every side, compute gapless tiles and shrink each tile
    // by half a gap: inner edges end up exactly `gap` apart, outer edges stay on `area`.
    int a = gap / 2, b = gap - a;
    res.gapBefore = a;
    res.gapAfter = b;
    Rect expanded{area.left - a, area.top - a, area.right + b, area.bottom + b};
    res.tiles.reserve(count);
    Builder builder(overrides, res.splits);
    if (count == 1) {
        res.tiles.push_back(expanded);
    } else {
        switch (kind) {
            case Master: MasterStack(builder, expanded, count, ratio, 0, res.tiles); break;
            case MasterRight: MasterStack(builder, expanded, count, ratio, 1, res.tiles); break;
            case MasterTop: MasterStack(builder, expanded, count, ratio, 2, res.tiles); break;
            case Centered: CenteredMaster(builder, expanded, count, ratio, res.tiles); break;
            case Columns: builder.Even(expanded, count, true, res.tiles); break;
            case Rows: builder.Even(expanded, count, false, res.tiles); break;
            case Grid: GridLayout(builder, expanded, count, res.tiles); break;
            case SpiralRight: Dwindle(builder, expanded, count, ratio, true, res.tiles); break;
            case Fibonacci: FibonacciSpiral(builder, expanded, count, ratio, res.tiles); break;
            case Spiral:
            default: Dwindle(builder, expanded, count, ratio, false, res.tiles); break;
        }
    }
    for (Rect& t : res.tiles) {
        t.left += a;
        t.top += a;
        t.right -= b;
        t.bottom -= b;
        if (t.right <= t.left) t.right = t.left + 1;
        if (t.bottom <= t.top) t.bottom = t.top + 1;
    }
    return res;
}

}  // namespace layout
