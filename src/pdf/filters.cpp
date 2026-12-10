#include "pdf/filters.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>

#include "base/inflate.h"
#include "pdf/error.h"
#include "pdf/lexer.h"

namespace minipdf::pdf {

namespace {

const char* const kNoEndMarker = "the data ends before its end marker";
const char* const kTooLarge = "more data than minipdf is prepared to unpack from one stream";

DecodeResult stopped(size_t at, const char* why) {
    DecodeResult result;
    result.consumed = at;
    result.error = why;
    return result;
}

// The end marker was found, `end` bytes in. Only white space may follow it:
// anything else means the marker was not the real end.
DecodeResult ended(std::string_view data, size_t end) {
    DecodeResult result;
    result.consumed = end;
    for (size_t i = end; i < data.size(); ++i) {
        if (!isSpace(static_cast<uint8_t>(data[i]))) {
            result.error = "there is more data after its end marker";
            return result;
        }
    }
    result.complete = true;
    return result;
}

int hexDigit(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void appendBigEndian(std::string& out, uint32_t value, size_t bytes) {
    for (size_t i = 0; i < bytes; ++i) out += static_cast<char>(value >> (24 - 8 * i));
}

void undoPng(std::string& data, size_t rowBytes, size_t pixelBytes) {
    // Each row is one byte naming its filter, then the row. The rows are
    // rewritten in place without the filter bytes.
    uint8_t* bytes = reinterpret_cast<uint8_t*>(data.data());
    const size_t size = data.size();
    size_t in = 0, out = 0;
    const uint8_t* above = nullptr;
    while (in < size) {
        const uint8_t filter = bytes[in++];
        const size_t n = std::min(rowBytes, size - in);  // the last row may be cut short
        uint8_t* row = bytes + out;
        for (size_t i = 0; i < n; ++i) {
            const int left = i >= pixelBytes ? row[i - pixelBytes] : 0;
            const int up = above ? above[i] : 0;
            const int upLeft = above && i >= pixelBytes ? above[i - pixelBytes] : 0;
            int predicted = 0;
            switch (filter) {
                case 1: predicted = left; break;
                case 2: predicted = up; break;
                case 3: predicted = (left + up) / 2; break;
                case 4: {
                    const int p = left + up - upLeft;
                    const int a = std::abs(p - left), b = std::abs(p - up), c = std::abs(p - upLeft);
                    predicted = a <= b && a <= c ? left : (b <= c ? up : upLeft);
                    break;
                }
                default: break;  // 0, and anything unknown, is the row as it is
            }
            row[i] = static_cast<uint8_t>(bytes[in + i] + predicted);
        }
        in += n;
        out += n;
        above = n == rowBytes ? row : nullptr;
    }
    data.resize(out);
}

void undoTiff(std::string& data, size_t rowBytes, size_t colors, int bits) {
    uint8_t* bytes = reinterpret_cast<uint8_t*>(data.data());
    for (size_t start = 0; start < data.size(); start += rowBytes) {
        const size_t n = std::min(rowBytes, data.size() - start);
        uint8_t* row = bytes + start;
        if (bits == 8) {
            for (size_t i = colors; i < n; ++i) row[i] = static_cast<uint8_t>(row[i] + row[i - colors]);
        } else if (bits == 16) {
            const size_t step = 2 * colors;
            for (size_t i = step; i + 1 < n; i += 2) {
                const unsigned sum = ((row[i] << 8) | row[i + 1]) + ((row[i - step] << 8) | row[i - step + 1]);
                row[i] = static_cast<uint8_t>(sum >> 8);
                row[i + 1] = static_cast<uint8_t>(sum);
            }
        } else {
            // Samples of 1, 2 or 4 bits, packed from the high bits of each byte down.
            const unsigned mask = (1u << bits) - 1;
            const size_t perByte = 8 / static_cast<size_t>(bits);
            auto shiftOf = [&](size_t sample) { return 8 - bits - static_cast<int>(sample % perByte) * bits; };
            for (size_t sample = colors; sample < n * perByte; ++sample) {
                const size_t left = sample - colors;
                const unsigned sum = (row[sample / perByte] >> shiftOf(sample)) + (row[left / perByte] >> shiftOf(left));
                uint8_t& byte = row[sample / perByte];
                byte = static_cast<uint8_t>((byte & ~(mask << shiftOf(sample))) | ((sum & mask) << shiftOf(sample)));
            }
        }
    }
}

}  // namespace

DecodeResult decodeAsciiHex(std::string_view data, std::string& out, size_t maxOutput) {
    const size_t start = out.size();
    int high = -1;  // the first digit of a pair, while the second is awaited
    for (size_t i = 0; i < data.size(); ++i) {
        const uint8_t c = static_cast<uint8_t>(data[i]);
        if (isSpace(c)) continue;
        if (c == '>') {
            // A last digit on its own stands for the high half of a byte.
            if (high >= 0) out += static_cast<char>(high << 4);
            return ended(data, i + 1);
        }
        const int digit = hexDigit(c);
        if (digit < 0) return stopped(i, "a character that is not a hexadecimal digit");
        if (high < 0) {
            high = digit;
            continue;
        }
        if (out.size() - start >= maxOutput) return stopped(i, kTooLarge);
        out += static_cast<char>((high << 4) | digit);
        high = -1;
    }
    return stopped(data.size(), kNoEndMarker);
}

DecodeResult decodeAscii85(std::string_view data, std::string& out, size_t maxOutput) {
    const size_t start = out.size();
    size_t i = 0;
    // Outside PDF the encoding starts with "<~", and some programs write that here too.
    while (i < data.size() && isSpace(static_cast<uint8_t>(data[i]))) ++i;
    if (data.substr(i, 2) == "<~") i += 2;

    uint64_t value = 0;  // the characters of the group so far, as a number in base 85
    int count = 0;
    for (; i < data.size(); ++i) {
        const uint8_t c = static_cast<uint8_t>(data[i]);
        if (isSpace(c)) continue;
        if (c == '~') {
            size_t next = i + 1;
            while (next < data.size() && isSpace(static_cast<uint8_t>(data[next]))) ++next;
            if (next >= data.size()) return stopped(i, kNoEndMarker);
            if (data[next] != '>') return stopped(i, "a character that is not part of ASCII85");
            // A last group of 2 to 4 characters stands for 1 to 3 bytes.
            if (count == 1) return stopped(i, "a last group of one character, which stands for nothing");
            if (count > 1) {
                for (int pad = count; pad < 5; ++pad) value = value * 85 + 84;
                if (value > 0xFFFFFFFFu) return stopped(i, "a group of characters that stands for no four bytes");
                if (out.size() - start + static_cast<size_t>(count - 1) > maxOutput) return stopped(i, kTooLarge);
                appendBigEndian(out, static_cast<uint32_t>(value), static_cast<size_t>(count - 1));
            }
            return ended(data, next + 1);
        }
        if (c == 'z') {
            if (count != 0) return stopped(i, "a z inside a group of characters");
            if (out.size() - start + 4 > maxOutput) return stopped(i, kTooLarge);
            out.append(4, '\0');
            continue;
        }
        if (c < '!' || c > 'u') return stopped(i, "a character that is not part of ASCII85");
        value = value * 85 + (c - '!');
        if (++count < 5) continue;
        if (value > 0xFFFFFFFFu) return stopped(i, "a group of characters that stands for no four bytes");
        if (out.size() - start + 4 > maxOutput) return stopped(i, kTooLarge);
        appendBigEndian(out, static_cast<uint32_t>(value), 4);
        value = 0;
        count = 0;
    }
    return stopped(data.size(), kNoEndMarker);
}

DecodeResult decodeRunLength(std::string_view data, std::string& out, size_t maxOutput) {
    const size_t start = out.size();
    size_t i = 0;
    while (i < data.size()) {
        const size_t length = static_cast<uint8_t>(data[i]);
        if (length == 128) return ended(data, i + 1);
        const size_t count = length < 128 ? length + 1 : 257 - length;
        if (out.size() - start + count > maxOutput) return stopped(i, kTooLarge);
        if (length < 128) {
            // The next `count` bytes as they are.
            const size_t have = std::min(count, data.size() - i - 1);
            out.append(data.data() + i + 1, have);
            if (have < count) return stopped(data.size(), "the data ends inside a run of bytes");
            i += 1 + count;
        } else {
            if (i + 1 >= data.size()) return stopped(data.size(), "the data ends inside a run of bytes");
            out.append(count, data[i + 1]);
            i += 2;
        }
    }
    return stopped(data.size(), kNoEndMarker);
}

DecodeResult decodeLzw(std::string_view data, bool earlyChange, std::string& out, size_t maxOutput) {
    const int kClear = 256, kEnd = 257, kFirstFree = 258, kTableSize = 4096;
    // Each sequence is an earlier one with one more byte after it.
    struct Entry {
        uint16_t prefix;
        uint16_t length;
        uint8_t last, first;
    };
    const std::unique_ptr<Entry[]> table(new Entry[kTableSize]);
    for (int i = 0; i < 256; ++i) table[i] = {0, 1, static_cast<uint8_t>(i), static_cast<uint8_t>(i)};

    const size_t start = out.size();
    const int early = earlyChange ? 1 : 0;
    uint32_t buffer = 0;
    int bits = 0;
    size_t pos = 0;
    int width = 9, next = kFirstFree;
    int previous = -1;  // the code before this one; -1 at the start and after a clear code
    for (;;) {
        const size_t codeStart = pos - static_cast<size_t>(bits + 7) / 8;  // the byte its first bit is in
        while (bits < width) {
            if (pos >= data.size()) return stopped(data.size(), kNoEndMarker);
            buffer = (buffer << 8) | static_cast<uint8_t>(data[pos++]);
            bits += 8;
        }
        const int code = static_cast<int>((buffer >> (bits - width)) & ((1u << width) - 1));
        bits -= width;

        if (code == kEnd) return ended(data, pos);
        if (code == kClear) {
            width = 9;
            next = kFirstFree;
            previous = -1;
            continue;
        }
        // A code may be the very sequence it is about to define: the one
        // before it, followed by that one's own first byte.
        const bool own = previous >= 0 && code == next && next < kTableSize;
        if (code >= next && !own) {
            return stopped(codeStart, previous < 0 && code == next ? "a sequence code where a single byte has to come first"
                                                                  : "a code for a sequence that has not been defined");
        }

        const int source = own ? previous : code;
        const size_t length = table[source].length + (own ? 1u : 0u);
        if (out.size() - start + length > maxOutput) return stopped(codeStart, kTooLarge);
        const size_t at = out.size();
        out.resize(at + length);
        char* end = out.data() + at + length;
        if (own) *--end = static_cast<char>(table[previous].first);
        for (int c = source;; c = table[c].prefix) {
            *--end = static_cast<char>(table[c].last);
            if (table[c].length == 1) break;
        }

        // A full table stays as it is until a clear code.
        if (previous >= 0 && next < kTableSize) {
            table[next] = {static_cast<uint16_t>(previous), static_cast<uint16_t>(table[previous].length + 1),
                           table[source].first, table[previous].first};
            ++next;
            while (width < 12 && next + early >= (1 << width)) ++width;
        }
        previous = code;
    }
}

bool undoPredictor(std::string& data, const PredictorParams& p, std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return false;
    };
    if (p.predictor == 1) return true;
    if (p.predictor != 2 && (p.predictor < 10 || p.predictor > 15)) return fail("a predictor of an unknown kind");
    if (p.colors < 1 || p.colors > 32 || p.columns < 1 || p.columns > (1 << 24)) return fail("predictor settings that are out of range");
    const int bits = p.bitsPerComponent;
    if (bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16) return fail("predictor settings that are out of range");

