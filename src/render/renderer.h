#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/geometry.h"
#include "pdf/content.h"
#include "pdf/document.h"
#include "render/glyphcache.h"
#include "render/imagecache.h"
#include "render/pixmap.h"

namespace minipdf {

// The matrix that puts a page on a pixmap at `scale` pixels per point, with
// the page's rotation applied and the top-left of its crop box at (0, 0).
// Also gives the pixmap size.
Matrix pageToDevice(const pdf::Document::Page& page, double scale, int* width, int* height);

// Draws a display list onto `dst`. The pixels of its images are taken from
// `images` and kept there; without it they are unpacked for this drawing
// alone.
void drawDisplayList(const pdf::DisplayList& list, const Matrix& toDevice, Pixmap& dst, GlyphCache& cache,
                     ImageCache* images = nullptr);

// Draws a line of interface text in the built-in font with its baseline
// starting at (x, baseline). Returns the x where the text ends.
double drawLabel(Pixmap& dst, GlyphCache& cache, double x, double baseline, double sizePx, uint32_t color,
                 std::string_view text, bool bold = false);

// The width drawLabel gives the text, in pixels.
double labelWidth(double sizePx, std::string_view text, bool bold = false);

// Interface text broken into lines no wider than `maxWidth` pixels: between
// words where it can, inside a word that is too long for a line by itself.
std::vector<std::string> wrapLabel(double sizePx, double maxWidth, std::string_view text, bool bold = false);

}  // namespace minipdf
