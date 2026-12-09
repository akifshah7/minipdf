#include "render/flatten.h"

#include <algorithm>
#include <cmath>

#include "render/raster.h"
#include "render/stroke.h"

namespace minipdf {

namespace {
const double kFlatness = 0.05;  // pixels
const int kMaxPieces = 128;     // of one curve

// How many pieces of equal parameter keep a curve within kFlatness of its
// chords, when n pieces are nowhere further from it than bend / n^2.
int piecesFor(double bend) {
    if (bend < kFlatness * kMaxPieces * kMaxPieces) return std::max(1, static_cast<int>(std::ceil(std::sqrt(bend / kFlatness))));
    return std::isfinite(bend) ? kMaxPieces : 1;
}
}  // namespace

std::vector<std::vector<Point>> flatten(const font::Outline& outline, const Matrix& m, std::vector<char>* closed) {
    using Op = font::Outline::Op;
    std::vector<std::vector<Point>> contours;
    size_t next = 0;
    Point current;
    auto take = [&]() { return m.apply(outline.points[next++]); };
    for (const Op op : outline.ops) {
        const size_t needs = op == Op::Cubic ? 3 : op == Op::Quad ? 2 : op == Op::Close ? 0 : 1;
        if (outline.points.size() - next < needs) break;
        if (op == Op::Move || contours.empty()) {
            contours.emplace_back();
            if (closed) closed->push_back(0);
        }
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
                const int pieces = piecesFor(bend / 4);
                for (int i = 1; i < pieces; ++i) {
                    const double t = static_cast<double>(i) / pieces, u = 1 - t;
                    contour.push_back({u * u * from.x + 2 * u * t * control.x + t * t * to.x,
                                       u * u * from.y + 2 * u * t * control.y + t * t * to.y});
                }
                contour.push_back(to);
                current = to;
                break;
            }
            case Op::Cubic: {
                const Point from = contour.empty() ? Point{} : current, c1 = take(), c2 = take(), to = take();
                // The same bound for a cubic curve: 3/4 of the larger of
                // |from - 2 c1 + c2| and |c1 - 2 c2 + to|, over n^2.
                const double bend = std::max(std::hypot(from.x - 2 * c1.x + c2.x, from.y - 2 * c1.y + c2.y),
                                             std::hypot(c1.x - 2 * c2.x + to.x, c1.y - 2 * c2.y + to.y));
                const int pieces = piecesFor(0.75 * bend);
                for (int i = 1; i < pieces; ++i) {
                    const double t = static_cast<double>(i) / pieces, u = 1 - t;
                    const double w0 = u * u * u, w1 = 3 * u * u * t, w2 = 3 * u * t * t, w3 = t * t * t;
                    contour.push_back({w0 * from.x + w1 * c1.x + w2 * c2.x + w3 * to.x,
                                       w0 * from.y + w1 * c1.y + w2 * c2.y + w3 * to.y});
                }
                contour.push_back(to);
                current = to;
                break;
            }
            case Op::Close:
                if (closed) closed->back() = 1;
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