    const size_t rowBits = static_cast<size_t>(p.colors) * static_cast<size_t>(bits) * static_cast<size_t>(p.columns);
    const size_t rowBytes = (rowBits + 7) / 8;
    if (p.predictor >= 10) {
        undoPng(data, rowBytes, std::max<size_t>(1, (static_cast<size_t>(p.colors) * static_cast<size_t>(bits) + 7) / 8));
    } else {
        undoTiff(data, rowBytes, static_cast<size_t>(p.colors), bits);
    }
    return true;
}

std::string_view undoFilters(std::string_view data, const std::vector<FilterStep>& steps, std::string& storage,
                             std::string& problem) {
    for (const FilterStep& step : steps) {
        std::string unpacked;
        if (step.kind == FilterKind::Unknown) {
            throw NotSupported("the data is packed with " + step.name + ", which minipdf cannot read yet");
        }
        if (step.kind == FilterKind::Flate) {
            const InflateResult result =
                inflateZlib(reinterpret_cast<const uint8_t*>(data.data()), data.size(), unpacked, kMaxUnpacked);
            if (!result.complete) {
                if (problem.empty()) {
                    problem = "its compressed data is damaged " + std::to_string(result.consumed) + " bytes in (" + result.error + ")";
                }
            } else if (result.checksumPresent && !result.checksumOk && problem.empty()) {
                problem = "its compressed data does not match its checksum";
            }
        } else {
            DecodeResult result;
            const char* what = "";
            if (step.kind == FilterKind::Lzw) {
                what = "LZW";
                result = decodeLzw(data, step.earlyChange, unpacked, kMaxUnpacked);
            } else if (step.kind == FilterKind::Ascii85) {
                what = "ASCII85";
                result = decodeAscii85(data, unpacked, kMaxUnpacked);
            } else if (step.kind == FilterKind::AsciiHex) {
                what = "ASCIIHex";
                result = decodeAsciiHex(data, unpacked, kMaxUnpacked);
            } else {
                what = "run-length";
                result = decodeRunLength(data, unpacked, kMaxUnpacked);
            }
            if (!result.complete && problem.empty()) {
                problem = std::string("its ") + what + " data is damaged " + std::to_string(result.consumed) + " bytes in (" +
                          result.error + ")";
            }
        }

        // Only the two compressing filters have predictors.
        if (step.kind == FilterKind::Flate || step.kind == FilterKind::Lzw) {
            std::string why;
            if (!undoPredictor(unpacked, step.predictor, &why)) throw PdfError("the data is stored with " + why);
        }

        storage = std::move(unpacked);
        data = storage;
    }
    return data;
}

}  // namespace minipdf::pdf
