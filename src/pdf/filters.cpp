#include "pdf/filters.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace minipdf::pdf {

namespace {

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
    const size_t step = colors * (bits == 16 ? 2 : 1);
    for (size_t start = 0; start < data.size(); start += rowBytes) {
        const size_t n = std::min(rowBytes, data.size() - start);
        uint8_t* row = bytes + start;
        if (bits == 8) {
            for (size_t i = step; i < n; ++i) row[i] = static_cast<uint8_t>(row[i] + row[i - step]);
        } else {
            for (size_t i = step; i + 1 < n; i += 2) {
                const unsigned sum = ((row[i] << 8) | row[i + 1]) + ((row[i - step] << 8) | row[i - step + 1]);
                row[i] = static_cast<uint8_t>(sum >> 8);
                row[i + 1] = static_cast<uint8_t>(sum);
            }
        }
    }
}

}  // namespace

bool undoPredictor(std::string& data, const PredictorParams& p, std::string* error, bool* notHandled) {
    if (notHandled) *notHandled = false;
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
        return true;
    }
    if (bits < 8) {
        if (notHandled) *notHandled = true;
        return fail("a TIFF predictor on samples smaller than a byte, which minipdf cannot read yet");
    }
    undoTiff(data, rowBytes, static_cast<size_t>(p.colors), bits);
    return true;
}

}  // namespace minipdf::pdf
