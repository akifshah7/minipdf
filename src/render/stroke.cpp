#include "render/stroke.h"

#include <algorithm>
#include <cmath>

#include "render/raster.h"

namespace minipdf {

namespace {

const double kPi = 3.14159265358979323846;

double distance(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }

void addDisc(const StrokePiece& piece, Point centre, double radius) {
    Point points[96];
    const int n = std::clamp(static_cast<int>(std::ceil(std::sqrt(radius) * 10)), 8, 96);
    for (int i = 0; i < n; ++i) {
        const double angle = 2 * kPi * i / n;
        points[i] = {centre.x + radius * std::cos(angle), centre.y + radius * std::sin(angle)};
    }
    piece(points, n);
}

}  // namespace

void addStrokePiece(Rasterizer& r, Point* points, int n) {
    double area = 0;
    for (int i = 0; i < n; ++i) {
        const Point& a = points[i];
        const Point& b = points[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
    }
    if (area > 0) std::reverse(points, points + n);
    r.addPolygon(points, n);
}

namespace {

// A rectangle per piece of the line, and at each corner what fills the gap
// on the outside of the bend. With `roundPen`, a disc at each end and sharp
// corner and a small wedge at each gentle bend. Otherwise by the kind of
// corner: the wedge between the ends of the two outer edges for a bevel,
// that wedge drawn out to a point for a mitre, and a slice of a disc, its
// arc cut into straight pieces to within a twentieth of a pixel, for a
// round one. The pieces overlap freely; the rasterizer fills their union.
void strokePieces(const StrokePiece& piece, const std::vector<Point>& points, bool closed, double radius, Join join,
                  double miterLimit, bool roundPen) {
    std::vector<Point> q;
    q.reserve(points.size());
    for (const Point& p : points) {
        if (q.empty() || distance(q.back(), p) > 1e-4) q.push_back(p);
    }
    if (closed && q.size() > 1 && distance(q.front(), q.back()) <= 1e-4) q.pop_back();
    const int n = static_cast<int>(q.size());
    if (n == 0) return;
    if (n == 1) {
        if (roundPen) addDisc(piece, q[0], radius);
        return;
    }
    if (n < 3) closed = false;

    const int segments = closed ? n : n - 1;
    std::vector<Point> dir(static_cast<size_t>(segments));
    for (int i = 0; i < segments; ++i) {
        const Point a = q[i], b = q[(i + 1) % n];
        const double length = distance(a, b);
        dir[i] = {(b.x - a.x) / length, (b.y - a.y) / length};
        const Point normal{-dir[i].y * radius, dir[i].x * radius};
        Point quad[4] = {{a.x + normal.x, a.y + normal.y},
                         {b.x + normal.x, b.y + normal.y},
                         {b.x - normal.x, b.y - normal.y},
                         {a.x - normal.x, a.y - normal.y}};
        piece(quad, 4);
    }

    // The widest step along an arc that stays within a twentieth of a pixel
    // of it, and no wider than an eighth of a turn.
    const double arcStep = std::min(kPi / 4, std::sqrt(0.4 / std::max(radius, 0.4)));
    std::vector<Point> slice;
    for (int i = 0; i < n; ++i) {
        if (!closed && (i == 0 || i == n - 1)) {
            if (roundPen) addDisc(piece, q[i], radius);
            continue;
        }
        const Point before = dir[(i - 1 + segments) % segments];
        const Point after = dir[i % segments];
        const double dot = before.x * after.x + before.y * after.y;
        const double cross = before.x * after.y - before.y * after.x;
        if (roundPen && dot < 0.85) {
            addDisc(piece, q[i], radius);
            continue;
        }
        const bool round = join == Join::Round && !roundPen;
        // Straight on needs nothing. Straight back is a corner with its
        // two outer edges opposite each other: half a disc if it is round,
        // nothing if it is cut off.
        if (std::fabs(cross) < 1e-9 && !(round && dot < 0)) continue;
        const double side = (cross > 0 ? -1.0 : 1.0) * radius;  // the outside of the bend
        const Point a{q[i].x - before.y * side, q[i].y + before.x * side};
        const Point b{q[i].x - after.y * side, q[i].y + after.x * side};
        if (round) {
            // From a around to b, turning the way the line turns.
            const double turn = std::atan2(std::fabs(cross), dot);
            const int steps = static_cast<int>(std::clamp(std::ceil(turn / arcStep), 1.0, 512.0));
            const double each = (cross > 0 ? 1.0 : -1.0) * turn / steps;
            slice.clear();
            slice.push_back(q[i]);
            slice.push_back(a);
            for (int k = 1; k < steps; ++k) {
                const double c = std::cos(each * k), s = std::sin(each * k);
                const double x = a.x - q[i].x, y = a.y - q[i].y;
                slice.push_back({q[i].x + x * c - y * s, q[i].y + x * s + y * c});
            }
            slice.push_back(b);
            piece(slice.data(), static_cast<int>(slice.size()));
            continue;
        }
        // The point of a mitred corner is 1 / sin(angle / 2) line widths
        // long, which in terms of the two directions is sqrt(2 / (1 + dot)).
        if (join == Join::Miter && !roundPen && 2 <= miterLimit * miterLimit * (1 + dot)) {
            const double reach = side / (1 + dot);
            Point kite[4] = {q[i], a, {q[i].x - (before.y + after.y) * reach, q[i].y + (before.x + after.x) * reach}, b};
            piece(kite, 4);
        } else {
            Point wedge[3] = {q[i], a, b};
            piece(wedge, 3);
        }
    }
}

}  // namespace

void strokeLine(Rasterizer& r, const std::vector<Point>& points, bool closed, double radius, Join join,
                double miterLimit) {
    strokePieces([&r](Point* piece, int count) { addStrokePiece(r, piece, count); }, points, closed, radius, join,
                 miterLimit, false);
}

void strokeLine(const StrokePiece& piece, const std::vector<Point>& points, bool closed, double radius, Join join,
                double miterLimit) {
    strokePieces(piece, points, closed, radius, join, miterLimit, false);
}

void strokeWithRoundPen(Rasterizer& r, const std::vector<Point>& points, bool closed, double radius) {
    strokePieces([&r](Point* piece, int count) { addStrokePiece(r, piece, count); }, points, closed, radius, Join::Round,
                 10, true);
}

}  // namespace minipdf
