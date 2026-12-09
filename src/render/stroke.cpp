#include "render/stroke.h"

#include <algorithm>
#include <cmath>

#include "render/raster.h"

namespace minipdf {

namespace {

const double kPi = 3.14159265358979323846;

double distance(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Adds a polygon so that every piece of a stroke winds the same way; pieces
// that wound in opposite directions would cancel where they overlap.
void addOriented(Rasterizer& r, Point* points, int n) {
    double area = 0;
    for (int i = 0; i < n; ++i) {
        const Point& a = points[i];
        const Point& b = points[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
    }
    if (area > 0) std::reverse(points, points + n);
    r.addPolygon(points, n);
}

void addDisc(Rasterizer& r, Point centre, double radius) {
    Point points[96];
    const int n = std::clamp(static_cast<int>(std::ceil(std::sqrt(radius) * 10)), 8, 96);
    for (int i = 0; i < n; ++i) {
        const double angle = 2 * kPi * i / n;
        points[i] = {centre.x + radius * std::cos(angle), centre.y + radius * std::sin(angle)};
    }
    addOriented(r, points, n);
}

}  // namespace

// A rectangle per piece, and at each corner what fills the gap on the
// outside of the bend: for a round pen a disc at each end and sharp corner
// and a small wedge at each gentle bend, for mitred corners the wedge drawn
// out to a point. The pieces overlap freely; the rasterizer fills their union.
void strokeLine(Rasterizer& r, const std::vector<Point>& points, bool closed, double radius, Join join,
                double miterLimit) {
    std::vector<Point> q;
    q.reserve(points.size());
    for (const Point& p : points) {
        if (q.empty() || distance(q.back(), p) > 1e-4) q.push_back(p);
    }
    if (closed && q.size() > 1 && distance(q.front(), q.back()) <= 1e-4) q.pop_back();
    const int n = static_cast<int>(q.size());
    if (n == 0) return;
    if (n == 1) {
        if (join == Join::Round) addDisc(r, q[0], radius);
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
        addOriented(r, quad, 4);
    }

    for (int i = 0; i < n; ++i) {
        if (!closed && (i == 0 || i == n - 1)) {
            if (join == Join::Round) addDisc(r, q[i], radius);
            continue;
        }
        const Point before = dir[(i - 1 + segments) % segments];
        const Point after = dir[i % segments];
        const double dot = before.x * after.x + before.y * after.y;
        const double cross = before.x * after.y - before.y * after.x;
        if (join == Join::Round && dot < 0.85) {
            addDisc(r, q[i], radius);
            continue;
        }
        if (std::fabs(cross) < 1e-9) continue;
        const double side = (cross > 0 ? -1.0 : 1.0) * radius;  // the outside of the bend
        const Point a{q[i].x - before.y * side, q[i].y + before.x * side};
        const Point b{q[i].x - after.y * side, q[i].y + after.x * side};
        // The point of a mitred corner is 1 / sin(angle / 2) line widths
        // long, which in terms of the two directions is sqrt(2 / (1 + dot)).
        if (join == Join::Miter && 2 <= miterLimit * miterLimit * (1 + dot)) {
            const double reach = side / (1 + dot);
            Point kite[4] = {q[i], a, {q[i].x - (before.y + after.y) * reach, q[i].y + (before.x + after.x) * reach}, b};
            addOriented(r, kite, 4);
        } else {
            Point wedge[3] = {q[i], a, b};
            addOriented(r, wedge, 3);
        }
    }
}

}  // namespace minipdf
