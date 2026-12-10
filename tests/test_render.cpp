#include <cmath>
#include <string>
#include <vector>

#include "base/inflate.h"
#include "check.h"
#include "font/builtin.h"
#include "font/metrics.h"
#include "helpers.h"
#include "render/glyphcache.h"
#include "render/raster.h"
#include "render/renderer.h"

using namespace minipdf;

namespace {

// Sweeps a rasterizer into a width x height grid of coverage values.
std::vector<int> sweep(Rasterizer& r, int width, int height, bool evenOdd = false) {
    std::vector<int> grid(static_cast<size_t>(width) * height, 0);
    r.begin(0, 0, width, height, evenOdd);
    int y, x, n;
    const uint8_t* coverage;
    while (r.nextRow(y, x, coverage, n)) {
        for (int i = 0; i < n; ++i) grid[static_cast<size_t>(y) * width + x + i] = coverage[i];
    }
    return grid;
}

void addRect(Rasterizer& r, double x0, double y0, double x1, double y1, bool reversed = false) {
    Point p[4] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    if (reversed) std::swap(p[1], p[3]);
    r.addPolygon(p, 4);
}

double total(const std::vector<int>& grid) {
    double sum = 0;
    for (int v : grid) sum += v;
    return sum / 255.0;
}

// Renders the first page of a one-page PDF.
Pixmap renderOnePage(const std::string& bytes, double scale, GlyphCache* cache = nullptr) {
    auto doc = pdf::Document::fromBytes(bytes);
    pdf::PageContent content = pdf::interpretPage(*doc, 0);
    int w, h;
    const Matrix m = pageToDevice(doc->page(0), scale, &w, &h);
    Pixmap out(w, h, 0xFFFFFFFF);
    GlyphCache local;
    drawDisplayList(content.list, m, out, cache ? *cache : local);
    return out;
}

// Renders one glyph of the built-in font at `emPx` pixels per em, with its
// origin at (originX, originY) of a square pixmap of the given size.
Pixmap renderGlyph(char32_t c, double advance, font::Style style, double emPx, int size, double originX,
                   double originY) {
    Rasterizer r;
    const Matrix m{emPx / 1000, 0, 0, -emPx / 1000, originX, originY};
    if (c != 0) font::addBuiltinGlyph(r, c, advance, style, m);
    else font::addMissingGlyph(r, advance, m);
    Pixmap out(size, size, 0xFFFFFFFF);
    r.begin(0, 0, size, size);
    int y, x, n;
    const uint8_t* coverage;
    while (r.nextRow(y, x, coverage, n)) out.blendRow(y, x, coverage, n, 0x000000);
    return out;
}

}  // namespace

TEST(raster_rectangle_coverage_is_exact) {
    Rasterizer r;
    addRect(r, 1.5, 2.0, 3.25, 4.5);
    std::vector<int> g = sweep(r, 6, 6);
    auto at = [&](int x, int y) { return g[static_cast<size_t>(y) * 6 + x]; };
    CHECK_EQ(at(0, 2), 0);
    CHECK_EQ(at(1, 2), 128);   // half a pixel wide
    CHECK_EQ(at(2, 2), 255);
    CHECK_EQ(at(3, 2), 64);    // a quarter
    CHECK_EQ(at(4, 2), 0);
    CHECK_EQ(at(2, 1), 0);
    CHECK_EQ(at(2, 3), 255);
    CHECK_EQ(at(2, 4), 128);   // half a pixel tall
    CHECK_EQ(at(1, 4), 64);
    CHECK_EQ(at(2, 5), 0);
    CHECK_NEAR(total(g), 1.75 * 2.5, 0.02);
}

