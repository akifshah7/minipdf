#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "font/builtin.h"
#include "font/truetype.h"
#include "render/raster.h"

namespace minipdf {

// Coverage of one glyph, to be placed with its top-left corner at
// (origin.x + left, origin.y + top).
struct GlyphBitmap {
    int left = 0, top = 0, w = 0, h = 0;
    std::vector<uint8_t> coverage;
    // Set for a glyph too large to keep: a font program can put its points
    // any distance from the origin. It has no coverage here and is to be
    // drawn where it goes, clipped to what it is drawn on.
    bool tooLarge = false;
};

// What decides how a glyph looks on screen. Two glyphs with equal keys have
// identical pixels.
struct GlyphKey {
    // A glyph of a font program in the file: the program's number
    // (TrueType::id) and the glyph's number in it. With `program` 0 the
    // glyph is one of the built-in font, which the next three fields name;
    // they are left alone for a program's glyph.
    uint32_t program = 0;
    uint32_t glyph = 0;
    char32_t unicode = 0;     // 0 draws the missing-glyph box
    float advance = 0;        // thousandths of an em
    font::Style style;
    float a = 0, b = 0, c = 0, d = 0;  // em to device pixels
    // For outlined text. Of the built-in font: pixels added to the pen.
    // Of a program: half the width in pixels of a line drawn along the
    // outline, which is then what the glyph is, not its filled shape.
    float grow = 0;
    uint8_t subX = 0, subY = 0;        // quarter-pixel position of the origin

    bool operator==(const GlyphKey& o) const;
};

// Rasterized glyphs, kept so that a page of text is mostly copying. Text uses
// few sizes and angles, so the same key comes up again and again, also on the
// next page.
class GlyphCache {
public:
    static const int kSubPositions = 4;
    // The widest and tallest glyph that is kept, in pixels.
    static const int kMaxSide = 1024;

    // `program` is the font program a key with a program number is of. The
    // cache does not keep it: only a glyph that is not yet here is read.
    const GlyphBitmap& get(const GlyphKey& key, const font::TrueType* program = nullptr);

    // Builds the glyph's outline in `r` at the origin (ox, oy). A glyph
    // that the program cannot give adds nothing.
    static void addOutline(Rasterizer& r, const GlyphKey& key, const font::TrueType* program, double ox, double oy);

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
