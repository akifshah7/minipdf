#pragma once

#include <cstdint>
#include <vector>

#include "base/geometry.h"

namespace minipdf::font {

// The shape of a glyph as a font program gives it: closed contours of
// straight pieces and quadratic curves, in the font's own units with y up
// and the origin at the left end of the baseline. Where contours overlap or
// lie inside each other, the non-zero winding rule says what is inside.
//
// A path that a page fills is kept the same way, in page units, with the
// cubic curves that PDF paths are made of.
struct Outline {
    enum class Op : uint8_t {
        Move,   // starts a contour: one point
        Line,   // one point
        Quad,   // a quadratic curve: its control point, then its end
        Cubic,  // a cubic curve: its two control points, then its end
        Close,  // ends the contour where it started: no point
    };
    std::vector<Op> ops;
    std::vector<Point> points;  // of all the operators, in order

    bool empty() const { return ops.empty(); }
    void moveTo(Point p) {
        ops.push_back(Op::Move);
        points.push_back(p);
    }
    void lineTo(Point p) {
        ops.push_back(Op::Line);
        points.push_back(p);
    }
    void quadTo(Point control, Point end) {
        ops.push_back(Op::Quad);
        points.push_back(control);
        points.push_back(end);
    }
    void cubicTo(Point control1, Point control2, Point end) {
        ops.push_back(Op::Cubic);
        points.push_back(control1);
        points.push_back(control2);
        points.push_back(end);
    }
    void close() { ops.push_back(Op::Close); }
};

}  // namespace minipdf::font