TEST(raster_level_edges_are_placed_exactly) {
    // A bar three tenths of a pixel thick and 8 wide has 2.4 pixels of ink
    // wherever it lies in a row of pixels or across two, and so has one a
    // twentieth thick. (A count on 8 fixed lines down the pixel cannot do
    // this: it gives a quarter or three eighths, and nothing or an eighth.)
    for (double thick : {0.3, 0.05}) {
        for (int step = 0; step < 23; ++step) {
            const double top = 3 + step * 0.0437;
            Rasterizer r;
            addRect(r, 1, top, 9, top + thick);
            CHECK_NEAR(total(sweep(r, 12, 8)), 8 * thick, 0.02);
        }
    }
    // The share of one pixel: 0.37 of it is 94 of 255.
    Rasterizer r;
    addRect(r, 1, 2.63, 5, 6.21);
    std::vector<int> g = sweep(r, 8, 8);
    CHECK_EQ(g[2 * 8 + 2], 94);    // 0.37
    CHECK_EQ(g[6 * 8 + 2], 54);    // 0.21
    CHECK_EQ(g[4 * 8 + 2], 255);
    CHECK_NEAR(total(g), 4 * 3.58, 0.01);

    // A level edge inside a shape of slanted ones: a house, whose roof
    // starts at a height that is no eighth.
    Rasterizer house;
    const Point outline[5] = {{2, 9.3}, {2, 4.17}, {6, 1.4}, {10, 4.17}, {10, 9.3}};
    house.addPolygon(outline, 5);
    CHECK_NEAR(total(sweep(house, 12, 12)), 8 * (9.3 - 4.17) + 0.5 * 8 * (4.17 - 1.4), 0.03);

    // More corners in one row of pixels than are worth a band each: the
    // row is counted on its 8 lines, and the area is still close.
    Rasterizer fine;
    std::vector<Point> circle;
    for (int i = 0; i < 3000; ++i) {
        const double angle = 2 * 3.14159265358979323846 * i / 3000;
        circle.push_back({6 + 4 * std::cos(angle), 6 + 4 * std::sin(angle)});
    }
    fine.addPolygon(circle.data(), static_cast<int>(circle.size()));
    const double disc = 3.14159265358979323846 * 16;
    CHECK_NEAR(total(sweep(fine, 12, 12)), disc, disc * 0.01);
}

TEST(raster_slanted_edges_cover_their_area) {
    Rasterizer r;
    const Point triangle[3] = {{2.3, 1.1}, {17.9, 6.4}, {5.2, 18.7}};
    r.addPolygon(triangle, 3);
    const double area = 0.5 * std::fabs((17.9 - 2.3) * (18.7 - 1.1) - (5.2 - 2.3) * (6.4 - 1.1));
    CHECK_NEAR(total(sweep(r, 20, 20)), area, area * 0.001);
}

TEST(raster_overlapping_shapes_fill_as_their_union) {
    // Two rectangles wound the same way overlap in [4,6] x [2,8].
    Rasterizer r;
    addRect(r, 1, 2, 6, 8);
    addRect(r, 4, 2, 9, 8);
    std::vector<int> g = sweep(r, 10, 10);
    CHECK_EQ(g[5 * 10 + 5], 255);  // not doubled
    CHECK_NEAR(total(g), 8 * 6, 0.01);

    // With the even-odd rule the overlap is a hole.
    std::vector<int> eo = sweep(r, 10, 10, true);
    CHECK_EQ(eo[5 * 10 + 5], 0);
    CHECK_EQ(eo[5 * 10 + 2], 255);
    CHECK_NEAR(total(eo), 8 * 6 - 2 * 6, 0.01);

    // Wound in opposite directions they cancel where they overlap.
    Rasterizer opposite;
    addRect(opposite, 1, 2, 6, 8);
    addRect(opposite, 4, 2, 9, 8, true);
    std::vector<int> nz = sweep(opposite, 10, 10);
    CHECK_EQ(nz[5 * 10 + 5], 0);
    CHECK_EQ(nz[5 * 10 + 7], 255);
}

