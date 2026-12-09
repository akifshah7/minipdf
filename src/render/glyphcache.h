#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "font/builtin.h"
#include "render/raster.h"

namespace minipdf {

// Coverage of one glyph, to be placed with its top-left corner at
// (origin.x + left, origin.y + top).
struct GlyphBitmap {
    int left = 0, top = 0, w = 0, h = 0;
    std::vector<uint8_t> coverage;
};

// What decides how a glyph looks on screen. Two glyphs with equal keys have
// identical pixels.
struct GlyphKey {
    char32_t unicode = 0;     // 0 draws the missing-glyph box
    float advance = 0;        // thousandths of an em
    font::Style style;
    float a = 0, b = 0, c = 0, d = 0;  // em to device pixels
    float grow = 0;                    // pixels added to the pen, for outlined text
    uint8_t subX = 0, subY = 0;        // quarter-pixel position of the origin

    bool operator==(const GlyphKey& o) const;
};

// Rasterized glyphs, kept so that a page of text is mostly copying. Text uses
// few sizes and angles, so the same key comes up again and again, also on the
// next page.
class GlyphCache {
public:
    static const int kSubPositions = 4;

    const GlyphBitmap& get(const GlyphKey& key);

    // Builds the glyph's outline in `r` at the origin (ox, oy).
    static void addOutline(Rasterizer& r, const GlyphKey& key, double ox, double oy);

    size_t entries() const { return map_.size(); }
    size_t bytes() const { return bytes_; }
    size_t hits() const { return hits_; }
    size_t misses() const { return misses_; }

private:
    struct Hash {
        size_t operator()(const GlyphKey& k) const;
    };
    static const size_t kMaxBytes = 32u << 20;

    std::unordered_map<GlyphKey, GlyphBitmap, Hash> map_;
    Rasterizer rasterizer_;
    size_t bytes_ = 0, hits_ = 0, misses_ = 0;
};

}  // namespace minipdf
