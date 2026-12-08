#pragma once

#include <memory>
#include <string>

#include "font/builtin.h"
#include "pdf/object.h"

namespace minipdf::pdf {

class Document;

// What the viewer needs from a PDF font dictionary to place and name its
// characters. The glyph shapes come from the built-in font for now.
struct Font {
    std::string baseFont;      // without a subset prefix such as "ABCDEF+"
    std::string subtype;       // Type1, TrueType, Type0, Type3, ...
    std::string encoding;      // how codes are named, for display
    std::string widthSource;   // where the widths came from, for display
    bool supported = false;    // false: its text cannot be placed yet
    bool embedded = false;     // the file carries the font program
    font::Style style;         // how the built-in font should draw it
    float width[256] = {};     // advance per code, thousandths of an em
    char32_t unicode[256] = {};  // character per code; 0 when unknown

    std::string describe() const;
};

std::shared_ptr<const Font> loadFont(Document& doc, const Object& fontObject);

}  // namespace minipdf::pdf