TEST(raster_shapes_swept_together_cover_what_any_of_them_covers) {
    // Two rectangles that meet at x = 4.75, each a shape of its own: the
    // pixels they share are covered three quarters by one and a quarter by
    // the other, and whole between them.
    Rasterizer r;
    r.nextShape(false);
    addRect(r, 1, 2, 4.75, 8);
    r.nextShape(false);
    addRect(r, 4.75, 2, 9, 8);
    std::vector<int> g = sweep(r, 10, 10);
    for (int y = 2; y < 8; ++y) {
        for (int x = 1; x < 9; ++x) CHECK_EQ(g[static_cast<size_t>(y) * 10 + x], 255);
    }
    CHECK_NEAR(total(g), 8 * 6, 1e-3);

    // One above the other, meeting at y = 4.3, and a third from 7.1 down
    // that the second overlaps by a tenth of a pixel.
    r.clear();
    r.nextShape(false);
    addRect(r, 1.5, 1, 8.5, 4.3);
    r.nextShape(false);
    addRect(r, 1.5, 4.3, 8.5, 7.2);
    r.nextShape(false);
    addRect(r, 1.5, 7.1, 8.5, 9);
    g = sweep(r, 10, 10);
    for (int y = 1; y < 9; ++y) {
        CHECK_EQ(g[static_cast<size_t>(y) * 10 + 1], 128);
        for (int x = 2; x < 8; ++x) CHECK_EQ(g[static_cast<size_t>(y) * 10 + x], 255);
    }
    CHECK_NEAR(total(g), 7 * 8, 0.05);   // 128 of 255 is a little over a half

    // Two triangles that share the diagonal of a square.
    r.clear();
    const Point lower[3] = {{1, 1}, {9, 1}, {9, 9}}, upper[3] = {{9, 9}, {1, 9}, {1, 1}};
    r.nextShape(false);
    r.addPolygon(lower, 3);
    r.nextShape(false);
    r.addPolygon(upper, 3);
    g = sweep(r, 10, 10);
    for (int y = 1; y < 9; ++y) {
        for (int x = 1; x < 9; ++x) CHECK_EQ(g[static_cast<size_t>(y) * 10 + x], 255);
    }
    CHECK_NEAR(total(g), 64, 1e-3);

    // Shapes that overlap are covered once, also where they are wound in
    // opposite directions: as one shape those would cancel.
    r.clear();
    r.nextShape(false);
    addRect(r, 1, 2, 6, 8);
    r.nextShape(false);
    addRect(r, 4, 2, 9, 8, true);
    g = sweep(r, 10, 10);
    CHECK_EQ(g[5 * 10 + 5], 255);
    CHECK_EQ(g[5 * 10 + 7], 255);
    CHECK_NEAR(total(g), 8 * 6, 0.01);

    // Each is inside by its own rule: a square in a square is a hole by the
    // even-odd rule and none by the non-zero rule.
    r.clear();
    r.nextShape(true);
    addRect(r, 0, 0, 5.5, 6);
    addRect(r, 2, 2, 4, 4);
    r.nextShape(false);
    addRect(r, 5.5, 0, 10, 6);
    addRect(r, 7, 1, 9, 5);
    g = sweep(r, 10, 10);
    CHECK_EQ(g[3 * 10 + 3], 0);
    CHECK_EQ(g[3 * 10 + 8], 255);
    CHECK_EQ(g[3 * 10 + 5], 255);
    CHECK_NEAR(total(g), 60 - 4, 0.01);
    // What one shape leaves open, another may fill.
    r.nextShape(false);
    addRect(r, 2, 2, 3, 4);
    g = sweep(r, 10, 10);
    CHECK_EQ(g[3 * 10 + 2], 255);
    CHECK_EQ(g[3 * 10 + 3], 0);

    // The same shape any number of times is the shape once, to the pixel.
    Rasterizer once, often;
    addRect(once, 1.3, 2.6, 6.4, 7.7);
    for (int i = 0; i < 40; ++i) {
        often.nextShape(i % 2 == 1);
        addRect(often, 1.3, 2.6, 6.4, 7.7, i % 3 == 0);
    }
    CHECK(sweep(often, 10, 10) == sweep(once, 10, 10));

    // A hundred strips, each 0.07 of a pixel high, that meet: no row
    // between them is lighter than the rest.
    r.clear();
    for (int i = 0; i < 100; ++i) {
        r.nextShape(false);
        addRect(r, 1, 1.03 + 0.07 * i, 9, 1.03 + 0.07 * (i + 1));
    }
    g = sweep(r, 10, 10);
    for (int y = 2; y < 8; ++y) {
        for (int x = 1; x < 9; ++x) CHECK_EQ(g[static_cast<size_t>(y) * 10 + x], 255);
    }
    CHECK_NEAR(total(g), 8 * 7, 0.02);
}

TEST(raster_clips_to_the_sweep_rectangle) {
    Rasterizer r;
    addRect(r, -50, -50, 50, 50);
    r.begin(2, 3, 5, 7);
    int y, x, n, rows = 0;
    const uint8_t* coverage;
    while (r.nextRow(y, x, coverage, n)) {
        CHECK(y >= 3 && y < 7);
        CHECK_EQ(x, 2);
        CHECK_EQ(n, 3);
        for (int i = 0; i < n; ++i) CHECK_EQ(static_cast<int>(coverage[i]), 255);
        ++rows;
    }
    CHECK_EQ(rows, 4);

    // Nothing to do when the shape and the rectangle do not meet, or for no shape at all.
    r.begin(60, 60, 70, 70);
    CHECK(!r.nextRow(y, x, coverage, n));
    Rasterizer empty;
    empty.begin(0, 0, 10, 10);
    CHECK(!empty.nextRow(y, x, coverage, n));

    // Coordinates that are not numbers, or absurdly large, are dropped.
    Rasterizer wild;
    addRect(wild, 0, 0, std::nan(""), 5);
    addRect(wild, -1e300, -1e300, 1e300, 1e300);
    wild.begin(0, 0, 10, 10);
    CHECK(!wild.nextRow(y, x, coverage, n));
}

