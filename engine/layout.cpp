#include "layout.h"

#include <cmath>

namespace layout {
namespace {

// Splits [start, end) into `n` integer segments whose sizes differ by at most one pixel.
int SegmentEdge(int start, int end, int n, int i) {
    long long span = static_cast<long long>(end) - start;
    return start + static_cast<int>(span * i / n);
}

void SplitEvenly(const Rect& r, int n, bool vertical, std::vector<Rect>& out) {
    for (int i = 0; i < n; ++i) {
        Rect t = r;
        if (vertical) {  // side by side
            t.left = SegmentEdge(r.left, r.right, n, i);
            t.right = SegmentEdge(r.left, r.right, n, i + 1);
        } else {  // stacked top to bottom
            t.top = SegmentEdge(r.top, r.bottom, n, i);
            t.bottom = SegmentEdge(r.top, r.bottom, n, i + 1);
        }
        out.push_back(t);
    }
}

void ComputeRaw(int kind, const Rect& area, int count, double ratio, std::vector<Rect>& out) {
    if (count == 1) {
        out.push_back(area);
        return;
    }
    switch (kind) {
        case Master: {
            bool landscape = area.Width() >= area.Height();
            Rect main = area, stack = area;
            if (landscape) {
                main.right = stack.left = area.left + static_cast<int>(std::lround(area.Width() * ratio));
            } else {
                main.bottom = stack.top = area.top + static_cast<int>(std::lround(area.Height() * ratio));
            }
            out.push_back(main);
            SplitEvenly(stack, count - 1, !landscape, out);
            break;
        }
        case Columns:
            SplitEvenly(area, count, true, out);
            break;
        case Rows:
            SplitEvenly(area, count, false, out);
            break;
        case Grid: {
            int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
            int rows = (count + cols - 1) / cols;
            if (area.Height() > area.Width()) {  // portrait: prefer more rows than columns
                int tmp = cols;
                cols = rows;
                rows = tmp;
                // Recompute rows so that every row is used.
                rows = (count + cols - 1) / cols;
            }
            int placed = 0;
            for (int r = 0; r < rows; ++r) {
                Rect row = area;
                row.top = SegmentEdge(area.top, area.bottom, rows, r);
                row.bottom = SegmentEdge(area.top, area.bottom, rows, r + 1);
                int inRow = (r == rows - 1) ? count - placed : cols;
                SplitEvenly(row, inRow, true, out);
                placed += inRow;
            }
            break;
        }
        case Spiral:
        default: {
            Rect rest = area;
            for (int i = 0; i < count - 1; ++i) {
                double share = (i == 0) ? ratio : 0.5;
                Rect a = rest;
                if (rest.Width() >= rest.Height()) {
                    a.right = rest.left + static_cast<int>(std::lround(rest.Width() * share));
                    rest.left = a.right;
                } else {
                    a.bottom = rest.top + static_cast<int>(std::lround(rest.Height() * share));
                    rest.top = a.bottom;
                }
                out.push_back(a);
            }
            out.push_back(rest);
            break;
        }
    }
}

}  // namespace

std::vector<Rect> Compute(int kind, const Rect& area, int count, double ratio, int gap) {
    std::vector<Rect> out;
    if (count <= 0 || area.Width() <= 0 || area.Height() <= 0) return out;
    if (ratio < 0.1) ratio = 0.1;
    if (ratio > 0.9) ratio = 0.9;
    if (gap < 0) gap = 0;
    // Expand the area by half a gap on every side, compute gapless tiles and shrink each tile
    // by half a gap: inner edges end up exactly `gap` apart, outer edges stay on `area`.
    int a = gap / 2, b = gap - a;
    Rect expanded{area.left - a, area.top - a, area.right + b, area.bottom + b};
    out.reserve(count);
    ComputeRaw(kind, expanded, count, ratio, out);
    for (Rect& t : out) {
        t.left += a;
        t.top += a;
        t.right -= b;
        t.bottom -= b;
        if (t.right <= t.left) t.right = t.left + 1;
        if (t.bottom <= t.top) t.bottom = t.top + 1;
    }
    return out;
}

}  // namespace layout
