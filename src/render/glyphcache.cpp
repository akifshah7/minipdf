#include "render/glyphcache.h"

#include <cstring>

#include "render/flatten.h"

namespace minipdf {

bool GlyphKey::operator==(const GlyphKey& o) const {
    return program == o.program && glyph == o.glyph && unicode == o.unicode && advance == o.advance && style.bold == o.style.bold &&
           style.italic == o.style.italic && style.mono == o.style.mono && a == o.a && b == o.b && c == o.c &&
           d == o.d && grow == o.grow && subX == o.subX && subY == o.subY;
}

size_t GlyphCache::Hash::operator()(const GlyphKey& k) const {
    uint32_t words[10];
    words[8] = k.program;
    words[9] = k.glyph;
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

void GlyphCache::addOutline(Rasterizer& r, const GlyphKey& key, const font::TrueType* program, double ox, double oy) {
    if (key.program != 0) {
        font::TrueType::Glyph glyph;
        if (!program || !program->glyph(static_cast<int>(key.glyph), glyph) || glyph.outline.empty()) return;
        // A program's shapes are in its own units, so many to the em.
        const double unit = 1.0 / program->unitsPerEm();
        const Matrix m{key.a * unit, key.b * unit, key.c * unit, key.d * unit, ox, oy};
        if (key.grow > 0) strokeOutline(r, glyph.outline, m, 2.0 * key.grow);
        else fillOutline(r, glyph.outline, m);
        return;
    }
    // The built-in font's shapes are in thousandths of an em.
    const Matrix m{key.a * 0.001, key.b * 0.001, key.c * 0.001, key.d * 0.001, ox, oy};
    if (key.unicode != 0) font::addBuiltinGlyph(r, key.unicode, key.advance, key.style, m, key.grow);
    else font::addMissingGlyph(r, key.advance, m);
}

const GlyphBitmap& GlyphCache::get(const GlyphKey& key, const font::TrueType* program) {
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
    addOutline(rasterizer_, key, program, static_cast<double>(key.subX) / kSubPositions,
               static_cast<double>(key.subY) / kSubPositions);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (!rasterizer_.empty()) rasterizer_.bounds(x0, y0, x1, y1);
    if (x1 - x0 > kMaxSide || y1 - y0 > kMaxSide) {
        bitmap.tooLarge = true;
    } else if (!rasterizer_.empty()) {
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
