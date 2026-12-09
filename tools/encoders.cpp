#include "encoders.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <unordered_map>

#include "deflate.h"

namespace pdfwriter {

std::string asciiHexEncode(const std::string& data) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < data.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(data[i]);
        out += digits[c >> 4];
        out += digits[c & 15];
        if (i % 32 == 31) out += '\n';
    }
    return out + ">";
}

std::string ascii85Encode(const std::string& data) {
    std::string out;
    size_t column = 0;
    auto put = [&](char c) {
        out += c;
        if (++column == 75) {
            out += '\n';
            column = 0;
        }
    };
    for (size_t i = 0; i < data.size(); i += 4) {
        const size_t n = std::min<size_t>(4, data.size() - i);
        uint32_t value = 0;
        for (size_t k = 0; k < 4; ++k) value = (value << 8) | (k < n ? static_cast<unsigned char>(data[i + k]) : 0);
        if (value == 0 && n == 4) {
            put('z');
            continue;
        }
        char group[5];
        for (int k = 4; k >= 0; --k) {
            group[k] = static_cast<char>('!' + value % 85);
            value /= 85;
        }
        // A last group of n bytes is written as n + 1 characters.
        for (size_t k = 0; k < n + 1; ++k) put(group[k]);
    }
    return out + "~>";
}

std::string runLengthEncode(const std::string& data) {
    std::string out;
    size_t i = 0;
    while (i < data.size()) {
        size_t run = 1;
        while (i + run < data.size() && run < 128 && data[i + run] == data[i]) ++run;
        if (run >= 2) {
            out += static_cast<char>(257 - run);
            out += data[i];
            i += run;
            continue;
        }
        // Bytes as they are, up to the next run that is worth its two bytes.
        size_t end = i + 1;
        while (end < data.size() && end - i < 128) {
            if (end + 2 < data.size() && data[end] == data[end + 1] && data[end] == data[end + 2]) break;
            ++end;
        }
        out += static_cast<char>(end - i - 1);
        out.append(data, i, end - i);
        i = end;
    }
    return out + '\x80';
}

std::string lzwEncode(const std::string& data, bool earlyChange, bool clearWhenFull) {
    const int kClear = 256, kEnd = 257, kFirstFree = 258, kTableSize = 4096;
    std::string out;
    uint32_t buffer = 0;
    int bits = 0;
    int written = 0;  // codes since the last clear code
    auto emit = [&](int code) {
        // The reader defines a sequence with every code it reads but the
        // first after a clear, and the width of a code goes by how many it
        // has defined by then.
        const int defined = std::min(kTableSize, kFirstFree + std::max(0, written - 1));
        int width = 9;
        while (width < 12 && defined + (earlyChange ? 1 : 0) >= (1 << width)) ++width;
        buffer = (buffer << width) | static_cast<uint32_t>(code);
        bits += width;
        while (bits >= 8) {
            out += static_cast<char>(buffer >> (bits - 8));
            bits -= 8;
        }
        written = code == kClear ? 0 : written + 1;
    };

    std::unordered_map<uint32_t, int> table;  // a sequence's code and the byte after it -> the longer sequence's code
    int next = kFirstFree;
    emit(kClear);
    if (!data.empty()) {
        int current = static_cast<unsigned char>(data[0]);
        for (size_t i = 1; i < data.size(); ++i) {
            const int c = static_cast<unsigned char>(data[i]);
            const uint32_t key = (static_cast<uint32_t>(current) << 8) | static_cast<uint32_t>(c);
            const auto known = table.find(key);
            if (known != table.end()) {
                current = known->second;
                continue;
            }
            emit(current);
            current = c;
            if (next < kTableSize) table[key] = next++;
            // The last two codes are left unused, as most programs leave them.
            if (clearWhenFull && next >= kTableSize - 2) {
                emit(kClear);
                table.clear();
                next = kFirstFree;
            }
        }
        emit(current);
    }
    emit(kEnd);
    if (bits > 0) out += static_cast<char>(buffer << (8 - bits));
    return out;
}

size_t Filter::rowBytes() const {
    return (static_cast<size_t>(colors) * static_cast<size_t>(bitsPerComponent) * static_cast<size_t>(columns) + 7) / 8;
}