TEST(builtin_font_has_every_ascii_glyph_inside_its_box) {
    const double em = 100;
    for (char32_t c = 0x21; c < 0x7F; ++c) {
        CHECK(font::builtinHasGlyph(c));
        const double advance = font::standardWidth(font::StandardFont::Helvetica, c);
        // Origin at (60, 120) of a 240 px square.
        InkBox box = inkBox(renderGlyph(c, advance, {}, em, 240, 60, 120));
        if (box.pixels < 20) testing::fail(__FILE__, __LINE__, "glyph has almost no ink: " + std::to_string(c));
        // Ink stays within a fifth of an em of the advance box, the
        // ascender and the descender.
        const bool inside = box.x0 >= 60 - 20 && box.x1 <= 60 + advance / 10 + 20 && box.y0 >= 120 - 80 - 2 &&
                            box.y1 <= 120 + 22 + 2;
        if (!inside) testing::fail(__FILE__, __LINE__, "glyph ink leaves its box: " + std::to_string(c));
    }
    CHECK(font::builtinHasGlyph(0x2010));   // drawn as a look-alike
    CHECK(font::builtinHasGlyph(0x2022));
    CHECK(font::builtinHasGlyph(0xE9));
    CHECK(!font::builtinHasGlyph(0x4E2D));  // no Chinese
    CHECK(!font::builtinHasGlyph(0));
}

TEST(builtin_font_capital_h_has_helvetica_proportions) {
    // Stems from 0.081 to 0.641 em, from the baseline to the 0.718 em cap height.
    InkBox box = inkBox(renderGlyph('H', 722, {}, 200, 300, 50, 200));
    CHECK_NEAR(box.x0, 50 + 16.2, 1.01);
    CHECK_NEAR(box.x1, 50 + 128.2, 1.01);
    CHECK_NEAR(box.y0, 200 - 143.6, 1.01);
    CHECK_NEAR(box.y1, 200, 1.01);
}

TEST(builtin_font_styles) {
    const InkBox regular = inkBox(renderGlyph('n', 556, {}, 100, 160, 30, 110));
    font::Style bold;
    bold.bold = true;
    const InkBox heavy = inkBox(renderGlyph('n', 611, bold, 100, 160, 30, 110));
    CHECK(heavy.pixels > regular.pixels * 13 / 10);

    // Slanted: the top of an l moves right, the foot stays.
    font::Style italic;
    italic.italic = true;
    const InkBox upright = inkBox(renderGlyph('l', 222, {}, 100, 160, 30, 110));
    const InkBox slanted = inkBox(renderGlyph('l', 222, italic, 100, 160, 30, 110));
    CHECK(slanted.x1 >= upright.x1 + 10);
    CHECK_NEAR(slanted.x0, upright.x0, 2);

    // A glyph is fitted to the advance the PDF font gives it.
    const InkBox narrow = inkBox(renderGlyph('m', 500, {}, 100, 200, 30, 110));
    const InkBox wide = inkBox(renderGlyph('m', 833, {}, 100, 200, 30, 110));
    CHECK(narrow.x1 <= 30 + 50 + 2);
    CHECK(wide.x1 - wide.x0 > narrow.x1 - narrow.x0 + 15);

    // The stand-in for a character with no shape is a hollow box.
    const Pixmap box = renderGlyph(0, 600, {}, 100, 160, 30, 110);
    CHECK(inkBox(box).pixels > 100);
    CHECK_EQ(box.at(60, 75), 0xFFFFFFFFu);
}

TEST(render_puts_text_where_the_page_says) {
    // A 100 pt H with its origin 50 pt from the left and 60 pt from the
    // bottom of a 200 x 220 page.
    const std::string pdf = onePagePdf("BT /F1 100 Tf 50 60 Td (H) Tj ET", "[0 0 200 220]");
    for (double scale : {1.0, 2.0, 0.5}) {
        Pixmap page = renderOnePage(pdf, scale);
        CHECK_EQ(page.w, static_cast<int>(200 * scale));
        CHECK_EQ(page.h, static_cast<int>(220 * scale));
        InkBox box = inkBox(page);
        CHECK_NEAR(box.x0, (50 + 8.1) * scale, 1.01);
        CHECK_NEAR(box.x1, (50 + 64.1) * scale, 1.01);
        CHECK_NEAR(box.y0, (220 - 60 - 71.8) * scale, 1.01);
        CHECK_NEAR(box.y1, (220 - 60) * scale, 1.01);
    }
}

