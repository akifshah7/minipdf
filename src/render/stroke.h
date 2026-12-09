#pragma once

#include <vector>

#include "base/geometry.h"

namespace minipdf {

class Rasterizer;

// How the corners of a line are made.
enum class Join {
    Round,  // the pen is round: every corner and both ends of an open line are rounded
    // The outer edges run on until they meet. A corner so sharp that the
    // point would be longer than `miterLimit` line widths is cut off flat
    // instead, and the ends of an open line are cut off square where it ends.
    Miter,
};

// Adds the shape that a line `2 * radius` wide along the points covers. It
// is made of overlapping pieces that all wind the same way, so the
// rasterizer has to fill by the non-zero rule, which gives their union. A
// closed line also runs from its last point back to its first.
void strokeLine(Rasterizer& r, const std::vector<Point>& points, bool closed, double radius,
                Join join = Join::Round, double miterLimit = 10);

}  // namespace minipdf
