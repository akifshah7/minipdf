#pragma once

#include <string_view>

namespace minipdf::font {

// The Unicode character for a glyph name such as "eacute", "afii10017",
// "uni20AC" or "u1F600", as the Adobe Glyph List gives it; a suffix after a
// full stop ("a.sc") names a variant of the same character and is ignored.
// 0 when the name says nothing about the character.
char32_t glyphUnicode(std::string_view name);

}  // namespace minipdf::font