TEST(render_rotated_pages) {
    const std::string content = "BT /F1 100 Tf 50 60 Td (H) Tj ET";
    // On the unrotated page the ink spans x 58.1..114.1 and y 60..131.8 (PDF units, y up).
    struct Case { int rotate; double x0, x1, y0, y1; };
    const Case cases[] = {
        {90, 60, 131.8, 58.1, 114.1},                        // x' = y, y' = x
        {180, 200 - 114.1, 200 - 58.1, 60, 131.8},           // x' = W - x, y' = y
        {270, 220 - 131.8, 220 - 60, 200 - 114.1, 200 - 58.1},  // x' = H - y, y' = W - x
    };
    for (const Case& c : cases) {
        Pixmap page = renderOnePage(onePagePdf(content, "[0 0 200 220]", "/Rotate " + std::to_string(c.rotate)), 1);
        CHECK_EQ(page.w, c.rotate == 180 ? 200 : 220);
        CHECK_EQ(page.h, c.rotate == 180 ? 220 : 200);
        InkBox box = inkBox(page);
        CHECK_NEAR(box.x0, c.x0, 1.01);
        CHECK_NEAR(box.x1, c.x1, 1.01);
        CHECK_NEAR(box.y0, c.y0, 1.01);
        CHECK_NEAR(box.y1, c.y1, 1.01);
    }
}

TEST(render_crop_box_and_user_unit) {
    const std::string content = "BT /F1 100 Tf 50 60 Td (H) Tj ET";
    Pixmap cropped = renderOnePage(onePagePdf(content, "[0 0 200 220]", "/CropBox [30 40 190 200]"), 1);
    CHECK_EQ(cropped.w, 160);
    CHECK_EQ(cropped.h, 160);
    InkBox box = inkBox(cropped);
    CHECK_NEAR(box.x0, 58.1 - 30, 1.01);
    CHECK_NEAR(box.y1, 200 - 60, 1.01);

    Pixmap doubled = renderOnePage(onePagePdf(content, "[0 0 200 220]", "/UserUnit 2"), 1);
    CHECK_EQ(doubled.w, 400);
    CHECK_NEAR(inkBox(doubled).x0, 58.1 * 2, 1.01);
}

TEST(render_text_in_a_turned_and_scaled_matrix) {
    // Turned a quarter turn counter-clockwise: the H's width runs up the page.
    Pixmap page = renderOnePage(onePagePdf("BT /F1 100 Tf 0 1 -1 0 150 40 Tm (H) Tj ET", "[0 0 200 220]"), 1);
    InkBox box = inkBox(page);
    CHECK_NEAR(box.x0, 150 - 71.8, 1.01);
    CHECK_NEAR(box.x1, 150, 1.01);
    CHECK_NEAR(box.y1, 220 - (40 + 8.1), 1.01);
    CHECK_NEAR(box.y0, 220 - (40 + 64.1), 1.01);
}

TEST(render_colour_and_invisible_text) {
    Pixmap red = renderOnePage(onePagePdf("1 0 0 rg BT /F1 100 Tf 50 60 Td (I) Tj ET", "[0 0 200 220]"), 1);
    // The I is a stem centred 13.9 pt right of the origin.
    CHECK_EQ(red.at(64, 120), 0xFFFF0000u);
    CHECK_EQ(red.at(20, 120), 0xFFFFFFFFu);

    Pixmap hidden = renderOnePage(onePagePdf("BT /F1 100 Tf 3 Tr 50 60 Td (I) Tj ET", "[0 0 200 220]"), 1);
    CHECK_EQ(inkBox(hidden).pixels, 0L);
}

TEST(render_reuses_cached_glyphs) {
    const std::string pdf = onePagePdf("BT /F1 12 Tf 20 100 Td (banana banana banana) Tj ET", "[0 0 200 220]");
    GlyphCache cache;
    Pixmap first = renderOnePage(pdf, 1.5, &cache);
    const size_t shapes = cache.entries();
    const size_t misses = cache.misses();
    CHECK(shapes > 0);
    CHECK(cache.hits() > 0);  // the same letters at the same sub-pixel position come up again
    Pixmap second = renderOnePage(pdf, 1.5, &cache);
    CHECK_EQ(cache.entries(), shapes);
    CHECK_EQ(cache.misses(), misses);
    CHECK(first.px == second.px);
}

TEST(render_handles_extreme_text_sizes) {
    // Glyphs far larger than the page, of no size at all, and far away.
    for (const char* content :
         {"BT /F1 99999999 Tf 0 0 Td (HO) Tj ET", "BT /F1 3000 Tf -500 -500 Td (O) Tj ET", "BT /F1 0 Tf 50 50 Td (H) Tj ET",
          "BT /F1 0.0001 Tf 50 50 Td (H) Tj ET", "BT /F1 12 Tf 0 0 0 0 50 50 Tm (H) Tj ET",
          "BT /F1 12 Tf 99999999999 99999999999 Td (H) Tj ET", "BT /F1 -40 Tf 100 100 Td (R) Tj ET"}) {
        Pixmap page = renderOnePage(onePagePdf(content, "[0 0 200 220]"), 1);
        CHECK_EQ(page.w, 200);
    }
    // A negative size mirrors the glyph through its origin.
    InkBox mirrored = inkBox(renderOnePage(onePagePdf("BT /F1 -40 Tf 100 100 Td (R) Tj ET", "[0 0 200 220]"), 1));
    CHECK(mirrored.x1 <= 100 && mirrored.y0 >= 220 - 100 - 1);
}

