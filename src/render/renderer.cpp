#include "render/renderer.h"

#include <algorithm>
#include <cmath>

#include "font/metrics.h"

namespace minipdf {

namespace {

// Glyphs up to this size are kept in the glyph cache. Larger ones are rare
// and big, so they are drawn straight onto the page, clipped to it.
const double kMaxCachedEmPx = 256;

// The coverage of something to paint: `w` values a row for the pixels from
// (x, y) on.
struct Coverage {
    int x = 0, y = 0, w = 0, h = 0;
    const uint8_t* data = nullptr;
};

// Gives the coverage of glyphs at their place on a pixmap.
class GlyphPainter {
public:
    GlyphPainter(GlyphCache& cache, int width, int height) : cache_(cache), width_(width), height_(height) {}

    // The glyph with its origin at `origin`; `program` is the font program
    // of a key that names a glyph of one. The coverage stays good until
    // the next call with the same `slot` (0 or 1). Empty when the glyph
    // cannot touch the pixmap or has no shape.
    Coverage glyph(GlyphKey key, Point origin, const font::TrueType* program = nullptr, int slot = 0) {
        const double emPx = std::max(std::hypot(key.a, key.b), std::hypot(key.c, key.d));
        if (!std::isfinite(emPx) || emPx <= 0 || !std::isfinite(origin.x) || !std::isfinite(origin.y)) return {};
        // Far beyond any pixmap; and it keeps the position inside an int.
        if (std::fabs(origin.x) > 1e7 || std::fabs(origin.y) > 1e7) return {};
        if (key.program == 0) {
            // Skip glyphs that cannot touch the pixmap. Two ems covers any
            // glyph of the built-in font. (A program may put a glyph's
            // points anywhere, so for those the glyph itself is looked at.)
            const double reach = 2 * emPx + 2 + std::fabs(key.grow);
            if (origin.x < -reach || origin.y < -reach || origin.x > width_ + reach || origin.y > height_ + reach) return {};
        }
        if (emPx > kMaxCachedEmPx) return direct(key, origin, program, slot);

        // Round the origin to a quarter pixel; the fraction is part of the key.
        const int steps = GlyphCache::kSubPositions;
        double fx = std::floor(origin.x), fy = std::floor(origin.y);
        int subX = static_cast<int>((origin.x - fx) * steps + 0.5);
        int subY = static_cast<int>((origin.y - fy) * steps + 0.5);
        if (subX == steps) {
            subX = 0;
            fx += 1;
        }
        if (subY == steps) {
            subY = 0;
            fy += 1;
        }
        key.subX = static_cast<uint8_t>(subX);
        key.subY = static_cast<uint8_t>(subY);
        const GlyphBitmap& bitmap = cache_.get(key, program);
        if (bitmap.tooLarge) return direct(key, origin, program, slot);
        if (bitmap.w == 0) return {};
        return {static_cast<int>(fx) + bitmap.left, static_cast<int>(fy) + bitmap.top, bitmap.w, bitmap.h,
                bitmap.coverage.data()};
    }

