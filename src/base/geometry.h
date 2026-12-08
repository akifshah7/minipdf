#pragma once

namespace minipdf {

struct Point {
    double x = 0, y = 0;
};

struct Rect {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    double width() const { return x1 - x0; }
    double height() const { return y1 - y0; }
};

// A PDF matrix [a b c d e f]: x' = a*x + c*y + e, y' = b*x + d*y + f.
struct Matrix {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;

    static Matrix translate(double tx, double ty) { return {1, 0, 0, 1, tx, ty}; }
    static Matrix scale(double sx, double sy) { return {sx, 0, 0, sy, 0, 0}; }

    // The transform that applies this matrix first and `m` second.
    Matrix then(const Matrix& m) const {
        return {a * m.a + b * m.c,       a * m.b + b * m.d,
                c * m.a + d * m.c,       c * m.b + d * m.d,
                e * m.a + f * m.c + m.e, e * m.b + f * m.d + m.f};
    }

    Point apply(Point p) const { return {a * p.x + c * p.y + e, b * p.x + d * p.y + f}; }
};

}  // namespace minipdf
