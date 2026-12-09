#pragma once

#include <functional>
#include <vector>

#include "base/geometry.h"

namespace minipdf {

class Rasterizer;

// How the corner between two pieces of a line is made on the outside of
// the bend. The numbers are those PDF's `j` operator gives them.
enum class Join {
    // The outer edges run on until they meet. A corner so sharp that the
    // point would be longer than `miterLimit` line widths gets a bevel
    // instead.
    Miter = 0,
    // An arc around the corner point from one outer edge to the other.
    Round = 1,
    // Cut off straight across, from the end of one outer edge to the start
    // of the next.
    Bevel = 2,
};

// Adds the shape that a line `2 * radius` wide along the points covers,
// with corners of the given kind. The ends of an open line are cut off
// square where it ends; a closed line also runs from its last point back
// to its first, with a corner there too. The shape is made of overlapping
// pieces that all wind the same way, so the rasterizer has to fill by the
// non-zero rule, which gives their union.
void strokeLine(Rasterizer& r, const std::vector<Point>& points, bool closed, double radius, Join join = Join::Miter,
                double miterLimit = 10);

// The same shape handed out piece by piece, for a caller that has to map
// the pieces somewhere before they are filled: each is a convex polygon of
// `count` points, wound either way, in an array the callee may change.
using StrokePiece = std::function<void(Point* points, int count)>;
void strokeLine(const StrokePiece& piece, const std::vector<Point>& points, bool closed, double radius,
                Join join = Join::Miter, double miterLimit = 10);

// Adds what a round pen of that radius covers as it is dragged along the
// points: round corners, and round ends on an open line. A single point is
// a dot. This is the pen of the built-in font.
void strokeWithRoundPen(Rasterizer& r, const std::vector<Point>& points, bool closed, double radius);

// Adds one piece of such a shape, turned so that all pieces wind the same
// way: pieces that wound in opposite directions would cancel where they
// overlap.
void addStrokePiece(Rasterizer& r, Point* points, int count);

}  // namespace minipdf