    // The outline of the glyph, `lineWidth` pixels wide. For the built-in
    // font: what the shape drawn with a pen half a line width thicker
    // covers and the shape drawn with one as much thinner does not. For a
    // program's glyph: a line drawn along its outline.
    Coverage outline(GlyphKey key, Point origin, double lineWidth, const font::TrueType* program = nullptr) {
        // In steps of an eighth of a pixel, so that the cache sees few widths.
        // A line wider than the type is tall fills the glyph in and its
        // surroundings whatever its width, so it is drawn no wider: a file
        // can ask for any width, and the outline's pixels have to be held.
        const double emPx = std::max(std::hypot(key.a, key.b), std::hypot(key.c, key.d));
        if (!std::isfinite(lineWidth) || !std::isfinite(emPx)) return {};
        const double width = std::min(lineWidth, std::max(1.0, emPx));
        const float half = static_cast<float>(std::max(1.0, std::round(width * 4)) / 8);
        key.grow = half;
        const Coverage outer = glyph(key, origin, program, 0);
        if (outer.w == 0 || key.program != 0) return outer;
        key.grow = -half;
        const Coverage inner = glyph(key, origin, nullptr, 1);
        outline_.assign(outer.data, outer.data + static_cast<size_t>(outer.w) * outer.h);
        for (int row = std::max(inner.y, outer.y); row < std::min(inner.y + inner.h, outer.y + outer.h); ++row) {
            for (int col = std::max(inner.x, outer.x); col < std::min(inner.x + inner.w, outer.x + outer.w); ++col) {
                uint8_t& value = outline_[static_cast<size_t>(row - outer.y) * outer.w + (col - outer.x)];
                const uint8_t inside = inner.data[static_cast<size_t>(row - inner.y) * inner.w + (col - inner.x)];
                value = static_cast<uint8_t>(value > inside ? value - inside : 0);
            }
        }
        return {outer.x, outer.y, outer.w, outer.h, outline_.data()};
    }

private:
    // The glyph drawn for this place only, and only the part on the pixmap.
    Coverage direct(const GlyphKey& key, Point origin, const font::TrueType* program, int slot) {
        direct_.clear();
        direct_.setBand(0, height_);
        GlyphCache::addOutline(direct_, key, program, origin.x, origin.y);
        if (direct_.empty()) return {};
        int x0, y0, x1, y1;
        direct_.bounds(x0, y0, x1, y1);
        x0 = std::max(x0, 0);
        y0 = std::max(y0, 0);
        x1 = std::min(x1, width_);
        y1 = std::min(y1, height_);
        if (x1 <= x0 || y1 <= y0) return {};
        std::vector<uint8_t>& buffer = large_[slot];
        buffer.assign(static_cast<size_t>(x1 - x0) * static_cast<size_t>(y1 - y0), 0);
        direct_.begin(x0, y0, x1, y1);
        int y, x, n;
        const uint8_t* coverage;
        while (direct_.nextRow(y, x, coverage, n)) {
            std::copy(coverage, coverage + n, buffer.data() + static_cast<size_t>(y - y0) * (x1 - x0) + (x - x0));
        }
        return {x0, y0, x1 - x0, y1 - y0, buffer.data()};
    }

    GlyphCache& cache_;
    int width_, height_;
    Rasterizer direct_;
    std::vector<uint8_t> large_[2], outline_;
};

// Paints coverage in a colour, through a clipping mask when there is one:
// a value for each pixel of the pixmap.
void paint(Pixmap& dst, const Coverage& c, uint32_t color, const std::vector<uint8_t>* mask, std::vector<uint8_t>& scratch) {
    if (c.w == 0) return;
    if (!mask) {
        dst.blendMask(c.x, c.y, c.w, c.h, c.data, color);
        return;
    }
    const int x0 = std::max(c.x, 0), x1 = std::min(c.x + c.w, dst.w);
    if (x1 <= x0) return;
    scratch.resize(static_cast<size_t>(x1 - x0));
    for (int y = std::max(c.y, 0); y < std::min(c.y + c.h, dst.h); ++y) {
        const uint8_t* row = c.data + static_cast<size_t>(y - c.y) * c.w + (x0 - c.x);
        const uint8_t* clip = mask->data() + static_cast<size_t>(y) * dst.w + x0;
        for (int i = 0; i < x1 - x0; ++i) scratch[static_cast<size_t>(i)] = static_cast<uint8_t>((row[i] * clip[i] + 127) / 255);
        dst.blendRow(y, x0, scratch.data(), x1 - x0, color);
    }
}

GlyphKey keyFor(const pdf::TextRun& run, const Matrix& toDevice) {
    const Matrix em = Matrix{run.a, run.b, run.c, run.d, 0, 0}.then(Matrix{toDevice.a, toDevice.b, toDevice.c, toDevice.d, 0, 0});
    GlyphKey key;
    key.style = run.font->style;
    key.a = static_cast<float>(em.a);
    key.b = static_cast<float>(em.b);
    key.c = static_cast<float>(em.c);
    key.d = static_cast<float>(em.d);
    return key;
}

// Names the shape of one glyph of a run in a key made by keyFor: the glyph
// of the font's program where it is drawn from that (`program` is then set),
// else the character in the built-in font, or its box for a character that
// has none. False for a glyph with nothing to draw.
bool chooseShape(const pdf::TextRun& run, const pdf::Glyph& g, GlyphKey& key, const font::TrueType*& program) {
    program = g.glyph >= 0 ? run.font->program.get() : nullptr;
    if (program) {
        key.program = program->id();
        key.glyph = static_cast<uint32_t>(g.glyph);
        key.unicode = 0;
        key.advance = 0;
        key.style = {};
        return true;
    }
    if (g.unicode == ' ' || g.unicode == 0xA0) return false;
    key.program = 0;
    key.glyph = 0;
    key.unicode = font::builtinHasGlyph(g.unicode) ? g.unicode : 0;
    key.advance = g.width;
    key.style = run.font->style;
    return true;
}

// The clipping shapes of a display list as masks, each made when it is first
// needed and dropped after its last use.
class ClipMasks {
public:
    ClipMasks(const pdf::DisplayList& list, const Matrix& toDevice, const Pixmap& dst, GlyphPainter& painter)
        : list_(list), toDevice_(toDevice), w_(dst.w), h_(dst.h), painter_(painter) {
        const size_t count = list.clips.size();
        const size_t never = list.runs.size();
        // A shape is needed by the runs clipped to it, and by each shape
        // made within it until that one's own mask exists.
        std::vector<size_t> first(count, never);
        until_.assign(count, 0);
        for (size_t r = 0; r < list.runs.size(); ++r) {
            const int clip = list.runs[r].clip;
            if (clip < 0 || static_cast<size_t>(clip) >= count) continue;
            first[static_cast<size_t>(clip)] = std::min(first[static_cast<size_t>(clip)], r);
            until_[static_cast<size_t>(clip)] = r;
        }
        for (size_t c = count; c-- > 0;) {
            const int parent = list.clips[c].parent;
            if (parent < 0 || static_cast<size_t>(parent) >= c || first[c] == never) continue;
            first[static_cast<size_t>(parent)] = std::min(first[static_cast<size_t>(parent)], first[c]);
            until_[static_cast<size_t>(parent)] = std::max(until_[static_cast<size_t>(parent)], first[c]);
        }
        masks_.resize(count);
    }

