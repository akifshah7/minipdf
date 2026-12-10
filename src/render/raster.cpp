#include "render/raster.h"

#include <algorithm>
#include <climits>
#include <cmath>

namespace minipdf {

namespace {
// A pixel row is cut into at least this many bands of equal height.
const int kSubScanlines = 8;
// A row with more edge ends than this in it is cut into the equal bands
// only: detail that fine is far below what a pixel shows, and every cut
// costs a walk over the row's edges.
const size_t kMaxCuts = 64;
const double kMaxCoord = 1e7;  // keeps pixel coordinates inside int range
}  // namespace

void Rasterizer::clear() {
    edges_.clear();
    shapeRules_.clear();
    open_ = false;
    banded_ = false;
}

void Rasterizer::setBand(double y0, double y1) {
    banded_ = true;
    bandY0_ = y0;
    bandY1_ = y1;
}

void Rasterizer::moveTo(double x, double y) {
    closePath();
    startX_ = curX_ = x;
    startY_ = curY_ = y;
    open_ = true;
}

void Rasterizer::lineTo(double x, double y) {
    if (!open_) {
        moveTo(x, y);
        return;
    }
    addEdge(curX_, curY_, x, y);
    curX_ = x;
    curY_ = y;
}

void Rasterizer::closePath() {
    if (open_) addEdge(curX_, curY_, startX_, startY_);
    open_ = false;
}

void Rasterizer::nextShape(bool evenOdd) {
    closePath();
    shapeRules_.push_back(evenOdd ? 1 : 0);
}

void Rasterizer::addPolygon(const Point* points, int count) {
    if (count < 3) return;
    moveTo(points[0].x, points[0].y);
    for (int i = 1; i < count; ++i) lineTo(points[i].x, points[i].y);
    closePath();
}

void Rasterizer::addEdge(double xa, double ya, double xb, double yb) {
    if (!(std::fabs(xa) < kMaxCoord && std::fabs(ya) < kMaxCoord && std::fabs(xb) < kMaxCoord &&
          std::fabs(yb) < kMaxCoord)) {
        return;  // also drops NaN
    }
    if (banded_ && (std::max(ya, yb) <= bandY0_ || std::min(ya, yb) >= bandY1_)) return;
    if (edges_.empty()) {
        minX_ = maxX_ = xa;
        minY_ = maxY_ = ya;
    }
    minX_ = std::min({minX_, xa, xb});
    maxX_ = std::max({maxX_, xa, xb});
    minY_ = std::min({minY_, ya, yb});
    maxY_ = std::max({maxY_, ya, yb});
    if (ya == yb) return;  // a horizontal edge crosses no scanline
    const int shape = shapeRules_.empty() ? 0 : static_cast<int>(shapeRules_.size()) - 1;
    Edge e;
    if (ya < yb) {
        e = {xa, ya, xb, yb, 0, 1, shape};
    } else {
        e = {xb, yb, xa, ya, 0, -1, shape};
    }
    e.slope = (e.x1 - e.x0) / (e.y1 - e.y0);
    edges_.push_back(e);
}

void Rasterizer::bounds(int& x0, int& y0, int& x1, int& y1) const {
    if (edges_.empty()) {
        x0 = y0 = x1 = y1 = 0;
        return;
    }
    x0 = static_cast<int>(std::floor(minX_));
    y0 = static_cast<int>(std::floor(minY_));
    x1 = static_cast<int>(std::ceil(maxX_));
    y1 = static_cast<int>(std::ceil(maxY_));
}

void Rasterizer::begin(int x0, int y0, int x1, int y1, bool evenOdd) {
    closePath();
    int bx0, by0, bx1, by1;
    bounds(bx0, by0, bx1, by1);
    clipX0_ = std::max(x0, bx0);
    clipX1_ = std::max(clipX0_, std::min(x1, bx1));
    row_ = std::max(y0, by0);
    rowEnd_ = std::min(y1, by1);
    evenOdd_ = shapeRules_.empty() ? evenOdd : shapeRules_[0] != 0;
    windings_.assign(shapeRules_.size(), 0);
    next_ = 0;
    active_.clear();
    std::sort(edges_.begin(), edges_.end(), [](const Edge& a, const Edge& b) { return a.y0 < b.y0; });

    const size_t width = static_cast<size_t>(clipX1_ - clipX0_);
    area_.assign(width + 2, 0.0f);
    delta_.assign(width + 2, 0.0f);
    coverage_.assign(width + 1, 0);
    if (width == 0) rowEnd_ = row_;
}

void Rasterizer::addSpan(double xa, double xb, float weight, int& lo, int& hi) {
    xa = std::max(xa, static_cast<double>(clipX0_)) - clipX0_;
    xb = std::min(xb, static_cast<double>(clipX1_)) - clipX0_;
    if (!(xb > xa)) return;
    const int ia = static_cast<int>(xa);
    const int ib = static_cast<int>(xb);
    if (ia == ib) {
        area_[ia] += static_cast<float>(xb - xa) * weight;
    } else {
        // Partly covered pixels at both ends; the full ones in between are
        // recorded as a start and a stop and summed when the row is finished.
        area_[ia] += static_cast<float>(ia + 1 - xa) * weight;
        delta_[ia + 1] += weight;
        delta_[ib] -= weight;
        area_[ib] += static_cast<float>(xb - ib) * weight;
    }
    lo = std::min(lo, ia);
    hi = std::max(hi, ib);
}

// One band of several shapes: each has its own winding number along the
// line, and a stretch is covered from where the line enters the first of
// them to where it has left them all.
//
// Many shapes together have many edges in a row, and sorting their
// crossings anew for every band is what such a sweep would spend its time
// on. The edges are therefore kept in the order they were crossed in at the
// band before: from one band to the next few of them change places, and
// putting those right takes a few steps. Where it would take many (a row in
// which hundreds of edges start), the crossings are sorted outright.
void Rasterizer::sweepShapes(double sy, float weight, int& lo, int& hi) {
    crossings_.clear();
    size_t kept = 0;
    for (const size_t index : active_) {
        const Edge& e = edges_[index];
        if (e.y1 <= sy) continue;
        active_[kept++] = index;
        crossings_.push_back({e.x0 + (sy - e.y0) * e.slope, e.dir, static_cast<int>(index)});
    }
    active_.resize(kept);
    if (kept < 2) return;

    const size_t budget = 4 * kept + 64;
    size_t moves = 0;
    bool sorted = true;
    for (size_t i = 1; i < kept && sorted; ++i) {
        const Crossing c = crossings_[i];
        size_t j = i;
        for (; j > 0 && crossings_[j - 1].x > c.x; --j) {
            crossings_[j] = crossings_[j - 1];
            if (++moves > budget) {
                sorted = false;
                --j;
                break;
            }
        }
        crossings_[j] = c;
    }
    if (!sorted) {
        std::sort(crossings_.begin(), crossings_.end(), [](const Crossing& a, const Crossing& b) { return a.x < b.x; });
    }
    for (size_t i = 0; i < kept; ++i) active_[i] = static_cast<size_t>(crossings_[i].edge);

    int covering = 0;
    double start = 0;
    for (const Crossing& c : crossings_) {
        const size_t shape = static_cast<size_t>(edges_[static_cast<size_t>(c.edge)].shape);
        int& winding = windings_[shape];
        const bool evenOdd = shapeRules_[shape] != 0;
        const bool was = evenOdd ? (winding & 1) != 0 : winding != 0;
        winding += c.dir;
        const bool now = evenOdd ? (winding & 1) != 0 : winding != 0;
        if (was == now) continue;
        if (now) {
            if (covering++ == 0) start = c.x;
        } else if (--covering == 0) {
            addSpan(start, c.x, weight, lo, hi);
        }
    }
    // An edge that was refused (a point that is no number) leaves its shape
    // open: nothing of that is carried to the next band.
    for (const Crossing& c : crossings_) windings_[static_cast<size_t>(edges_[static_cast<size_t>(c.edge)].shape)] = 0;
}

bool Rasterizer::nextRow(int& outY, int& outX, const uint8_t*& outCoverage, int& outN) {
    const int width = clipX1_ - clipX0_;
    while (row_ < rowEnd_) {
        if (active_.empty()) {
            if (next_ >= edges_.size()) return false;
            // Nothing crosses the rows before the next edge starts.
            row_ = std::max(row_, static_cast<int>(std::floor(edges_[next_].y0)));
            if (row_ >= rowEnd_) return false;
        }

        const int y = row_++;
        int lo = INT_MAX, hi = INT_MIN;

        // Where the bands end: at the ends of the edges that are in the row
        // (those already crossing it and those that start in it), and at
        // every eighth. A level edge has no entry of its own: it starts and
        // ends where the edges before and after it do.
        cuts_.clear();
        const double rowEnd = y + 1.0;
        auto cutAt = [&](double v) {
            if (v > y && v < rowEnd) cuts_.push_back(v);
        };
        for (size_t i : active_) cutAt(edges_[i].y1);
        for (size_t k = next_; k < edges_.size() && edges_[k].y0 < rowEnd; ++k) {
            cutAt(edges_[k].y0);
            cutAt(edges_[k].y1);
        }
        std::sort(cuts_.begin(), cuts_.end());
        cuts_.erase(std::unique(cuts_.begin(), cuts_.end()), cuts_.end());
        if (cuts_.size() > kMaxCuts) cuts_.clear();
        const size_t ends = cuts_.size();
        for (int s = 1; s < kSubScanlines; ++s) cuts_.push_back(y + static_cast<double>(s) / kSubScanlines);
        cuts_.push_back(rowEnd);
        std::inplace_merge(cuts_.begin(), cuts_.begin() + static_cast<std::ptrdiff_t>(ends), cuts_.end());

        double from = y;
        for (const double to : cuts_) {
            // A band too thin to matter is left to the one after it.
            if (to - from < 1e-6 && to < rowEnd) continue;
            const double sy = (from + to) / 2;
            const float weight = static_cast<float>(to - from);
            from = to;
            while (next_ < edges_.size() && edges_[next_].y0 <= sy) active_.push_back(next_++);
            if (shapeRules_.size() > 1) {
                sweepShapes(sy, weight, lo, hi);
                continue;
            }

            crossings_.clear();
            for (size_t i = 0; i < active_.size();) {
                const Edge& e = edges_[active_[i]];
                if (e.y1 <= sy) {
                    active_[i] = active_.back();
                    active_.pop_back();
                    continue;
                }
                crossings_.push_back({e.x0 + (sy - e.y0) * e.slope, e.dir, 0});
                ++i;
            }
            if (crossings_.size() < 2) continue;
            std::sort(crossings_.begin(), crossings_.end(),
                      [](const Crossing& a, const Crossing& b) { return a.x < b.x; });

            double start = 0;
            int winding = 0;
            for (const Crossing& c : crossings_) {
                const bool was = evenOdd_ ? (winding & 1) != 0 : winding != 0;
                winding += c.dir;
                const bool now = evenOdd_ ? (winding & 1) != 0 : winding != 0;
                if (!was && now) start = c.x;
                else if (was && !now) addSpan(start, c.x, weight, lo, hi);
            }
        }
        if (lo > hi) continue;

        float running = 0;
        for (int i = lo; i <= hi; ++i) {
            running += delta_[i];
            const float v = running + area_[i];
            delta_[i] = 0;
            area_[i] = 0;
            if (i < width) coverage_[i] = static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
        hi = std::min(hi, width - 1);
        outY = y;
        outX = clipX0_ + lo;
        outCoverage = coverage_.data() + lo;
        outN = hi - lo + 1;
        return true;
    }
    return false;
}

}  // namespace minipdf