const char* Filter::name() const {
    switch (kind) {
        case Kind::Flate: return "FlateDecode";
        case Kind::Lzw: return "LZWDecode";
        case Kind::Ascii85: return "ASCII85Decode";
        case Kind::AsciiHex: return "ASCIIHexDecode";
        case Kind::RunLength: return "RunLengthDecode";
    }
    return "";
}

namespace {

// One row with one PNG filter (0 none, 1 left, 2 up, 3 average, 4 Paeth).
// `above` is the row before it, or null for the first row.
std::string pngRow(const unsigned char* row, const unsigned char* above, size_t n, size_t pixelBytes, int type) {
    std::string out;
    for (size_t i = 0; i < n; ++i) {
        const int left = i >= pixelBytes ? row[i - pixelBytes] : 0;
        const int up = above ? above[i] : 0;
        const int upLeft = above && i >= pixelBytes ? above[i - pixelBytes] : 0;
        int predicted = 0;
        if (type == 1) predicted = left;
        else if (type == 2) predicted = up;
        else if (type == 3) predicted = (left + up) / 2;
        else if (type == 4) {
            const int p = left + up - upLeft;
            const int a = std::abs(p - left), b = std::abs(p - up), c = std::abs(p - upLeft);
            predicted = a <= b && a <= c ? left : (b <= c ? up : upLeft);
        }
        out += static_cast<char>(row[i] - predicted);
    }
    return out;
}

std::string tiffRow(const unsigned char* row, size_t n, size_t colors, int bits) {
    std::string out(reinterpret_cast<const char*>(row), n);
    if (bits == 8) {
        for (size_t i = colors; i < n; ++i) out[i] = static_cast<char>(row[i] - row[i - colors]);
    } else if (bits == 16) {
        const size_t step = 2 * colors;
        for (size_t i = step; i + 1 < n; i += 2) {
            const unsigned difference = ((row[i] << 8) | row[i + 1]) - ((row[i - step] << 8) | row[i - step + 1]);
            out[i] = static_cast<char>(difference >> 8);
            out[i + 1] = static_cast<char>(difference);
        }
    } else {
        // Samples of 1, 2 or 4 bits, packed from the high bits of each byte down.
        const unsigned mask = (1u << bits) - 1;
        const size_t perByte = 8 / static_cast<size_t>(bits);
        auto sampleAt = [&](size_t s) { return (row[s / perByte] >> (8 - bits - static_cast<int>(s % perByte) * bits)) & mask; };
        for (size_t s = colors; s < n * perByte; ++s) {
            const int shift = 8 - bits - static_cast<int>(s % perByte) * bits;
            const unsigned difference = (sampleAt(s) - sampleAt(s - colors)) & mask;
            out[s / perByte] = static_cast<char>((static_cast<unsigned char>(out[s / perByte]) & ~(mask << shift)) | (difference << shift));
        }
    }
    return out;
}

}  // namespace

std::string applyPredictor(const std::string& data, const Filter& filter) {
    if (filter.predictor == 1) return data;
    const size_t rowBytes = std::max<size_t>(1, filter.rowBytes());
    const size_t pixelBytes =
        std::max<size_t>(1, (static_cast<size_t>(filter.colors) * static_cast<size_t>(filter.bitsPerComponent) + 7) / 8);
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(data.data());
    std::string out;
    for (size_t start = 0; start < data.size(); start += rowBytes) {
        const size_t n = std::min(rowBytes, data.size() - start);
        const unsigned char* row = bytes + start;
        if (filter.predictor == 2) {
            out += tiffRow(row, n, static_cast<size_t>(filter.colors), filter.bitsPerComponent);
            continue;
        }
        const unsigned char* above = start >= rowBytes ? row - rowBytes : nullptr;
        int type = filter.predictor - 10;
        std::string best = pngRow(row, above, n, pixelBytes, std::min(type, 4));
        if (filter.predictor == 15) {
            // The filter that leaves the smallest differences, as PNG writers choose it.
            auto weight = [](const std::string& s) {
                long sum = 0;
                for (char c : s) sum += std::abs(static_cast<int>(static_cast<signed char>(c)));
                return sum;
            };
            type = 4;
            for (int candidate = 3; candidate >= 0; --candidate) {
                const std::string tried = pngRow(row, above, n, pixelBytes, candidate);
                if (weight(tried) < weight(best)) {
                    best = tried;
                    type = candidate;
                }
            }
        }
        out += static_cast<char>(type);
        out += best;
    }
    return out;
}