    // The mask for a run's clip, or null when the run is not clipped.
    const std::vector<uint8_t>* forRun(size_t runIndex) {
        // Masks that nothing from here on needs give their memory back.
        for (size_t c = 0; c < masks_.size(); ++c) {
            if (!masks_[c].empty() && until_[c] < runIndex) std::vector<uint8_t>().swap(masks_[c]);
        }
        const int clip = list_.runs[runIndex].clip;
        if (clip < 0 || static_cast<size_t>(clip) >= masks_.size()) return nullptr;
        return &mask(static_cast<size_t>(clip));
    }

private:
    const std::vector<uint8_t>& mask(size_t index) {
        std::vector<uint8_t>& mask = masks_[index];
        if (!mask.empty()) return mask;
        mask.assign(static_cast<size_t>(w_) * static_cast<size_t>(h_), 0);
        const pdf::ClipShape& shape = list_.clips[index];
        for (const pdf::TextRun& run : shape.runs) {
            if (!run.font) continue;
            GlyphKey key = keyFor(run, toDevice_);
            for (const pdf::Glyph& g : run.glyphs) {
                const font::TrueType* program = nullptr;
                if (!chooseShape(run, g, key, program)) continue;
                const Coverage c = painter_.glyph(key, toDevice_.apply({g.x, g.y}), program);
                for (int y = std::max(c.y, 0); y < std::min(c.y + c.h, h_); ++y) {
                    for (int x = std::max(c.x, 0); x < std::min(c.x + c.w, w_); ++x) {
                        uint8_t& value = mask[static_cast<size_t>(y) * w_ + x];
                        value = std::max(value, c.data[static_cast<size_t>(y - c.y) * c.w + (x - c.x)]);
                    }
                }
            }
        }
        // Within the shape that was in force before. A parent always comes
        // earlier in the list, so this ends.
        if (shape.parent >= 0 && static_cast<size_t>(shape.parent) < index) {
            const std::vector<uint8_t>& outer = this->mask(static_cast<size_t>(shape.parent));
            for (size_t i = 0; i < mask.size(); ++i) mask[i] = static_cast<uint8_t>((mask[i] * outer[i] + 127) / 255);
        }
        return mask;
    }

