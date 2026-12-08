#include "base/inflate.h"

#include <algorithm>
#include <cstring>

namespace minipdf {

namespace {

const int kMaxBits = 15;
const int kFastBits = 10;

// A canonical Huffman code. Codes of up to kFastBits are decoded with one
// table lookup; longer ones, which are rare, bit by bit.
struct Huffman {
    uint16_t count[kMaxBits + 1];
    uint16_t symbol[288];
    uint16_t fast[1 << kFastBits];  // (symbol << 4) | length; 0 when the code is longer
    bool empty = true;

    // False when the lengths do not describe a usable code. As zlib does, a
    // code that leaves bit patterns unused is accepted only when it has a
    // single one-bit code.
    bool build(const uint8_t* lengths, int n) {
        std::memset(count, 0, sizeof count);
        for (int i = 0; i < n; ++i) ++count[lengths[i]];
        empty = count[0] == n;
        std::memset(fast, 0, sizeof fast);
        if (empty) return true;

        int left = 1;
        int longest = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            left <<= 1;
            left -= count[len];
            if (left < 0) return false;  // more codes than the lengths have room for
            if (count[len]) longest = len;
        }
        if (left > 0 && longest != 1) return false;

        uint16_t offsets[kMaxBits + 2];
        offsets[1] = 0;
        for (int len = 1; len <= kMaxBits; ++len) offsets[len + 1] = static_cast<uint16_t>(offsets[len] + count[len]);
        // The first code of each length, as the canonical ordering gives it.
        uint32_t firstCode[kMaxBits + 2];
        uint32_t code = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            firstCode[len] = code;
            code = (code + count[len]) << 1;
        }
        uint16_t next[kMaxBits + 2];
        std::memcpy(next, offsets, sizeof next);
        for (int s = 0; s < n; ++s) {
            const int len = lengths[s];
            if (len == 0) continue;
            const uint32_t c = firstCode[len] + (next[len] - offsets[len]);
            symbol[next[len]++] = static_cast<uint16_t>(s);
            if (len > kFastBits) continue;
            // The stream gives a code's bits first-bit-first from the low end.
            uint32_t reversed = 0;
            for (int b = 0; b < len; ++b) reversed |= ((c >> b) & 1) << (len - 1 - b);
            const uint16_t entry = static_cast<uint16_t>((s << 4) | len);
            for (uint32_t i = reversed; i < (1u << kFastBits); i += 1u << len) fast[i] = entry;
        }
        return true;
    }
};

const uint16_t kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                  31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const uint8_t kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const uint16_t kDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

class Inflater {
public:
    Inflater(const uint8_t* data, size_t size, std::string& out, size_t maxOutput)
        : in_(data), size_(size), out_(out), start_(out.size()), limit_(maxOutput) {}

    // Returns an empty string when the data ran to its end marker.
    std::string run() {
        for (;;) {
            if (!need(3)) return early();
            const bool last = take(1) != 0;
            const uint32_t type = take(2);
            const char* problem = nullptr;
            if (type == 0) problem = stored();
            else if (type == 1) problem = fixedBlock();
            else if (type == 2) problem = dynamicBlock();
            else problem = "a block of an unknown kind";
            if (problem) return problem;
            if (last) return "";
        }
    }

    // Input position after the bits used so far, rounded up to a whole byte.
    size_t consumed() const { return pos_ - static_cast<size_t>(bits_ / 8); }
    size_t produced() const { return out_.size() - start_; }

private:
    static const char* early() { return "the data ends before its end marker"; }

    void refill() {
        while (bits_ <= 56 && pos_ < size_) {
            buffer_ |= static_cast<uint64_t>(in_[pos_++]) << bits_;
            bits_ += 8;
        }
    }
    bool need(int n) {
        if (bits_ < n) refill();
        return bits_ >= n;
    }
    uint32_t take(int n) {
        const uint32_t v = static_cast<uint32_t>(buffer_ & ((1ull << n) - 1));
        buffer_ >>= n;
        bits_ -= n;
        return v;
    }

