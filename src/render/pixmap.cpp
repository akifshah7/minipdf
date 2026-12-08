#include "render/pixmap.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

namespace minipdf {

namespace {

inline uint32_t blend(uint32_t dst, uint32_t src, uint32_t a) {
    const uint32_t ia = 255 - a;
    // Red and blue together, then green; each product is divided by 255 with rounding.
    uint32_t rb = (src & 0xFF00FF) * a + (dst & 0xFF00FF) * ia + 0x800080;
    rb = ((rb + ((rb >> 8) & 0xFF00FF)) >> 8) & 0xFF00FF;
    uint32_t g = (src & 0x00FF00) * a + (dst & 0x00FF00) * ia + 0x008000;
    g = ((g + ((g >> 8) & 0x00FF00)) >> 8) & 0x00FF00;
    return 0xFF000000 | rb | g;
}

uint32_t crc32(uint32_t crc, const uint8_t* data, size_t n) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < n; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

void putBig32(std::string& out, uint32_t v) {
    out += static_cast<char>(v >> 24);
    out += static_cast<char>(v >> 16);
    out += static_cast<char>(v >> 8);
    out += static_cast<char>(v);
}

void putChunk(std::string& out, const char type[4], const std::string& body) {
    putBig32(out, static_cast<uint32_t>(body.size()));
    std::string typed(type, 4);
    typed += body;
    out += typed;
    putBig32(out, crc32(0, reinterpret_cast<const uint8_t*>(typed.data()), typed.size()));
}

// PNG with the pixel data in uncompressed ("stored") deflate blocks.
std::string encodePng(const Pixmap& p) {
    std::string raw;
    raw.reserve(static_cast<size_t>(p.h) * (static_cast<size_t>(p.w) * 3 + 1));
    for (int y = 0; y < p.h; ++y) {
        raw += '\0';  // filter: none
        const uint32_t* row = p.px.data() + static_cast<size_t>(y) * p.w;
        for (int x = 0; x < p.w; ++x) {
            raw += static_cast<char>(row[x] >> 16);
            raw += static_cast<char>(row[x] >> 8);
            raw += static_cast<char>(row[x]);
        }
    }

    std::string z = "\x78\x01";
    uint32_t s1 = 1, s2 = 0;  // Adler-32
    size_t pos = 0;
    do {
        const size_t n = std::min<size_t>(raw.size() - pos, 65535);
        const bool last = pos + n == raw.size();
        z += static_cast<char>(last ? 1 : 0);
        z += static_cast<char>(n & 0xFF);
        z += static_cast<char>(n >> 8);
        z += static_cast<char>(~n & 0xFF);
        z += static_cast<char>((~n >> 8) & 0xFF);
        z.append(raw, pos, n);
        for (size_t i = pos; i < pos + n; ++i) {
            s1 = (s1 + static_cast<uint8_t>(raw[i])) % 65521;
            s2 = (s2 + s1) % 65521;
        }
        pos += n;
    } while (pos < raw.size());
    putBig32(z, (s2 << 16) | s1);

    std::string out = "\x89PNG\r\n\x1a\n";
    std::string header;
    putBig32(header, static_cast<uint32_t>(p.w));
    putBig32(header, static_cast<uint32_t>(p.h));
    header += '\x08';  // bits per channel
    header += '\x02';  // colour type: RGB
    header.append(3, '\0');
    putChunk(out, "IHDR", header);
    putChunk(out, "IDAT", z);
    putChunk(out, "IEND", "");
    return out;
}

std::string encodePpm(const Pixmap& p) {
    std::string out = "P6\n" + std::to_string(p.w) + " " + std::to_string(p.h) + "\n255\n";
    out.reserve(out.size() + p.px.size() * 3);
    for (uint32_t v : p.px) {
        out += static_cast<char>(v >> 16);
        out += static_cast<char>(v >> 8);
        out += static_cast<char>(v);
    }
    return out;
}

}  // namespace

Pixmap::Pixmap(int width, int height, uint32_t color)
    : w(std::max(width, 0)), h(std::max(height, 0)), px(static_cast<size_t>(w) * h, color) {}

void Pixmap::fill(uint32_t color) { std::fill(px.begin(), px.end(), color); }

void Pixmap::fillRect(int x0, int y0, int x1, int y1, uint32_t color) {
    x0 = std::max(x0, 0);
    y0 = std::max(y0, 0);
    x1 = std::min(x1, w);
    y1 = std::min(y1, h);
    for (int y = y0; y < y1; ++y) {
        uint32_t* row = px.data() + static_cast<size_t>(y) * w;
        std::fill(row + x0, row + std::max(x0, x1), color);
    }
}

void Pixmap::blendRow(int y, int x, const uint8_t* coverage, int n, uint32_t color) {
    if (y < 0 || y >= h) return;
    const int from = x < 0 ? -x : 0;
    if (x + n > w) n = w - x;
    uint32_t* row = px.data() + static_cast<size_t>(y) * w;
    for (int i = from; i < n; ++i) {
        const uint32_t a = coverage[i];
        if (a == 0) continue;
        uint32_t& pixel = row[x + i];
        pixel = a == 255 ? (0xFF000000 | color) : blend(pixel, color, a);
    }
}

void Pixmap::blendMask(int x, int y, int maskW, int maskH, const uint8_t* coverage, uint32_t color) {
    for (int r = 0; r < maskH; ++r) blendRow(y + r, x, coverage + static_cast<size_t>(r) * maskW, maskW, color);
}

void Pixmap::blit(const Pixmap& src, int dx, int dy) {
    const int x0 = std::max(dx, 0), x1 = std::min(dx + src.w, w);
    if (x1 <= x0) return;
    for (int y = std::max(dy, 0); y < std::min(dy + src.h, h); ++y) {
        std::memcpy(px.data() + static_cast<size_t>(y) * w + x0,
                    src.px.data() + static_cast<size_t>(y - dy) * src.w + (x0 - dx),
                    static_cast<size_t>(x1 - x0) * sizeof(uint32_t));
    }
}

std::string Pixmap::encode(bool ppm) const { return ppm ? encodePpm(*this) : encodePng(*this); }

bool Pixmap::save(const std::string& path, std::string* error) const {
    const bool ppm = path.size() >= 4 && path.compare(path.size() - 4, 4, ".ppm") == 0;
    const std::string bytes = encode(ppm);
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        if (error) *error = "cannot write " + path + ": " + std::strerror(errno);
        return false;
    }
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    const bool closed = std::fclose(f) == 0;
    if (!ok || !closed) {
        if (error) *error = "cannot write " + path + ": " + std::strerror(errno);
        return false;
    }
    return true;
}

}  // namespace minipdf
