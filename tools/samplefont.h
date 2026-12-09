#pragma once

#include <string>
#include <vector>

#include "ttfwriter.h"

// The font the sample files embed. Nothing on the machine this was built on
// has a TrueType font in it, so the samples carry one made here: capitals,
// digits and some punctuation drawn as bars on a grid, with rings for the
// round letters, so that it reads as text once it is drawn. It is laid out
// to use what a TrueType file can hold: straight and curved contours,
// contours with no point on the curve, small letters that are the capitals
// scaled down, accented letters put together from a letter and an accent
// (moved, fitted point to point, sheared), and parts of parts.
namespace samplefont {

// The font, with a Unicode code map for Windows and a Macintosh one.
ttfwriter::Font make();

// The glyph a character has in it, or 0.
int glyphOf(const ttfwriter::Font& font, char32_t character);

// Its glyph names in glyph order, for fonts and tests that go by name.
std::vector<std::string> glyphNames(const ttfwriter::Font& font);

}  // namespace samplefont