TEST(pixmap_png_is_well_formed) {
    Pixmap p(3, 2, 0xFFFFFFFF);
    p.px[0] = 0xFF112233;
    p.px[5] = 0xFFAABBCC;
    const std::string png = p.encode(false);
    const auto byte = [&](size_t i) { return static_cast<uint32_t>(static_cast<uint8_t>(png[i])); };
    const auto big32 = [&](size_t i) { return (byte(i) << 24) | (byte(i + 1) << 16) | (byte(i + 2) << 8) | byte(i + 3); };
    // A bit-at-a-time CRC, written separately from the table-driven one being tested.
    const auto crc = [&](size_t from, size_t n) {
        uint32_t c = 0xFFFFFFFFu;
        for (size_t i = from; i < from + n; ++i) {
            c ^= byte(i);
            for (int k = 0; k < 8; ++k) c = (c >> 1) ^ ((c & 1) ? 0xEDB88320u : 0);
        }
        return ~c;
    };

    CHECK_EQ(png.substr(0, 8), std::string("\x89PNG\r\n\x1a\n"));
    size_t pos = 8;
    std::vector<std::string> types;
    std::string data;
    while (pos + 12 <= png.size()) {
        const size_t length = big32(pos);
        const std::string type = png.substr(pos + 4, 4);
        CHECK(pos + 12 + length <= png.size());
        CHECK_EQ(big32(pos + 8 + length), crc(pos + 4, 4 + length));
        if (type == "IHDR") {
            CHECK_EQ(big32(pos + 8), 3u);
            CHECK_EQ(big32(pos + 12), 2u);
            CHECK_EQ(byte(pos + 16), 8u);  // bits per channel
            CHECK_EQ(byte(pos + 17), 2u);  // RGB
        }
        if (type == "IDAT") data = png.substr(pos + 8, length);
        types.push_back(type);
        pos += 12 + length;
    }
    CHECK_EQ(pos, png.size());
    CHECK_EQ(types.size(), size_t(3));
    CHECK(types.size() == 3 && types[0] == "IHDR" && types[1] == "IDAT" && types[2] == "IEND");

    // The zlib stream unpacks to the rows, each as it is (filter 0), and
    // carries their checksum.
    const std::string rows = std::string("\0\x11\x22\x33\xff\xff\xff\xff\xff\xff", 10) +
                             std::string("\0\xff\xff\xff\xff\xff\xff\xaa\xbb\xcc", 10);
    std::string unpacked;
    const InflateResult result = inflateZlib(reinterpret_cast<const uint8_t*>(data.data()), data.size(), unpacked, 1000);
    CHECK(result.complete && result.checksumPresent && result.checksumOk);
    CHECK_EQ(result.consumed, data.size());
    CHECK_EQ(unpacked, rows);

    CHECK_EQ(p.encode(true), std::string("P6\n3 2\n255\n") + std::string("\x11\x22\x33\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xaa\xbb\xcc", 18));
}

namespace {

// The pixels of a PNG as this program writes them (8-bit RGB, one IDAT
// chunk, rows unfiltered), three bytes each; empty when it is anything else.
std::string pngPixels(const std::string& png, int w, int h) {
    const auto big32 = [&](size_t i) {
        return (static_cast<uint32_t>(static_cast<uint8_t>(png[i])) << 24) | (static_cast<uint32_t>(static_cast<uint8_t>(png[i + 1])) << 16) |
               (static_cast<uint32_t>(static_cast<uint8_t>(png[i + 2])) << 8) | static_cast<uint8_t>(png[i + 3]);
    };
    std::string packed;
    for (size_t pos = 8; pos + 12 <= png.size(); pos += 12 + big32(pos)) {
        if (png.compare(pos + 4, 4, "IDAT") == 0) packed += png.substr(pos + 8, big32(pos));
    }
    std::string rows, pixels;
    const InflateResult result = inflateZlib(reinterpret_cast<const uint8_t*>(packed.data()), packed.size(), rows, size_t(1) << 28);
    const size_t stride = static_cast<size_t>(w) * 3 + 1;
    if (!result.complete || !result.checksumOk || rows.size() != stride * static_cast<size_t>(h)) return {};
    for (int y = 0; y < h; ++y) {
        if (rows[static_cast<size_t>(y) * stride] != 0) return {};
        pixels.append(rows, static_cast<size_t>(y) * stride + 1, stride - 1);
    }
    return pixels;
}

}  // namespace

