#include "font/glyphnames.h"

#include <algorithm>
#include <cstdint>
#include <iterator>

namespace minipdf::font {

namespace {

#include "font/glyphlist_data.inc"

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;   // not as the glyph list has it, but files do it
    return -1;
}

}  // namespace

char32_t glyphUnicode(std::string_view name) {
    name = name.substr(0, name.find('.'));
    if (name.empty()) return 0;
    const auto* end = std::end(kGlyphList);
    const auto* found = std::lower_bound(std::begin(kGlyphList), end, name,
                                         [](const auto& entry, std::string_view n) { return entry.name < n; });
    if (found != end && found->name == name) return found->unicode;

    // "uni20AC" and "u1F600" spell the character out in hexadecimal.
    std::string_view hex;
    if (name.size() == 7 && name.substr(0, 3) == "uni") hex = name.substr(3);
    else if (name.size() >= 5 && name.size() <= 7 && name[0] == 'u') hex = name.substr(1);
    if (hex.empty()) return 0;
    char32_t value = 0;
    for (char c : hex) {
        const int digit = hexDigit(c);
        if (digit < 0) return 0;
        value = value * 16 + static_cast<char32_t>(digit);
    }
    const bool surrogate = value >= 0xD800 && value <= 0xDFFF;
    return value <= 0x10FFFF && !surrogate ? value : 0;
}

}  // namespace minipdf::font
