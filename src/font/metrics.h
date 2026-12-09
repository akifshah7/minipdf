#pragma once

#include <string_view>

namespace minipdf::font {

// The 14 standard PDF fonts, which a file may use without giving widths. The
// four Couriers share one entry: every glyph in them is 600 wide.
enum class StandardFont {
    None,
    Helvetica, HelveticaBold, HelveticaOblique, HelveticaBoldOblique,
    Times, TimesBold, TimesItalic, TimesBoldItalic,
    Courier, Symbol, ZapfDingbats
};

// Recognises the 14 standard font names and their usual aliases (Arial,
// TimesNewRoman, CourierNew).
StandardFont findStandardFont(std::string_view baseFont);

const char* standardFontName(StandardFont f);

// True for Symbol and ZapfDingbats, whose codes mean glyphs of their own and
// not letters.
bool isSymbolic(StandardFont f);

// Advance width of the glyph with this name, in thousandths of an em.
// Negative when the font has no glyph of that name.
double standardGlyphWidth(StandardFont f, std::string_view glyphName);

// The advance of what the font shows for a code it has no glyph for.
double standardMissingWidth(StandardFont f);

// The name of the glyph that draws a character in the text fonts (the ten
// that are not Symbol or ZapfDingbats), such as "eacute"; null when they
// have none.
const char* standardGlyphName(char32_t unicode);

// Advance width of a character, for text that does not come through a PDF
// font's encoding: interface labels and the test writer. The missing width
// for a character the font does not have.
double standardWidth(StandardFont f, char32_t unicode);

}  // namespace minipdf::font
