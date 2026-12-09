#include "pdf/encoding.h"

#include "font/glyphnames.h"

namespace minipdf::pdf {

namespace {

#include "pdf/encoding_data.inc"

}  // namespace

const char* const* baseEncoding(std::string_view name) {
    if (name == "StandardEncoding") return kStandardEncoding;
    if (name == "WinAnsiEncoding") return kWinAnsiEncoding;
    if (name == "MacRomanEncoding") return kMacRomanEncoding;
    if (name == "MacExpertEncoding") return kMacExpertEncoding;
    return nullptr;
}

const char* const* builtInEncoding(font::StandardFont f) {
    if (f == font::StandardFont::Symbol) return kSymbolEncoding;
    if (f == font::StandardFont::ZapfDingbats) return kZapfDingbatsEncoding;
    return kStandardEncoding;
}

char32_t glyphNameToUnicode(std::string_view name) { return font::glyphUnicode(name); }

}  // namespace minipdf::pdf
