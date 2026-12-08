#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace minipdf {

// An image in memory: one 0xFFRRGGBB value per pixel, rows top to bottom.
struct Pixmap {
    int w = 0, h = 0;
    std::vector<uint32_t> px;

    Pixmap() = default;
    Pixmap(int width, int height, uint32_t color);

    uint32_t at(int x, int y) const { return px[static_cast<size_t>(y) * w + x]; }

    void fill(uint32_t color);
    void fillRect(int x0, int y0, int x1, int y1, uint32_t color);

    // Paints `color` over the pixels x..x+n-1 of row y, weighted by coverage.
    void blendRow(int y, int x, const uint8_t* coverage, int n, uint32_t color);
    // The same for a block of coverage rows, each `maskW` wide.
    void blendMask(int x, int y, int maskW, int maskH, const uint8_t* coverage, uint32_t color);

    void blit(const Pixmap& src, int dx, int dy);

    // The image as a PNG file, or as a binary PPM file.
    std::string encode(bool ppm) const;
    // Writes a PNG, or a PPM when the name ends in ".ppm".
    bool save(const std::string& path, std::string* error) const;
};

}  // namespace minipdf
