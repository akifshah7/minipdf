#pragma once

#include <vector>

#include "base/geometry.h"
#include "font/outline.h"

namespace minipdf {

class Rasterizer;

// The contours of an outline as closed polygons in device pixels. `m` maps
// the outline's units to pixels. A curve becomes as many straight pieces as
// keep the polygon within a twentieth of a pixel of it, so that a round
// shape is round at any size.
std::vector<std::vector<Point>> flatten(const font::Outline& outline, const Matrix& m);

// Adds what an outline encloses, to be filled by the non-zero rule.
void fillOutline(Rasterizer& r, const font::Outline& outline, const Matrix& m);

// Adds a line `width` pixels wide drawn along an outline, half of it to each
// side, with pointed corners as PDF draws them unless a file says otherwise.
void strokeOutline(Rasterizer& r, const font::Outline& outline, const Matrix& m, double width);

}  // namespace minipdf