    const pdf::DisplayList& list_;
    const Matrix toDevice_;
    int w_, h_;
    GlyphPainter& painter_;
    std::vector<std::vector<uint8_t>> masks_;
    std::vector<size_t> until_;  // the last run that needs each mask
};

}  // namespace

Matrix pageToDevice(const pdf::Document::Page& page, double scale, int* width, int* height) {
    const Rect& box = page.cropBox;
    const double s = scale * page.userUnit;
    if (width) *width = std::max(1, static_cast<int>(std::lround(page.shownWidth() * scale)));
    if (height) *height = std::max(1, static_cast<int>(std::lround(page.shownHeight() * scale)));
    // PDF y runs up and device y runs down, so the unrotated page is flipped.
    switch (page.rotate) {
        case 90: return {0, s, s, 0, -box.y0 * s, -box.x0 * s};
        case 180: return {-s, 0, 0, s, box.x1 * s, -box.y0 * s};
        case 270: return {0, -s, -s, 0, box.y1 * s, box.x1 * s};
        default: return {s, 0, 0, -s, -box.x0 * s, box.y1 * s};
    }
}

void drawDisplayList(const pdf::DisplayList& list, const Matrix& toDevice, Pixmap& dst, GlyphCache& cache) {
    GlyphPainter painter(cache, dst.w, dst.h);
    ClipMasks clips(list, toDevice, dst, painter);
    std::vector<uint8_t> scratch;
    const double deviceScale = std::sqrt(std::fabs(toDevice.a * toDevice.d - toDevice.b * toDevice.c));
    for (size_t r = 0; r < list.runs.size(); ++r) {
        const pdf::TextRun& run = list.runs[r];
        // Modes 3 and 7 paint nothing: invisible text, and text that only clips.
        if (!run.font || (!run.fills() && !run.outlines())) continue;
        const std::vector<uint8_t>* mask = clips.forRun(r);
        GlyphKey key = keyFor(run, toDevice);
        const uint32_t fill = run.color.rgb(), stroke = run.stroke.rgb();
        for (const pdf::Glyph& g : run.glyphs) {
            const font::TrueType* program = nullptr;
            if (!chooseShape(run, g, key, program)) continue;
            const Point origin = toDevice.apply({g.x, g.y});
            if (run.fills()) paint(dst, painter.glyph(key, origin, program), fill, mask, scratch);
            if (!run.outlines()) continue;
            // The box that stands for a missing shape is drawn whole.
            if (!program && key.unicode == 0) paint(dst, painter.glyph(key, origin), stroke, mask, scratch);
            else paint(dst, painter.outline(key, origin, run.lineWidth * deviceScale, program), stroke, mask, scratch);
        }
    }
}

namespace {

font::StandardFont labelFont(bool bold) {
    return bold ? font::StandardFont::HelveticaBold : font::StandardFont::Helvetica;
}

}  // namespace

double labelWidth(double sizePx, std::string_view text, bool bold) {
    double total = 0;
    for (char ch : text) total += font::standardWidth(labelFont(bold), static_cast<unsigned char>(ch));
    return total / 1000 * sizePx;
}

std::vector<std::string> wrapLabel(double sizePx, double maxWidth, std::string_view text, bool bold) {
    std::vector<std::string> lines;
    std::string line;
    size_t at = 0;
    while (at < text.size()) {
        if (text[at] == ' ') {
            ++at;
            continue;
        }
        size_t end = text.find(' ', at);
        if (end == std::string_view::npos) end = text.size();
        std::string word(text.substr(at, end - at));
        at = end;

        const std::string joined = line.empty() ? word : line + " " + word;
        if (labelWidth(sizePx, joined, bold) <= maxWidth) {
            line = joined;
            continue;
        }
        if (!line.empty()) lines.push_back(line);
        // A word wider than a line (a long file name) is cut where the line ends.
        while (word.size() > 1 && labelWidth(sizePx, word, bold) > maxWidth) {
            size_t fits = 1;
            while (fits < word.size() && labelWidth(sizePx, std::string_view(word).substr(0, fits + 1), bold) <= maxWidth) {
                ++fits;
            }
            lines.push_back(word.substr(0, fits));
            word.erase(0, fits);
        }
        line = word;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

double drawLabel(Pixmap& dst, GlyphCache& cache, double x, double baseline, double sizePx, uint32_t color,
                 std::string_view text, bool bold) {
    GlyphPainter painter(cache, dst.w, dst.h);
    std::vector<uint8_t> scratch;
    GlyphKey key;
    key.style.bold = bold;
    key.a = static_cast<float>(sizePx);
    key.d = static_cast<float>(-sizePx);
    for (char ch : text) {
        const char32_t c = static_cast<unsigned char>(ch);
        const double advance = font::standardWidth(labelFont(bold), c);
        if (c != ' ') {
            key.unicode = font::builtinHasGlyph(c) ? c : 0;
            key.advance = static_cast<float>(advance);
            paint(dst, painter.glyph(key, {x, baseline}), color, nullptr, scratch);
        }
        x += advance / 1000 * sizePx;
    }
    return x;
}

}  // namespace minipdf