    // The next symbol, or -1 for a bit pattern that is no code, or -2 when
    // the input ends inside the code.
    int decode(const Huffman& h) {
        if (bits_ < kMaxBits) refill();
        const uint16_t entry = h.fast[buffer_ & ((1u << kFastBits) - 1)];
        if (entry) {
            const int len = entry & 15;
            if (len > bits_) return -2;
            buffer_ >>= len;
            bits_ -= len;
            return entry >> 4;
        }
        int code = 0, first = 0, index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            code |= static_cast<int>((buffer_ >> (len - 1)) & 1);
            const int count = h.count[len];
            if (code - count < first) {
                if (len > bits_) return -2;
                buffer_ >>= len;
                bits_ -= len;
                return h.symbol[index + (code - first)];
            }
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        return bits_ < kMaxBits && pos_ >= size_ ? -2 : -1;
    }

    const char* stored() {
        take(bits_ & 7);  // to the next whole byte
        if (!need(32)) return early();
        const uint32_t length = take(16), check = take(16);
        if ((length ^ 0xFFFF) != check) return "a stored block with a wrong length";
        if (produced() + length > limit_) return tooLarge();
        // Whole bytes still in the bit buffer first, then straight from the input.
        uint32_t left = length;
        while (left > 0 && bits_ >= 8) {
            out_ += static_cast<char>(take(8));
            --left;
        }
        if (left > size_ - pos_) {
            out_.append(reinterpret_cast<const char*>(in_ + pos_), size_ - pos_);
            pos_ = size_;
            return early();
        }
        out_.append(reinterpret_cast<const char*>(in_ + pos_), left);
        pos_ += left;
        return nullptr;
    }

    // The code that blocks of the fixed kind use.
    struct FixedCode {
        Huffman literals, distances;
        FixedCode() {
            uint8_t lengths[288];
            for (int i = 0; i < 144; ++i) lengths[i] = 8;
            for (int i = 144; i < 256; ++i) lengths[i] = 9;
            for (int i = 256; i < 280; ++i) lengths[i] = 7;
            for (int i = 280; i < 288; ++i) lengths[i] = 8;
            literals.build(lengths, 288);
            // Thirty distances and two codes that stand for nothing, so that
            // the five-bit code is a whole one.
            for (int i = 0; i < 32; ++i) lengths[i] = 5;
            distances.build(lengths, 32);
        }
    };

    const char* fixedBlock() {
        static const FixedCode fixed;
        return codes(fixed.literals, fixed.distances);
    }

    const char* dynamicBlock() {
        if (!need(14)) return early();
        const int literalCount = static_cast<int>(take(5)) + 257;
        const int distanceCount = static_cast<int>(take(5)) + 1;
        const int lengthCodeCount = static_cast<int>(take(4)) + 4;
        if (literalCount > 286 || distanceCount > 30) return "a block with too many codes";

        static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        uint8_t lengths[320];
        std::memset(lengths, 0, sizeof lengths);
        for (int i = 0; i < lengthCodeCount; ++i) {
            if (!need(3)) return early();
            lengths[order[i]] = static_cast<uint8_t>(take(3));
        }
        Huffman lengthCode;
        if (!lengthCode.build(lengths, 19) || lengthCode.empty) return "a block with an invalid set of code lengths";

        std::memset(lengths, 0, sizeof lengths);
        int n = 0;
        while (n < literalCount + distanceCount) {
            const int s = decode(lengthCode);
            if (s == -2) return early();
            if (s < 0) return "a block with an invalid code length";
            if (s < 16) {
                lengths[n++] = static_cast<uint8_t>(s);
                continue;
            }
            int repeat, value = 0;
            if (s == 16) {
                if (n == 0) return "a block that repeats a code length before giving one";
                value = lengths[n - 1];
                if (!need(2)) return early();
                repeat = 3 + static_cast<int>(take(2));
            } else if (s == 17) {
                if (!need(3)) return early();
                repeat = 3 + static_cast<int>(take(3));
            } else {
                if (!need(7)) return early();
                repeat = 11 + static_cast<int>(take(7));
            }
            if (n + repeat > literalCount + distanceCount) return "a block with more code lengths than codes";
            while (repeat-- > 0) lengths[n++] = static_cast<uint8_t>(value);
        }
        if (lengths[256] == 0) return "a block with no end marker in its code";

        // Kept between blocks only to stay off the stack; each block builds its own.
        if (!literals_.build(lengths, literalCount)) return "a block with an invalid literal and length code";
        if (!distances_.build(lengths + literalCount, distanceCount)) return "a block with an invalid distance code";
        return codes(literals_, distances_);
    }