TEST(pixmap_png_is_compressed) {
    // A page of text as a picture: the PNG holds every pixel and is a small
    // part of the size of the pixels, which is what the PPM is.
    const Pixmap page = renderOnePage(
        onePagePdf("BT /F1 11 Tf 14 TL 72 720 Td (Running text, line after line, as a page of a manual has it.) Tj "
                   "T* (The quick brown fox jumps over the lazy dog, and the dog does not mind.) Tj "
                   "T* (0123456789 and a third line, so that the letters are of more than one row.) Tj ET "
                   "0.2 0.4 0.8 rg 72 500 300 80 re f"),
        100.0 / 72);
    CHECK_EQ(page.w, 850);
    CHECK_EQ(page.h, 1100);
    const std::string png = page.encode(false), ppm = page.encode(true);
    CHECK_EQ(ppm.size(), size_t(16 + 850 * 1100 * 3));
    CHECK(pngPixels(png, page.w, page.h) == ppm.substr(16));
    CHECK(png.size() < ppm.size() / 50);

    // A picture with nothing to gain is stored, not made larger, and one of
    // a single pixel and an empty one are still pictures.
    Pixmap noisy(64, 48, 0);
    const std::string bytes = noise(64 * 48 * 4, 11);
    for (size_t i = 0; i < noisy.px.size(); ++i) {
        noisy.px[i] = 0xFF000000u | (static_cast<uint32_t>(static_cast<uint8_t>(bytes[i * 4])) << 16) |
                      (static_cast<uint32_t>(static_cast<uint8_t>(bytes[i * 4 + 1])) << 8) | static_cast<uint8_t>(bytes[i * 4 + 2]);
    }
    CHECK(pngPixels(noisy.encode(false), 64, 48) == noisy.encode(true).substr(13));
    CHECK(noisy.encode(false).size() < size_t(64 * 48 * 3 + 48 + 120));
    const Pixmap dot(1, 1, 0xFF336699);
    CHECK_EQ(pngPixels(dot.encode(false), 1, 1), std::string("\x33\x66\x99"));
    CHECK(Pixmap(0, 0, 0).encode(false).size() > 40);
}

TEST(pixmap_blending) {
    Pixmap p(4, 2, 0xFFFFFFFF);
    const uint8_t coverage[6] = {0, 255, 128, 255, 255, 255};
    p.blendRow(0, -1, coverage, 6, 0x000000);  // hangs over both ends
    CHECK_EQ(p.at(0, 0), 0xFF000000u);
    CHECK_EQ(p.at(1, 0), 0xFF7F7F7Fu);
    CHECK_EQ(p.at(3, 0), 0xFF000000u);
    CHECK_EQ(p.at(0, 1), 0xFFFFFFFFu);
    p.blendRow(5, 0, coverage, 6, 0);   // off the pixmap: ignored
    p.blendRow(-1, 0, coverage, 6, 0);
    p.blendRow(1, 40, coverage, 6, 0);
    p.blendRow(1, -40, coverage, 6, 0);
    CHECK_EQ(p.at(3, 1), 0xFFFFFFFFu);

    Pixmap big(6, 6, 0xFF101010);
    big.blit(p, 4, 5);   // partly outside
    big.blit(p, -3, -1);
    CHECK_EQ(big.at(4, 5), 0xFF000000u);
    CHECK_EQ(big.at(0, 0), 0xFFFFFFFFu);
    CHECK_EQ(big.at(3, 3), 0xFF101010u);
    big.fillRect(-5, -5, 100, 1, 0xFF00FF00);
    CHECK_EQ(big.at(5, 0), 0xFF00FF00u);
    CHECK_EQ(big.at(5, 1), 0xFF101010u);
}