PackedStream pack(const std::string& data, const std::vector<Filter>& filters) {
    PackedStream packed;
    packed.data = data;
    if (filters.empty()) return packed;
    for (size_t i = filters.size(); i-- > 0;) {
        const Filter& f = filters[i];
        switch (f.kind) {
            case Filter::Kind::Flate: packed.data = deflate(applyPredictor(packed.data, f)); break;
            case Filter::Kind::Lzw: packed.data = lzwEncode(applyPredictor(packed.data, f), f.earlyChange); break;
            case Filter::Kind::Ascii85: packed.data = ascii85Encode(packed.data); break;
            case Filter::Kind::AsciiHex: packed.data = asciiHexEncode(packed.data); break;
            case Filter::Kind::RunLength: packed.data = runLengthEncode(packed.data); break;
        }
    }

    // The settings a reader needs for each filter, when any has some.
    std::vector<std::string> settings;
    bool any = false;
    for (const Filter& f : filters) {
        std::string s;
        const bool compresses = f.kind == Filter::Kind::Flate || f.kind == Filter::Kind::Lzw;
        if (compresses && f.predictor != 1) {
            s += "/Predictor " + std::to_string(f.predictor);
            if (f.colors != 1) s += " /Colors " + std::to_string(f.colors);
            if (f.bitsPerComponent != 8) s += " /BitsPerComponent " + std::to_string(f.bitsPerComponent);
            s += " /Columns " + std::to_string(f.columns);
        }
        if (f.kind == Filter::Kind::Lzw && !f.earlyChange) s += std::string(s.empty() ? "" : " ") + "/EarlyChange 0";
        any = any || !s.empty();
        settings.push_back(s.empty() ? "null" : "<< " + s + " >>");
    }
    if (filters.size() == 1) {
        packed.entries = std::string("/Filter /") + filters[0].name();
        if (any) packed.entries += " /DecodeParms " + settings[0];
        return packed;
    }
    std::string names, parms;
    for (size_t i = 0; i < filters.size(); ++i) {
        names += std::string(i ? " /" : "/") + filters[i].name();
        parms += (i ? " " : "") + settings[i];
    }
    packed.entries = "/Filter [" + names + "]";
    if (any) packed.entries += " /DecodeParms [" + parms + "]";
    return packed;
}

bool parseFilters(const std::string& text, std::vector<Filter>& out, std::string* error) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    out.clear();
    size_t at = 0;
    while (at <= text.size()) {
        const size_t comma = std::min(text.find(',', at), text.size());
        const std::string item = text.substr(at, comma - at);
        at = comma + 1;

        const size_t colon = std::min(item.find(':'), item.size());
        const std::string name = item.substr(0, colon);
        Filter f;
        if (name == "flate") f.kind = Filter::Kind::Flate;
        else if (name == "lzw") f.kind = Filter::Kind::Lzw;
        else if (name == "a85") f.kind = Filter::Kind::Ascii85;
        else if (name == "hex") f.kind = Filter::Kind::AsciiHex;
        else if (name == "rl") f.kind = Filter::Kind::RunLength;
        else return fail("there is no filter called \"" + name + "\"; the filters are flate, lzw, a85, hex and rl");

        size_t from = colon;
        while (from < item.size()) {
            const size_t end = std::min(item.find(':', from + 1), item.size());
            const std::string option = item.substr(from + 1, end - from - 1);
            from = end;
            const bool compresses = f.kind == Filter::Kind::Flate || f.kind == Filter::Kind::Lzw;
            if (option == "png" && compresses) {
                // Rows of 32 bytes, each with the PNG filter that suits it.
                f.predictor = 15;
                f.columns = 32;
            } else if (option == "tiff" && compresses) {
                // Rows of 16 samples of three bytes.
                f.predictor = 2;
                f.colors = 3;
                f.columns = 16;
            } else if (option == "late" && f.kind == Filter::Kind::Lzw) {
                f.earlyChange = false;
            } else {
                return fail("\"" + name + "\" has no option \"" + option +
                            "\"; flate and lzw take :png or :tiff, and lzw takes :late");
            }
        }
        out.push_back(f);
    }
    return true;
}

}  // namespace pdfwriter
