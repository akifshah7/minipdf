#pragma once

#include <string>
#include <string_view>

namespace minipdf {

inline void appendUtf8(std::string& out, char32_t c) {
    if (c < 0x80) {
        out += static_cast<char>(c);
    } else if (c < 0x800) {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (c >> 18));
        out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

// The characters of UTF-8 text. A byte that is no UTF-8 gives U+FFFD and the
// reading goes on at the next byte.
inline std::u32string decodeUtf8(std::string_view text) {
    std::u32string out;
    for (size_t i = 0; i < text.size();) {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        const int more = lead < 0x80 ? 0 : (lead & 0xE0) == 0xC0 ? 1 : (lead & 0xF0) == 0xE0 ? 2 : (lead & 0xF8) == 0xF0 ? 3 : -1;
        char32_t c = more == 0 ? lead : more == 1 ? lead & 0x1F : more == 2 ? lead & 0x0F : lead & 0x07;
        bool sound = more >= 0 && i + static_cast<size_t>(more) < text.size();
        for (int k = 1; sound && k <= more; ++k) {
            const unsigned char next = static_cast<unsigned char>(text[i + static_cast<size_t>(k)]);
            if ((next & 0xC0) != 0x80) sound = false;
            c = (c << 6) | (next & 0x3F);
        }
        // The shortest form only, and no halves of surrogate pairs.
        static const char32_t least[] = {0, 0x80, 0x800, 0x10000};
        if (sound && (c < least[more] || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))) sound = false;
        out += sound ? c : U'\uFFFD';
        i += sound ? static_cast<size_t>(more) + 1 : 1;
    }
    return out;
}

}  // namespace minipdf
