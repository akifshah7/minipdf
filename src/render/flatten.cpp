#include "render/flatten.h"

#include <algorithm>
#include <cmath>

#include "render/raster.h"
#include "render/stroke.h"

namespace minipdf {

namespace {
const double kFlatness = 0.05;  // pixels
const int kMaxPieces = 128;     // of one curve
}  // namespace

std::vector<std::vector<Point>> flatten(const font::Outline& outline, const Matrix& m) {
    using Op = font::Outline::Op;
    std::vector<std::vector<Point>> contours;
    size_t next = 0;
    Point current;
    auto take = [&]() { return m.apply(outline.points[next++]); };
    for (const Op op : outline.ops) {
        const size_t needs = op == Op::Quad ? 2 : op == Op::Close ? 0 : 1;
        if (outline.points.size() - next < needs) break;
        if (op == Op::Move || contours.empty()) contours.emplace_back();
        std::vector<Point>& contour = contours.back();
        switch (op) {
            case Op::Move:
            case Op::Line:
                current = take();
                contour.push_back(current);
                break;
            case Op::Quad: {
                const Point from = contour.empty() ? Point{} : current, control = take(), to = take();
                // A curve cut into n pieces of equal parameter is nowhere
                // further from its chords than |from - 2 control + to| / (4 n^2).
                const double bend = std::hypot(from.x - 2 * control.x + to.x, from.y - 2 * control.y + to.y);
                int pieces = 1;
                if (bend < 4 * kFlatness * kMaxPieces * kMaxPieces) {
                    pieces = std::max(1, static_cast<int>(std::ceil(std::sqrt(bend / (4 * kFlatness)))));
                } else if (std::isfinite(bend)) {
                    pieces = kMaxPieces;
                }
                for (int i = 1; i < pieces; ++i) {
                    const double t = static_cast<double>(i) / pieces, u = 1 - t;
                    contour.push_back({u * u * from.x + 2 * u * t * control.x + t * t * to.x,
                                       u * u * from.y + 2 * u * t * control.y + t * t * to.y});
                }
                contour.push_back(to);
                current = to;
                break;
            }
            case Op::Close:
                break;
        }
    }
    return contours;
}

void fillOutline(Rasterizer& r, const font::Outline& outline, const Matrix& m) {
    for (const std::vector<Point>& contour : flatten(outline, m)) {
        r.addPolygon(contour.data(), static_cast<int>(contour.size()));
    }
}

void strokeOutline(Rasterizer& r, const font::Outline& outline, const Matrix& m, double width) {
    if (!(width > 0) || !std::isfinite(width)) return;
    for (const std::vector<Point>& contour : flatten(outline, m)) {
        bool sound = true;
        for (const Point& p : contour) sound = sound && std::isfinite(p.x) && std::isfinite(p.y);
        if (sound) strokeLine(r, contour, true, width / 2, Join::Miter);
    }
}

}  // namespace minipdf
