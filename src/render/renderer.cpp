#include "render/renderer.h"

#include <algorithm>
#include <cmath>

#include "font/metrics.h"

namespace minipdf {

namespace {

// Glyphs up to this size are kept in the glyph cache. Larger ones are rare
// and big, so they are drawn straight onto the page, clipped to it.
const double kMaxCachedEmPx = 256;

void drawGlyph(Pixmap& dst, GlyphCache& cache, Rasterizer& direct, GlyphKey key, Point origin, uint32_t color) {
    const double emPx = std::max(std::hypot(key.a, key.b), std::hypot(key.c, key.d));
    if (!std::isfinite(emPx) || emPx <= 0 || !std::isfinite(origin.x) || !std::isfinite(origin.y)) return;
    // Skip glyphs that cannot touch the pixmap. Two ems covers any glyph.
    const double reach = 2 * emPx + 2;
    if (origin.x < -reach || origin.y < -reach || origin.x > dst.w + reach || origin.y > dst.h + reach) return;

    if (emPx > kMaxCachedEmPx) {
        direct.clear();
        direct.setBand(0, dst.h);
        GlyphCache::addOutline(direct, key, origin.x, origin.y);
        direct.begin(0, 0, dst.w, dst.h);
        int y, x, n;
        const uint8_t* coverage;
        while (direct.nextRow(y, x, coverage, n)) dst.blendRow(y, x, coverage, n, color);
        return;
    }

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
    const GlyphBitmap& bitmap = cache.get(key);
    if (bitmap.w == 0) return;
    dst.blendMask(static_cast<int>(fx) + bitmap.left, static_cast<int>(fy) + bitmap.top, bitmap.w, bitmap.h,
                  bitmap.coverage.data(), color);
}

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
    Rasterizer direct;
    for (const pdf::TextRun& run : list.runs) {
        if (run.renderMode == 3 || !run.font) continue;  // invisible text
        const Matrix em = Matrix{run.a, run.b, run.c, run.d, 0, 0}.then(
            Matrix{toDevice.a, toDevice.b, toDevice.c, toDevice.d, 0, 0});
        GlyphKey key;
        key.style = run.font->style;
        key.a = static_cast<float>(em.a);
        key.b = static_cast<float>(em.b);
        key.c = static_cast<float>(em.c);
        key.d = static_cast<float>(em.d);
        const uint32_t color = run.color.rgb();
        for (const pdf::Glyph& g : run.glyphs) {
            if (g.unicode == ' ' || g.unicode == 0xA0) continue;
            key.unicode = font::builtinHasGlyph(g.unicode) ? g.unicode : 0;
            key.advance = g.width;
            drawGlyph(dst, cache, direct, key, toDevice.apply({g.x, g.y}), color);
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
    Rasterizer direct;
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
            drawGlyph(dst, cache, direct, key, {x, baseline}, color);
        }
        x += advance / 1000 * sizePx;
    }
    return x;
}

}  // namespace minipdf
