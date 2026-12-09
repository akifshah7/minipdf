#pragma once

#include <string_view>

#include "font/metrics.h"

namespace minipdf::pdf {

// The glyph name of each of the 256 codes of a named simple-font encoding
// (StandardEncoding, WinAnsiEncoding, MacRomanEncoding, MacExpertEncoding);
// a null pointer where the encoding has no glyph. Null for a name that is not
// one of those.
const char* const* baseEncoding(std::string_view name);

// The encoding a standard font has when the file names none: its own for
// Symbol and ZapfDingbats, StandardEncoding for the text fonts.
const char* const* builtInEncoding(font::StandardFont f);

// The Unicode character for a glyph name such as "eacute" or "uni20AC";
// 0 when the name is not known.
char32_t glyphNameToUnicode(std::string_view name);

}  // namespace minipdf::pdf
