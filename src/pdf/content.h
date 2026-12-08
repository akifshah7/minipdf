#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "pdf/font.h"

namespace minipdf::pdf {

class Document;

struct Color {
    uint8_t r = 0, g = 0, b = 0;
    uint32_t rgb() const { return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b; }
};

struct Glyph {
    double x = 0, y = 0;    // origin on the page, in PDF units
    float width = 0;        // advance, thousandths of an em
    uint8_t code = 0;       // the byte in the content stream
    char32_t unicode = 0;   // 0 when the font does not say
};

// The glyphs of one text-showing operator.
struct TextRun {
    std::shared_ptr<const Font> font;
    std::string fontName;   // the name in the page's resources, e.g. "F1"
    double size = 0;        // the Tf size
    // Maps one em to page units: the Tf size, horizontal scaling, text matrix
    // and CTM combined. x' = a*x + c*y, y' = b*x + d*y.
    double a = 0, b = 0, c = 0, d = 0;
    Color color;
    int renderMode = 0;     // Tr; 3 is invisible text
    std::vector<Glyph> glyphs;
};

// What a page draws, in page coordinates, ready to render at any zoom and to
// search. Only text for now; shapes and images will join it in paint order.
struct DisplayList {
    std::vector<TextRun> runs;
};

struct PageContent {
    DisplayList list;
    std::map<std::string, std::shared_ptr<const Font>> fonts;  // by resource name
    int streams = 0;
    size_t bytes = 0;                   // of content, unpacked
    size_t storedBytes = 0;             // as stored in the file
    size_t operators = 0;
    size_t glyphs = 0;
    size_t glyphsWithoutShape = 0;      // drawn as a box by the built-in font
    size_t glyphsLeftOut = 0;           // in fonts that cannot be placed yet
    std::map<std::string, int> notDrawn;  // kinds of content not handled yet
    std::vector<std::string> warnings;
    // What is wrong with the content, when part of it is missing from the
    // file or cannot be trusted: the page shows what could be read. Empty
    // for a page whose content is sound.
    std::string damage;
    // Set when the page cannot be shown: its object or content cannot be
    // read, or the content had problems and nothing in it could be drawn.
    // Worded to follow "this page cannot be shown: ".
    std::string error;
};

// Reads a page's content streams. Never throws: a page that cannot be shown
// comes back with `error` set, so that it is never mistaken for a blank one.
PageContent interpretPage(Document& doc, int pageIndex);

}  // namespace minipdf::pdf
