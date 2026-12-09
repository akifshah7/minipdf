#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

// A TrueType font writer for making test fonts: there are no font files on
// the machine this was built on, so the fonts the viewer's reader is tried
// on are written here, from glyphs described point by point, and Ghostscript
// reads the same files to say whether they are sound. It writes the tables a
// PDF file needs embedded (glyf, loca, head, maxp, hhea, hmtx) and cmap, post
// and name, in each of the layouts a reader has to know. It is not part of
// the viewer.
namespace ttfwriter {

// A point of a contour: on the outline, or the control point of a curve.
struct Pt {
    int x = 0, y = 0;
    bool on = true;
};
using Contour = std::vector<Pt>;

// A glyph used as a part of another.
struct Component {
    int glyph = 0;
    // How far the part is moved; or with `match`, the number of a point of
    // the glyph so far and of a point of the part that are to coincide.
    int dx = 0, dy = 0;
    bool match = false;
    enum class Transform { None, Scale, TwoScales, Matrix };
    Transform transform = Transform::None;
    // x' = xx x + xy y, y' = yx x + yy y. Scale writes xx alone, TwoScales
    // xx and yy, Matrix all four. They are stored in steps of 1/16384.
    double xx = 1, yx = 0, xy = 0, yy = 1;
    bool scaledOffset = false;   // the flag that has the offset scaled with the part
    bool words = false;          // two bytes for each of dx and dy even when one would do
};

struct Glyph {
    std::string name;            // for the post table
    int advance = 0;
    std::vector<Contour> contours;
    std::vector<Component> components;   // when there are any, the contours are not written
    // The place of the name in the list of 258 standard Macintosh glyph
    // names, to be written in place of the name itself; -1 writes the name.
    int standardName = -1;
    std::string instructions;    // bytes to put where a glyph's instructions go
};

// One table from character codes to glyphs.
struct CodeMap {
    int platform = 3, encoding = 1;
    int format = 4;              // 0, 4, 6 or 12
    std::map<uint32_t, int> glyphs;
};

struct Font {
    std::string family = "Sample", style = "Regular";
    int unitsPerEm = 1000;
    int ascent = 800, descent = -200;
    std::vector<Glyph> glyphs;   // the first is the glyph shown for what the font lacks
    std::vector<CodeMap> codeMaps;
    bool longOffsets = false;    // four bytes for each place in loca; two need the glyph data to be below 128 KB
    // Points written the short way where they can be (one byte for a small
    // step, nothing for none, flags repeated by a count), or always in full.
    bool compactPoints = true;
    int postFormat = 2;          // 1: no names, the 258 standard glyphs in order; 2: names; 3: none
    // How many glyphs get an advance of their own in hmtx; the rest share
    // the last one's. 0 gives every glyph its own.
    int advances = 0;
    std::vector<std::string> leaveOut;   // tables not to write, e.g. "post"
};

// The bytes of the font file.
std::string write(const Font& font);

// The contours of a glyph with its parts put in place: what a reader should
// make of it. The points are in font units and need not be whole numbers.
struct PlacedPoint {
    double x = 0, y = 0;
    bool on = true;
};
std::vector<std::vector<PlacedPoint>> placed(const Font& font, int glyph);

// A table's place in a font from this writer, for tests that damage one:
// false when the font has no such table.
bool findTable(const std::string& font, const std::string& tag, size_t& offset, size_t& length);

}  // namespace ttfwriter
