#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "base/geometry.h"

namespace minipdf {

// Turns polygons into anti-aliased pixel coverage.
//
// Each pixel row is cut into thin bands: at every eighth of its height, and
// wherever an edge of the shape starts or ends, so that inside a band every
// edge is one straight line from its top to its bottom. On the middle line
// of each band the edge crossings are sorted and walked with a running
// winding number, and the covered stretches are added to the row with exact
// horizontal coverage, weighted by the height of the band. What lies between
// two straight edges in a band is exactly as large as its middle line is long
// times the band's height, so the coverage of a row is exact both ways: a
// level edge counts for the part of the pixel it really cuts off, whatever
// that is. (Only where two edges cross inside a band is the area a little
// out, and a band is at most an eighth of a pixel high.) Because the winding
// number is real, shapes that overlap (as the pieces of a stroked line do)
// fill exactly as their union.
//
// Several shapes can be swept as one (nextShape): each is inside by its own
// rule, and a place is covered when it is inside any of them. Two shapes
// that meet along an edge inside a pixel then cover that pixel between
// them, where painting one after the other leaves some of what is under
// them showing through.
class Rasterizer {
public:
    void clear();
    // Says that only the rows [y0, y1) will be swept, so edges that lie
    // wholly outside them need not be kept. Lasts until the next clear().
    void setBand(double y0, double y1);
    void moveTo(double x, double y);
    void lineTo(double x, double y);
    void closePath();
    void addPolygon(const Point* points, int count);
    // What is added from here on is a shape of its own, inside by this
    // rule; the rule given to begin() then counts for nothing. Without a
    // call, everything added is one shape.
    void nextShape(bool evenOdd);

    bool empty() const { return edges_.empty(); }

    // Pixel bounds of everything added; x1 and y1 are exclusive.
    void bounds(int& x0, int& y0, int& x1, int& y1) const;

    // Starts a sweep limited to the pixel rectangle [x0,x1) x [y0,y1).
    void begin(int x0, int y0, int x1, int y1, bool evenOdd = false);

    // The next pixel row with any coverage: `n` values (0-255) for the pixels
    // x..x+n-1 of row y. False when the sweep is done.
    bool nextRow(int& y, int& x, const uint8_t*& coverage, int& n);

private:
    struct Edge {
        double x0, y0, x1, y1;  // y0 < y1
        double slope;           // dx/dy
        int dir;                // +1 when drawn downwards, -1 upwards
        int shape;              // which of the shapes it is an edge of
    };
    struct Crossing {
        double x;
        int dir;
        int edge;   // into edges_
    };

    void addEdge(double xa, double ya, double xb, double yb);
    void addSpan(double xa, double xb, float weight, int& lo, int& hi);
    void sweepShapes(double sy, float weight, int& lo, int& hi);

    std::vector<Edge> edges_;
    std::vector<char> shapeRules_;   // for each shape begun by nextShape, whether it is even-odd
    std::vector<int> windings_;      // of each shape, along the line being swept
    double startX_ = 0, startY_ = 0, curX_ = 0, curY_ = 0;
    bool open_ = false;
    bool banded_ = false;
    double bandY0_ = 0, bandY1_ = 0;
    double minX_ = 0, minY_ = 0, maxX_ = 0, maxY_ = 0;

    // Sweep state.
    int clipX0_ = 0, clipX1_ = 0, row_ = 0, rowEnd_ = 0;
    bool evenOdd_ = false;
    size_t next_ = 0;
    std::vector<size_t> active_;
    std::vector<Crossing> crossings_;
    std::vector<double> cuts_;   // where the bands of the current row end
    std::vector<float> area_, delta_;
    std::vector<uint8_t> coverage_;
};

}  // namespace minipdf
