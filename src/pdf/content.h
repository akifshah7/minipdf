#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "base/geometry.h"
#include "font/outline.h"
#include "pdf/font.h"
#include "pdf/image.h"

namespace minipdf::pdf {

class Document;

struct Color {
    uint8_t r = 0, g = 0, b = 0;
    uint32_t rgb() const { return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b; }
};

struct Glyph {
    double x = 0, y = 0;    // origin on the page, in PDF units: the left end of its baseline
    float width = 0;        // the glyph's own advance across, thousandths of an em
    // Character and word spacing (Tc, Tw) added after the glyph, in the same
    // unit. The next glyph of the run starts width + spacing further on,
    // unless a number in a TJ array moves it.
    float spacing = 0;
    uint32_t code = 0;      // the character code in the content stream, its bytes as one number
    char32_t unicode = 0;   // the character it stands for; 0 when the font does not say
    // The glyph of the font's embedded program that draws it. -1 when there
    // is no such glyph to draw (no program, one that cannot say which glyph
    // a code is, or a glyph whose data cannot be read): the built-in font
    // then draws the character above.
    int32_t glyph = -1;
    // In a run of vertical writing: how far the next glyph starts along the
    // y axis of the text (negative is down the page; the spacing is added to
    // it), and where on the glyph the text position was, from its origin.
    // `width` is then only the room its shape is drawn in.
    float advance = 0;
    float vx = 0, vy = 0;
    uint8_t codeBytes = 1;  // how many bytes the code was
};

// The glyphs of one text-showing operator.
struct TextRun {
    std::shared_ptr<const Font> font;
    std::string fontName;   // the name in the page's resources, e.g. "F1"
    double size = 0;        // the Tf size
    // Maps one em to page units: the Tf size, horizontal scaling, text matrix
    // and CTM combined. x' = a*x + c*y, y' = b*x + d*y.
    double a = 0, b = 0, c = 0, d = 0;
    Color color;            // the fill colour
    Color stroke;           // the stroke colour, for the modes that outline
    double lineWidth = 0;   // of the outline, in page units
    // Tr: 0 fill, 1 outline, 2 both, 3 nothing (invisible text); 4 to 7 are
    // the same four with the glyphs added to the clipping shape as well.
    int renderMode = 0;
    // What the run is clipped to: an entry of DisplayList::clips, or -1 for
    // the whole page.
    int clip = -1;
    // Vertical writing: the glyphs follow each other down the page.
    bool vertical = false;
    std::vector<Glyph> glyphs;

    bool fills() const { return renderMode == 0 || renderMode == 2 || renderMode == 4 || renderMode == 6; }
    bool outlines() const { return renderMode == 1 || renderMode == 2 || renderMode == 5 || renderMode == 6; }
};

// A shape that later text and shapes are clipped to: the glyphs of the text
// shown in render modes 4 to 7 between one BT and its ET, within the shape
// that was in force before (`parent`, or -1 for the whole page).
struct ClipShape {
    int parent = -1;
    std::vector<TextRun> runs;
};

// How a line is drawn around a corner of its path, as `j` sets it. Mitre:
// the outer edges run on until they meet in a point. Round: an arc around
// the corner. Bevel: cut off straight across.
enum class LineJoin : uint8_t { Miter = 0, Round = 1, Bevel = 2 };

// A path that the page fills with one colour, or draws a line along.
struct Shape {
    // In page units, every point through the matrix that was in force when
    // the file gave it. A subpath that the file left open is closed by a
    // fill, as in PDF, and has two ends for a line.
    font::Outline path;
    Color color;
    // Which of PDF's two rules says what is inside. Non-zero: where the
    // path winds around a point a number of times that is not 0. Even-odd:
    // where a line from the point outwards crosses the path an odd number
    // of times, whichever way the path runs.
    bool evenOdd = false;
    // A line along the path instead of a fill: `lineWidth` wide in the
    // units the content had when the line was drawn, and a, b, c, d say
    // what those are in page units (the matrix in force then, without its
    // offsets: x' = a*x + c*y, y' = b*x + d*y). The pen is round in the
    // content's units, so where the matrix stretches them one way more than
    // the other, the line is wider across that way. A width of 0 asks for
    // the thinnest line there is.
    bool stroked = false;
    double lineWidth = 0;
    double a = 1, b = 0, c = 0, d = 1;
    // The corners of the line. A mitred corner whose point would be longer
    // than ten line widths is bevelled.
    LineJoin join = LineJoin::Miter;
    // What the shape is clipped to: an entry of DisplayList::clips, or -1
    // for the whole page.
    int clip = -1;
};

// An image where the page draws it.
struct PlacedImage {
    std::shared_ptr<const Image> image;
    // Where on the page the square from (0, 0) to (1, 1) lies that the
    // image fills: its first row along the side from (0, 1) to (1, 1), its
    // last along the side from (0, 0) to (1, 0), each row from left to
    // right. It is the matrix that was in force when the image was drawn.
    Matrix matrix;
    // What the image is clipped to: an entry of DisplayList::clips, or -1
    // for the whole page.
    int clip = -1;
};

// What a page draws, in page coordinates, ready to render at any zoom and to
// search: text runs, filled shapes and lines, and images.
struct DisplayList {
    std::vector<TextRun> runs;
    std::vector<Shape> shapes;
    std::vector<PlacedImage> images;
    // The order they are painted in, each run, shape and image once.
    struct Item {
        enum Kind : uint8_t { Run, Shape, Image } kind;
        uint32_t index;  // into runs, shapes or images
    };
    std::vector<Item> order;
    std::vector<ClipShape> clips;
};

struct PageContent {
    DisplayList list;
    std::map<std::string, std::shared_ptr<const Font>> fonts;  // by resource name
    int streams = 0;
    size_t bytes = 0;                   // of content, unpacked
    size_t storedBytes = 0;             // as stored in the file
    std::vector<std::string> filters;   // the filters the content is packed with
    size_t operators = 0;
    size_t glyphs = 0;
    size_t glyphsWithoutShape = 0;      // drawn as a box by the built-in font
    // In fonts drawn from their program: glyphs whose data in the program
    // cannot be read, which the built-in font draws instead.
    size_t glyphsStoodInFor = 0;
    size_t glyphsLeftOut = 0;           // in fonts that cannot be placed yet
    std::map<std::string, int> notDrawn;  // kinds of content not handled yet
    std::vector<std::string> warnings;
    // What is wrong with the content, when part of it is missing from the
    // file or cannot be trusted: the page shows what could be read. Empty
    // for a page whose content is sound.
    std::string damage;
    // Set when this is not the newest version of the page in the file: that
    // one cannot be read whole, as when an update is cut off by the end of
    // the file, and the version before it is shown. For the viewer to say
    // next to the page; it is also the last of `warnings`.
    std::string earlier;
    // What is wrong with a composite font of the page, when that leaves text
    // as boxes or in the wrong place: the first such warning, for the viewer
    // to say next to the page. Empty when there is none.
    std::string fontTrouble;
    // Set when the page cannot be shown: its object or content cannot be
    // read, or the content had problems and nothing in it could be drawn.
    // Worded to follow "this page cannot be shown: ".
    std::string error;
};

// Reads a page's content streams. Never throws: a page that cannot be shown
// comes back with `error` set, so that it is never mistaken for a blank one.
PageContent interpretPage(Document& doc, int pageIndex);

}  // namespace minipdf::pdf