    const char* tooLarge() { return "more data than minipdf is prepared to unpack from one stream"; }

    const char* codes(const Huffman& literals, const Huffman& distances) {
        for (;;) {
            int s = decode(literals);
            if (s < 256) {
                if (s == -2) return early();
                if (s < 0) return "an invalid literal or length code";
                if (produced() >= limit_) return tooLarge();
                out_ += static_cast<char>(s);
                continue;
            }
            if (s == 256) return nullptr;
            s -= 257;
            if (s >= 29) return "an invalid length code";
            if (!need(kLengthExtra[s])) return early();
            const size_t length = kLengthBase[s] + take(kLengthExtra[s]);

            const int d = decode(distances);
            if (d == -2) return early();
            if (d < 0 || d >= 30) return "an invalid distance code";
            if (!need(kDistExtra[d])) return early();
            const size_t distance = kDistBase[d] + take(kDistExtra[d]);
            if (distance > produced()) return "a copy from before the start of the data";
            if (produced() + length > limit_) return tooLarge();

            const size_t at = out_.size();
            out_.resize(at + length);
            char* to = &out_[at];
            const char* from = to - distance;
            if (distance >= length) {
                std::memcpy(to, from, length);
            } else {
                // The copy overlaps what it writes: a short stretch repeated.
                for (size_t i = 0; i < length; ++i) to[i] = from[i];
            }
        }
    }

    const uint8_t* in_;
    size_t size_;
    size_t pos_ = 0;
    uint64_t buffer_ = 0;
    int bits_ = 0;
    std::string& out_;
    size_t start_;
    size_t limit_;
    Huffman literals_, distances_;
};

}  // namespace

uint32_t adler32(const uint8_t* data, size_t size, uint32_t start) {
    uint32_t a = start & 0xFFFF, b = start >> 16;
    while (size > 0) {
        // The largest run for which the sums cannot overflow 32 bits.
        const size_t run = std::min<size_t>(size, 5552);
        for (size_t i = 0; i < run; ++i) {
            a += data[i];
            b += a;
        }
        a %= 65521;
        b %= 65521;
        data += run;
        size -= run;
    }
    return (b << 16) | a;
}

InflateResult inflateRaw(const uint8_t* data, size_t size, std::string& out, size_t maxOutput) {
    InflateResult result;
    Inflater inflater(data, size, out, maxOutput);
    result.error = inflater.run();
    result.complete = result.error.empty();
    result.consumed = inflater.consumed();
    return result;
}

InflateResult inflateZlib(const uint8_t* data, size_t size, std::string& out, size_t maxOutput) {
    InflateResult result;
    if (size < 2) {
        result.error = "the data ends before its end marker";
        return result;
    }
    const unsigned header = (static_cast<unsigned>(data[0]) << 8) | data[1];
    if ((data[0] & 0x0F) != 8 || (data[0] >> 4) > 7 || header % 31 != 0) {
        result.error = "no Flate header at its start";
        return result;
    }
    if (data[1] & 0x20) {
        result.error = "a preset dictionary, which PDF does not allow";
        return result;
    }
    const size_t before = out.size();
    result = inflateRaw(data + 2, size - 2, out, maxOutput);
    result.consumed += 2;
    if (!result.complete) return result;
    if (size - result.consumed >= 4) {
        const uint8_t* p = data + result.consumed;
        const uint32_t stored = (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
                                (static_cast<uint32_t>(p[2]) << 8) | p[3];
        result.checksumPresent = true;
        result.checksumOk = stored == adler32(reinterpret_cast<const uint8_t*>(out.data()) + before, out.size() - before);
        result.consumed += 4;
    }
    return result;
}

}  // namespace minipdf
