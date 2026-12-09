#include "base/md5.h"

#include <cmath>

namespace minipdf {

namespace {

// How far each of the 64 steps turns its sum to the left.
const int kShift[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9,  14, 20, 5, 9,
                        14, 20, 5,  9,  14, 20, 5, 9,  14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                        4,  11, 16, 23, 6,  10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

// The constant of each step: the whole part of 2^32 times |sin(step)|, steps
// counted from 1. Worked out once instead of typed in.
const uint32_t* constants() {
    static uint32_t table[64];
    static const bool made = [] {
        for (int i = 0; i < 64; ++i) {
            table[i] = static_cast<uint32_t>(std::floor(std::fabs(std::sin(static_cast<double>(i + 1))) * 4294967296.0));
        }
        return true;
    }();
    (void)made;
    return table;
}

uint32_t turn(uint32_t x, int by) { return (x << by) | (x >> (32 - by)); }

void block(uint32_t state[4], const uint8_t* p) {
    const uint32_t* k = constants();
    uint32_t m[16];
    for (int i = 0; i < 16; ++i) {
        m[i] = static_cast<uint32_t>(p[4 * i]) | static_cast<uint32_t>(p[4 * i + 1]) << 8 |
               static_cast<uint32_t>(p[4 * i + 2]) << 16 | static_cast<uint32_t>(p[4 * i + 3]) << 24;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    for (int i = 0; i < 64; ++i) {
        uint32_t f;
        int g;
        if (i < 16) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) % 16;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) % 16;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) % 16;
        }
        const uint32_t sum = a + f + k[i] + m[g];
        a = d;
        d = c;
        c = b;
        b += turn(sum, kShift[i]);
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

}  // namespace

std::array<uint8_t, 16> md5(std::string_view data) {
    uint32_t state[4] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u};
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(data.data());
    size_t at = 0;
    for (; at + 64 <= data.size(); at += 64) block(state, bytes + at);

    // What is left, a 1 bit, zeros up to 8 bytes short of a block, and the
    // length of the data in bits.
    uint8_t last[128] = {};
    const size_t rest = data.size() - at;
    for (size_t i = 0; i < rest; ++i) last[i] = bytes[at + i];
    last[rest] = 0x80;
    const size_t total = rest < 56 ? 64 : 128;
    const uint64_t bits = static_cast<uint64_t>(data.size()) * 8;
    for (int i = 0; i < 8; ++i) last[total - 8 + static_cast<size_t>(i)] = static_cast<uint8_t>(bits >> (8 * i));
    for (size_t i = 0; i < total; i += 64) block(state, last + i);

    std::array<uint8_t, 16> out;
    for (size_t i = 0; i < 16; ++i) out[i] = static_cast<uint8_t>(state[i / 4] >> (8 * (i % 4)));
    return out;
}

std::string md5String(std::string_view data) {
    const std::array<uint8_t, 16> digest = md5(data);
    return std::string(reinterpret_cast<const char*>(digest.data()), digest.size());
}

}  // namespace minipdf