TEST(standard_font_widths) {
    using font::StandardFont;
    CHECK(font::findStandardFont("Helvetica") == StandardFont::Helvetica);
    CHECK(font::findStandardFont("Helvetica-Oblique") == StandardFont::HelveticaOblique);
    CHECK(font::findStandardFont("Helvetica-BoldOblique") == StandardFont::HelveticaBoldOblique);
    CHECK(font::findStandardFont("Arial,Bold") == StandardFont::HelveticaBold);
    CHECK(font::findStandardFont("Arial-ItalicMT") == StandardFont::HelveticaOblique);
    CHECK(font::findStandardFont("ArialMT") == StandardFont::Helvetica);
    CHECK(font::findStandardFont("Times-Roman") == StandardFont::Times);
    CHECK(font::findStandardFont("TimesNewRomanPS-BoldItalicMT") == StandardFont::TimesBoldItalic);
    CHECK(font::findStandardFont("Times-Italic") == StandardFont::TimesItalic);
    CHECK(font::findStandardFont("Courier-BoldOblique") == StandardFont::Courier);
    CHECK(font::findStandardFont("Symbol") == StandardFont::Symbol);
    CHECK(font::findStandardFont("ZapfDingbats") == StandardFont::ZapfDingbats);
    CHECK(font::findStandardFont("Garamond") == StandardFont::None);

    // By glyph name, as a PDF font asks.
    CHECK_NEAR(font::standardGlyphWidth(StandardFont::Helvetica, "W"), 944, 0);
    CHECK_NEAR(font::standardGlyphWidth(StandardFont::Helvetica, "eacute"), 556, 0);
    CHECK_NEAR(font::standardGlyphWidth(StandardFont::HelveticaBold, "Euro"), 556, 0);
    CHECK_NEAR(font::standardGlyphWidth(StandardFont::Times, "quotesingle"), 180, 0);
    CHECK_NEAR(font::standardGlyphWidth(StandardFont::TimesItalic, "AE"), 889, 0);
    CHECK_NEAR(font::standardGlyphWidth(StandardFont::TimesBoldItalic, "fi"), 556, 0);
    CHECK_NEAR(font::standardGlyphWidth(StandardFont::Courier, "W"), 600, 0);
    CHECK_NEAR(font::standardGlyphWidth(StandardFont::Symbol, "alpha"), 631, 0);
    CHECK_NEAR(font::standardGlyphWidth(StandardFont::Symbol, "Omega"), 768, 0);
    CHECK_NEAR(font::standardGlyphWidth(StandardFont::ZapfDingbats, "a1"), 974, 0);
    CHECK(font::standardGlyphWidth(StandardFont::Helvetica, "nosuchglyph") < 0);
    CHECK(font::standardGlyphWidth(StandardFont::Courier, "nosuchglyph") < 0);
    CHECK(font::standardGlyphWidth(StandardFont::Symbol, "eacute") < 0);
    CHECK(font::standardGlyphWidth(StandardFont::None, "A") < 0);
    CHECK_NEAR(font::standardMissingWidth(StandardFont::Helvetica), 278, 0);
    CHECK_NEAR(font::standardMissingWidth(StandardFont::Courier), 600, 0);

    // By character, as the interface text and the test writer ask.
    CHECK_NEAR(font::standardWidth(StandardFont::Helvetica, 'W'), 944, 0);
    CHECK_NEAR(font::standardWidth(StandardFont::Helvetica, '~'), 584, 0);
    CHECK_NEAR(font::standardWidth(StandardFont::Times, ' '), 250, 0);
    CHECK_NEAR(font::standardWidth(StandardFont::TimesBold, 'W'), 1000, 0);
    CHECK_NEAR(font::standardWidth(StandardFont::Courier, 'i'), 600, 0);
    CHECK_NEAR(font::standardWidth(StandardFont::Helvetica, 0xE9), 556, 0);
    CHECK_NEAR(font::standardWidth(StandardFont::Helvetica, 0xA0), 278, 0);     // a no-break space is a space
    CHECK_NEAR(font::standardWidth(StandardFont::Helvetica, 0x2014), 1000, 0);
    CHECK_NEAR(font::standardWidth(StandardFont::Symbol, 0x3B1), 631, 0);
    CHECK_NEAR(font::standardWidth(StandardFont::None, 'W'), 944, 0);            // Helvetica when nothing is known
    // In every text font the digits share one width, so columns of figures line up,
    // and a slanted Helvetica is as wide as the upright one.
    for (StandardFont f : {StandardFont::Helvetica, StandardFont::HelveticaBold, StandardFont::HelveticaOblique,
                           StandardFont::HelveticaBoldOblique, StandardFont::Times, StandardFont::TimesBold,
                           StandardFont::TimesItalic, StandardFont::TimesBoldItalic}) {
        for (char32_t c = '1'; c <= '9'; ++c) CHECK_NEAR(font::standardWidth(f, c), font::standardWidth(f, '0'), 0);
        for (char32_t c = 0x20; c < 0x7F; ++c) {
            const double w = font::standardWidth(f, c);
            CHECK(w >= 180 && w <= 1015);
        }
    }
    for (char32_t c = 0x20; c <= 0xFF; ++c) {
        CHECK_NEAR(font::standardWidth(StandardFont::HelveticaOblique, c), font::standardWidth(StandardFont::Helvetica, c), 0);
        CHECK_NEAR(font::standardWidth(StandardFont::HelveticaBoldOblique, c),
                   font::standardWidth(StandardFont::HelveticaBold, c), 0);
    }
}
