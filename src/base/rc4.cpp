#include "base/rc4.h"

#include <cstdint>
#include <utility>

namespace minipdf {

std::string rc4(std::string_view key, std::string_view data) {
    std::string out(data);
    if (key.empty()) return out;
    uint8_t s[256];
    for (int i = 0; i < 256; ++i) s[i] = static_cast<uint8_t>(i);
    for (int i = 0, j = 0; i < 256; ++i) {
        j = (j + s[i] + static_cast<uint8_t>(key[static_cast<size_t>(i) % key.size()])) & 255;
        std::swap(s[i], s[j]);
    }
    int i = 0, j = 0;
    for (char& c : out) {
        i = (i + 1) & 255;
        j = (j + s[i]) & 255;
        std::swap(s[i], s[j]);
        c = static_cast<char>(static_cast<uint8_t>(c) ^ s[(s[i] + s[j]) & 255]);
    }
    return out;
}

}  // namespace minipdf
