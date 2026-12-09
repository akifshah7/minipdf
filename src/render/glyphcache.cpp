#include "render/glyphcache.h"

#include <cstring>

namespace minipdf {

bool GlyphKey::operator==(const GlyphKey& o) const {
    return unicode == o.unicode && advance == o.advance && style.bold == o.style.bold &&
           style.italic == o.style.italic && style.mono == o.style.mono && a == o.a && b == o.b && c == o.c &&
           d == o.d && grow == o.grow && subX == o.subX && subY == o.subY;
}

size_t GlyphCache::Hash::operator()(const GlyphKey& k) const {
    uint32_t words[8];
    words[0] = static_cast<uint32_t>(k.unicode);
    // +0.0f turns -0 into 0, so that keys that compare equal hash equally.
    const float floats[6] = {k.advance + 0.0f, k.a + 0.0f, k.b + 0.0f, k.c + 0.0f, k.d + 0.0f, k.grow + 0.0f};
    std::memcpy(words + 1, floats, sizeof floats);
    words[7] = (k.style.bold ? 1u : 0u) | (k.style.italic ? 2u : 0u) | (k.style.mono ? 4u : 0u) |
               (static_cast<uint32_t>(k.subX) << 8) | (static_cast<uint32_t>(k.subY) << 16);
    uint64_t h = 1469598103934665603ull;  // FNV-1a
    for (uint32_t w : words) {
        h ^= w;
        h *= 1099511628211ull;
    }
    return static_cast<size_t>(h);
}

void GlyphCache::addOutline(Rasterizer& r, const GlyphKey& key, double ox, double oy) {
    // Glyph shapes are in thousandths of an em.
    const Matrix m{key.a * 0.001, key.b * 0.001, key.c * 0.001, key.d * 0.001, ox, oy};
    if (key.unicode != 0) font::addBuiltinGlyph(r, key.unicode, key.advance, key.style, m, key.grow);
    else font::addMissingGlyph(r, key.advance, m);
}

const GlyphBitmap& GlyphCache::get(const GlyphKey& key) {
    auto found = map_.find(key);
    if (found != map_.end()) {
        ++hits_;
        return found->second;
    }
    ++misses_;
    if (bytes_ > kMaxBytes) {
        map_.clear();
        bytes_ = 0;
    }

    GlyphBitmap bitmap;
    rasterizer_.clear();
    addOutline(rasterizer_, key, static_cast<double>(key.subX) / kSubPositions,
               static_cast<double>(key.subY) / kSubPositions);
    if (!rasterizer_.empty()) {
        int x0, y0, x1, y1;
        rasterizer_.bounds(x0, y0, x1, y1);
        bitmap.left = x0;
        bitmap.top = y0;
        bitmap.w = x1 - x0;
        bitmap.h = y1 - y0;
        bitmap.coverage.assign(static_cast<size_t>(bitmap.w) * bitmap.h, 0);
        rasterizer_.begin(x0, y0, x1, y1);
        int y, x, n;
        const uint8_t* coverage;
        while (rasterizer_.nextRow(y, x, coverage, n)) {
            std::memcpy(bitmap.coverage.data() + static_cast<size_t>(y - y0) * bitmap.w + (x - x0), coverage,
                        static_cast<size_t>(n));
        }
    }
    bytes_ += bitmap.coverage.size() + sizeof(GlyphBitmap) + sizeof(GlyphKey);
    return map_.emplace(key, std::move(bitmap)).first->second;
}

}  // namespace minipdf
