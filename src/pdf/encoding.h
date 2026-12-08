#pragma once

#include <string_view>

namespace minipdf::pdf {

// The Unicode character for each of the 256 codes of a named simple-font
// encoding (StandardEncoding, WinAnsiEncoding, MacRomanEncoding); 0 where the
// encoding has no character. Null for a name that is not one of those.
const char32_t* baseEncoding(std::string_view name);

// The Unicode character for a glyph name such as "eacute" or "uni20AC";
// 0 when the name is not known.
char32_t glyphNameToUnicode(std::string_view name);

}  // namespace minipdf::pdf
