#pragma once

#include <string_view>

namespace minipdf::font {

// The metric sets of the standard PDF fonts, which a file may use without
// giving widths. Oblique Helvetica and all of Courier share a set with their
// upright or regular form.
enum class StandardFont {
    None, Helvetica, HelveticaBold, Times, TimesBold, TimesItalic, TimesBoldItalic, Courier, Symbol, ZapfDingbats
};

// Recognises the 14 standard font names and their usual aliases (Arial,
// TimesNewRoman, CourierNew).
StandardFont findStandardFont(std::string_view baseFont);

const char* standardFontName(StandardFont f);

// Advance width of a character in thousandths of an em.
double standardWidth(StandardFont f, char32_t unicode);

}  // namespace minipdf::font
