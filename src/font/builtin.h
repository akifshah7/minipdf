#pragma once

#include <vector>

#include "base/geometry.h"

namespace minipdf {
class Rasterizer;
}

namespace minipdf::font {

// The font kept in the code. Every glyph is a few centre lines (straight
// pieces, elliptical arcs and curves) that are drawn with a round pen, so one
// set of shapes gives regular, bold, slanted and fixed-pitch text at any size
// and angle. It stands in for every PDF font until font programs are read.

struct Style {
    bool bold = false;
    bool italic = false;
    bool mono = false;
};

// True when the font can draw this character (directly or as a look-alike).
bool builtinHasGlyph(char32_t unicode);

// Every character the font can draw, in order.
std::vector<char32_t> builtinCharacters();

// The advance width a character's shape was drawn for, in thousandths of an
// em; 0 for a character the font does not have.
double builtinAdvance(char32_t unicode);

// Adds the outline of a character to the rasterizer. `advance` is the width
// the PDF font gives the character, in thousandths of an em: the shape is
// fitted into that width. `m` maps thousandths of an em to device pixels.
// `grow` makes the pen that many pixels thicker (or, negative, thinner) all
// round: the shape grown and the shape shrunk by half a line width are what
// outlined text is drawn from. Does nothing for a character the font does
// not have, or when the pen shrinks to nothing.
void addBuiltinGlyph(Rasterizer& r, char32_t unicode, double advance, Style style, const Matrix& m, double grow = 0);

// Adds the hollow box shown in place of a character the font does not have.
void addMissingGlyph(Rasterizer& r, double advance, const Matrix& m);

}  // namespace minipdf::font
