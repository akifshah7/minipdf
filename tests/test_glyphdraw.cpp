// Drawing from the outlines of an embedded font program: curves made into
// straight pieces, the filled shape and its anti-aliased edges, the place and
// size a page gives a glyph, outlined text, glyphs of any size, and what is
// drawn when a program cannot give a glyph.
//
// What a glyph should cover is known here without the renderer: the test
// fonts are squares whose pixels can be counted by hand, and for the sample
// font each pixel's share is worked out by asking, for 100 points in it,
// whether the outline winds around the point.

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "check.h"
#include "font/outline.h"
#include "font/truetype.h"
#include "helpers.h"
#include "render/flatten.h"
#include "render/glyphcache.h"
#include "render/raster.h"
#include "render/renderer.h"
#include "render/stroke.h"
#include "samplefont.h"
#include "ttfwriter.h"

using namespace minipdf;
using font::Outline;
using font::TrueType;

namespace {

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

ttfwriter::Contour square(int x0, int y0, int x1, int y1, bool reversed = false) {
    ttfwriter::Contour c = {{x0, y0}, {x0, y1}, {x1, y1}, {x1, y0}};
    if (reversed) std::reverse(c.begin(), c.end());
    return c;
}

ttfwriter::Glyph shape(const std::string& name, std::vector<ttfwriter::Contour> contours) {
    ttfwriter::Glyph g;
    g.name = name;
    g.advance = 700;
    g.contours = std::move(contours);
    return g;
}

// A font of squares, 1000 units to the em, with a Unicode code map:
//   A  a square from (100, 0) to (600, 500)
//   B  the same with a square hole from (200, 100) to (500, 400)
//   C  two squares of 300 that overlap in a square of 150
//   D  a glyph made of a part the font does not have: it cannot be read
ttfwriter::Font squares() {
    ttfwriter::Font design;
    design.glyphs.push_back(shape(".notdef", {square(0, 0, 100, 100)}));
    design.glyphs.push_back(shape("A", {square(100, 0, 600, 500)}));
    design.glyphs.push_back(shape("B", {square(100, 0, 600, 500), square(200, 100, 500, 400, true)}));
    design.glyphs.push_back(shape("C", {square(100, 0, 400, 300), square(250, 150, 550, 450)}));
    ttfwriter::Glyph lost;
    lost.name = "D";
    lost.advance = 700;
    ttfwriter::Component part;
    part.glyph = 99;
    lost.components.push_back(part);
    design.glyphs.push_back(lost);
    ttfwriter::CodeMap map;
    map.glyphs = {{'A', 1}, {'B', 2}, {'C', 3}, {'D', 4}};
    design.codeMaps.push_back(map);
    return design;
}

// A page of the usual size whose font /F1 is a simple TrueType font with
// the program embedded.
std::string pageWith(const ttfwriter::Font& design, const std::string& content) {
    pdfwriter::Writer w;
    const std::string descriptor = w.addObject("<< /Type /FontDescriptor /FontName /Test /Flags 32 /FontBBox [0 -200 1000 900] "
                                               "/ItalicAngle 0 /Ascent 900 /Descent -200 /CapHeight 700 /StemV 80 /FontFile2 " +
                                               w.addFontFile(ttfwriter::write(design)) + " >>");
    std::string widths;
    for (int i = 0; i < 256; ++i) widths += "700 ";
    w.addFont("/Subtype /TrueType /BaseFont /Test /Encoding /WinAnsiEncoding /FirstChar 0 /LastChar 255 /Widths [" + widths +
              "] /FontDescriptor " + descriptor);
    w.addPage().raw(content);
    return w.build();
}

// The page (612 by 792 points) at `scale` pixels to the point.
Pixmap draw(const std::string& pdf, double scale = 1, GlyphCache* cache = nullptr, pdf::PageContent* content = nullptr) {
    auto doc = pdf::Document::fromBytes(pdf);
    pdf::PageContent c = pdf::interpretPage(*doc, 0);
    CHECK(c.error.empty());
    int w, h;
    const Matrix m = pageToDevice(doc->page(0), scale, &w, &h);
    Pixmap out(w, h, 0xFFFFFFFF);
    GlyphCache local;
    drawDisplayList(c.list, m, out, cache ? *cache : local);
    if (content) *content = std::move(c);
    return out;
}

// How much of a colour channel (16 red, 8 green, 0 blue) is missing from
// the white of the picture, in whole pixels: for black ink, its area.
double ink(const Pixmap& p, int shift = 0) {
    double sum = 0;
    for (uint32_t v : p.px) sum += 255 - ((v >> shift) & 0xFF);
    return sum / 255;
}

uint32_t rgb(const Pixmap& p, int x, int y) { return p.at(x, y) & 0xFFFFFF; }
int grey(const Pixmap& p, int x, int y) { return static_cast<int>(p.at(x, y) & 0xFF); }

// A point on a curve.
Point onQuad(Point a, Point control, Point b, double t) {
    const double u = 1 - t;
    return {u * u * a.x + 2 * u * t * control.x + t * t * b.x, u * u * a.y + 2 * u * t * control.y + t * t * b.y};
}

// The share of each pixel of a width x height grid that an outline covers,
// the slow way: n by n points in every pixel, each inside when the
// contours wind around it a number of times that is not 0. The curves are
// cut into 48 pieces each, whatever their size.
std::vector<double> covered(const Outline& outline, const Matrix& m, int width, int height, int n) {
    struct Piece {
        Point a, b;
    };
    std::vector<Piece> pieces;
    size_t next = 0;
    Point start, at;
    for (Outline::Op op : outline.ops) {
        if (op == Outline::Op::Move) {
            start = at = m.apply(outline.points[next++]);
        } else if (op == Outline::Op::Line) {
            const Point to = m.apply(outline.points[next++]);
            pieces.push_back({at, to});
            at = to;
        } else if (op == Outline::Op::Quad) {
            const Point control = m.apply(outline.points[next]), to = m.apply(outline.points[next + 1]);
            next += 2;
            Point from = at;
            for (int i = 1; i <= 48; ++i) {
                const Point p = onQuad(at, control, to, i / 48.0);
                pieces.push_back({from, p});
                from = p;
            }
            at = to;
        } else {
            pieces.push_back({at, start});
            at = start;
        }
    }
    std::vector<double> grid(static_cast<size_t>(width) * height, 0.0);
    std::vector<std::pair<double, int>> crossings;
    for (int row = 0; row < height * n; ++row) {
        const double y = (row + 0.5) / n;
        crossings.clear();
        for (const Piece& p : pieces) {
            if ((p.a.y <= y) == (p.b.y <= y)) continue;
            crossings.push_back({p.a.x + (y - p.a.y) / (p.b.y - p.a.y) * (p.b.x - p.a.x), p.a.y < p.b.y ? 1 : -1});
        }
        if (crossings.empty()) continue;
        for (int column = 0; column < width * n; ++column) {
            const double x = (column + 0.5) / n;
            int winding = 0;
            for (const auto& [cx, direction] : crossings) {
                if (cx > x) winding += direction;
            }
            if (winding != 0) grid[static_cast<size_t>(row / n) * width + column / n] += 1.0 / (n * n);
        }
    }
    return grid;
}

// What the rasterizer makes of a glyph of a program, on the same grid.
std::vector<double> rasterized(const TrueType& program, int glyph, double emPx, double originX, double originY, int width,
                               int height) {
    GlyphKey key;
    key.program = program.id();
    key.glyph = static_cast<uint32_t>(glyph);
    key.a = static_cast<float>(emPx);
    key.d = static_cast<float>(-emPx);
    Rasterizer r;
    GlyphCache::addOutline(r, key, &program, originX, originY);
    std::vector<double> grid(static_cast<size_t>(width) * height, 0.0);
    r.begin(0, 0, width, height);
    int y, x, n;
    const uint8_t* coverage;
    while (r.nextRow(y, x, coverage, n)) {
        for (int i = 0; i < n; ++i) grid[static_cast<size_t>(y) * width + x + i] = coverage[i] / 255.0;
    }
    return grid;
}

}  // namespace

TEST(flatten_cuts_a_curve_into_as_many_pieces_as_its_size_needs) {
    Outline arc;
    arc.moveTo({0, 0});
    arc.quadTo({0, 1000}, {1000, 1000});
    arc.lineTo({1000, 0});
    arc.close();
    size_t last = 0;
    for (double scale : {0.002, 0.02, 0.2, 2.0}) {
        const Matrix m{scale, 0, 0, -scale, 3, 5};
        const auto contours = flatten(arc, m);
        CHECK_EQ(contours.size(), size_t(1));
        const std::vector<Point>& c = contours[0];
        // More pieces for a larger curve, and few for one of a few pixels.
        CHECK(c.size() >= last);
        last = c.size();
        if (scale == 0.002) CHECK(c.size() <= 6);
        if (scale == 2.0) CHECK(c.size() >= 40 && c.size() <= 200);
        // The curve's own ends and the straight piece after it are kept.
        CHECK_NEAR(c.front().x, 3.0, 1e-9);
        CHECK_NEAR(c.front().y, 5.0, 1e-9);
        CHECK_NEAR(c.back().x, 3 + 1000 * scale, 1e-9);
        CHECK_NEAR(c.back().y, 5.0, 1e-9);
        // No point of the curve is further than a twentieth of a pixel from
        // the pieces: each of 2000 points is measured against all of them.
        const Point a = m.apply({0, 0}), control = m.apply({0, 1000}), b = m.apply({1000, 1000});
        double worst = 0;
        for (int i = 0; i <= 2000; ++i) {
            const Point p = onQuad(a, control, b, i / 2000.0);
            double nearest = 1e9;
            for (size_t k = 0; k + 2 < c.size(); ++k) {   // the pieces of the curve: all but the last two points' piece
                const Point u = c[k], v = c[k + 1];
                const double dx = v.x - u.x, dy = v.y - u.y, length2 = dx * dx + dy * dy;
                const double t = length2 > 0 ? std::clamp(((p.x - u.x) * dx + (p.y - u.y) * dy) / length2, 0.0, 1.0) : 0;
                nearest = std::min(nearest, std::hypot(p.x - (u.x + t * dx), p.y - (u.y + t * dy)));
            }
            worst = std::max(worst, nearest);
        }
        CHECK(worst <= 0.0501);
    }

    // Straight contours come through point for point, and an outline whose
    // points are not all there ends where they run out.
    Outline box;
    box.moveTo({0, 0});
    box.lineTo({0, 10});
    box.lineTo({10, 10});
    box.close();
    box.moveTo({20, 0});
    box.lineTo({30, 0});
    box.close();
    const auto two = flatten(box, Matrix{});
    CHECK_EQ(two.size(), size_t(2));
    CHECK_EQ(two[0].size(), size_t(3));
    CHECK_EQ(two[1].size(), size_t(2));
    box.ops.push_back(Outline::Op::Quad);
    CHECK_EQ(flatten(box, Matrix{}).size(), size_t(2));

    // Numbers that are no numbers leave a shape that the rasterizer drops.
    const double nan = std::nan("");
    Rasterizer r;
    fillOutline(r, arc, Matrix{nan, 0, 0, nan, 0, 0});
    strokeOutline(r, arc, Matrix{nan, 0, 0, nan, 0, 0}, 2);
    fillOutline(r, arc, Matrix{1e300, 0, 0, 1e300, 0, 0});
    strokeOutline(r, arc, Matrix{1, 0, 0, 1, 0, 0}, nan);
    CHECK(r.empty());
}

TEST(stroke_draws_corners_to_a_point_until_they_get_too_long) {
    // A line 4 wide from the left to (60, 40), then back at an angle.
    auto reach = [](double degrees, Join join) {
        const double angle = degrees * 3.14159265358979323846 / 180;
        const std::vector<Point> line = {{10, 40}, {60, 40}, {60 - 40 * std::cos(angle), 40 + 40 * std::sin(angle)}};
        Rasterizer r;
        strokeLine(r, line, false, 2, join);
        // A slanted edge of the point is what says how far right it goes.
        std::vector<uint8_t> row;
        int x0, y0, x1, y1;
        r.bounds(x0, y0, x1, y1);
        r.begin(x0, y0, x1, y1);
        int y, x, n, right = 0;
        const uint8_t* coverage;
        while (r.nextRow(y, x, coverage, n)) {
            for (int i = 0; i < n; ++i) {
                if (coverage[i] > 0) right = std::max(right, x + i + 1);
            }
        }
        return right;
    };
    // At 60 degrees the point is 2 / sin 30 = 4 long, along the bisector:
    // 3.46 to the right of the corner. A round corner stops at 2.
    CHECK_EQ(reach(60, Join::Miter), 64);
    CHECK_EQ(reach(60, Join::Round), 62);
    // At 10 degrees it would be 11.5 line widths long, over the limit of
    // 10, and is cut off flat; at 12 degrees (9.6) it is drawn, 19 to the
    // right (the last pixel is the one its tip, too fine to show, is in).
    CHECK_EQ(reach(10, Join::Miter), 61);
    CHECK_EQ(reach(12, Join::Miter), 79);
    // A square corner is filled out to the corner of the square.
    Rasterizer r;
    strokeLine(r, {{10, 10}, {30, 10}, {30, 30}, {10, 30}}, true, 2, Join::Miter);
    r.begin(0, 0, 40, 40);
    int y, x, n;
    const uint8_t* coverage;
    double area = 0;
    int corner = -1;
    while (r.nextRow(y, x, coverage, n)) {
        for (int i = 0; i < n; ++i) area += coverage[i] / 255.0;
        if (y == 8 && x <= 8) corner = coverage[8 - x];
    }
    CHECK_EQ(corner, 255);
    CHECK_NEAR(area, 24.0 * 24 - 16 * 16, 0.01);
}

TEST(glyphdraw_fills_a_glyph_where_and_as_large_as_the_page_says) {
    // 100 point type at (100, 200): the square of A is 50 points wide from
    // x = 110, and stands on the baseline. Rows count from the top, 792.
    pdf::PageContent content;
    const Pixmap p = draw(pageWith(squares(), "BT /F1 100 Tf 100 200 Td (A) Tj ET"), 1, nullptr, &content);
    CHECK(contains(content.fonts.at("F1")->describe(), "embedded TrueType program read (5 glyphs), drawn from the program"));
    CHECK_EQ(content.list.runs[0].glyphs[0].glyph, 1);
    CHECK_EQ(content.glyphsWithoutShape, size_t(0));
    const InkBox box = inkBox(p);
    CHECK_EQ(box.x0, 110);
    CHECK_EQ(box.x1, 160);
    CHECK_EQ(box.y0, 792 - 250);
    CHECK_EQ(box.y1, 792 - 200);
    CHECK_NEAR(ink(p), 2500.0, 0.001);
    CHECK_EQ(rgb(p, 110, 542), 0x000000u);
    CHECK_EQ(rgb(p, 159, 591), 0x000000u);
    CHECK_EQ(rgb(p, 109, 560), 0xFFFFFFu);

    // Edges that fall inside a pixel give it their share of grey: half a
    // pixel to the right, a quarter of a pixel up.
    const Pixmap q = draw(pageWith(squares(), "BT /F1 100 Tf 100.5 200.25 Td (A) Tj ET"));
    CHECK_NEAR(ink(q), 2500.0, 0.5);
    CHECK_NEAR(grey(q, 110, 560), 127, 1);   // half covered
    CHECK_NEAR(grey(q, 160, 560), 127, 1);
    CHECK_EQ(grey(q, 111, 560), 0);
    CHECK_NEAR(grey(q, 130, 541), 191, 1);   // a quarter covered: the top row
    CHECK_NEAR(grey(q, 130, 591), 64, 1);    // three quarters: the bottom row
    CHECK_NEAR(grey(q, 110, 541), 223, 2);   // an eighth: the corner

    // The colour, the size of the type and the scale of the picture.
    const Pixmap red = draw(pageWith(squares(), "1 0 0 rg BT /F1 20 Tf 100 200 Td (A) Tj ET"), 3);
    CHECK_EQ(rgb(red, 330, 3 * 792 - 615), 0xFF0000u);
    CHECK_NEAR(ink(red, 8), 30.0 * 30, 0.001);
    CHECK_NEAR(ink(red, 16), 0.0, 0.001);

    // Turned a quarter: the baseline runs up the page from (300, 300).
    const Pixmap turned = draw(pageWith(squares(), "BT /F1 100 Tf 0 1 -1 0 300 300 Tm (A) Tj ET"));
    const InkBox up = inkBox(turned);
    CHECK_EQ(up.x0, 250);
    CHECK_EQ(up.x1, 300);
    CHECK_EQ(up.y0, 792 - 360);
    CHECK_EQ(up.y1, 792 - 310);
}

TEST(glyphdraw_fills_by_the_winding_of_the_contours) {
    // A contour that runs the other way inside another is a hole.
    const Pixmap ring = draw(pageWith(squares(), "BT /F1 100 Tf 100 200 Td (B) Tj ET"));
    CHECK_NEAR(ink(ring), 2500.0 - 900, 0.001);
    CHECK_EQ(rgb(ring, 135, 792 - 225), 0xFFFFFFu);
    CHECK_EQ(rgb(ring, 115, 792 - 225), 0x000000u);
    // Two that run the same way and overlap are filled once, with no hole
    // and nothing darker where both are.
    const Pixmap both = draw(pageWith(squares(), "0.5 g BT /F1 100 Tf 100 200 Td (C) Tj ET"));
    CHECK_EQ(grey(both, 132, 792 - 222), 128);   // in both squares
    CHECK_EQ(grey(both, 115, 792 - 210), 128);   // in one
    CHECK_NEAR(ink(both), (2 * 900 - 225) * 127.0 / 255, 0.01);
}

TEST(glyphdraw_sample_font_covers_what_its_outlines_enclose) {
    // Every glyph of the sample font, with its curves, rings, overlapping
    // bars and parts, off the pixel grid, from 40 pixels to the em down to
    // 5.6, which is 4 point type at 100 dots per inch: each pixel must be
    // covered as far as the outline is found to cover it by trying many
    // points in the pixel (256 at the largest size, 4096 at the smallest,
    // where a bar is half a pixel thick).
    std::string why;
    const auto program = TrueType::read(ttfwriter::write(samplefont::make()), &why);
    CHECK(program != nullptr);
    if (!program) return;
    struct Off {
        int drawn = 0;
        double pixel = 0;   // the furthest any pixel's share is off
        double glyph = 0;   // the furthest any glyph's area is off, in pixels
        double all = 0;     // the area of all glyphs together, as a share of what it should be
    };
    auto measure = [&](double emPx, int points) {
        const int width = static_cast<int>(emPx) + 4, height = static_cast<int>(emPx * 1.4) + 4;
        const double originX = 2.3, originY = std::floor(emPx * 1.1) + 2.6;
        Off off;
        double allExpected = 0, allGot = 0;
        for (int g = 0; g < program->glyphCount(); ++g) {
            TrueType::Glyph glyph;
            CHECK(program->glyph(g, glyph));
            if (glyph.outline.empty()) continue;
            ++off.drawn;
            const double unit = emPx / program->unitsPerEm();
            const std::vector<double> expected =
                covered(glyph.outline, Matrix{unit, 0, 0, -unit, originX, originY}, width, height, points);
            const std::vector<double> got = rasterized(*program, g, emPx, originX, originY, width, height);
            double sumExpected = 0, sumGot = 0;
            for (size_t i = 0; i < expected.size(); ++i) {
                off.pixel = std::max(off.pixel, std::fabs(expected[i] - got[i]));
                sumExpected += expected[i];
                sumGot += got[i];
            }
            CHECK(sumExpected > emPx * emPx * 0.002);
            off.glyph = std::max(off.glyph, std::fabs(sumGot - sumExpected));
            allExpected += sumExpected;
            allGot += sumGot;
        }
        off.all = allGot / allExpected;
        return off;
    };
    for (double emPx : {40.0, 16.7, 11.1, 8.3, 5.6}) {
        const Off off = measure(emPx, emPx > 20 ? 16 : emPx > 10 ? 32 : 64);
        CHECK_EQ(off.drawn, 98);       // all but the three kinds of space
        CHECK(off.pixel <= 0.08);      // one pixel's share
        // A glyph's whole area, and all the glyphs together. What is left
        // is the straight pieces that stand for curves: they lie inside a
        // rounding, each within a twentieth of a pixel of it, so a round
        // shape encloses a little less than its outline, and at the
        // smallest size, where a dot is an octagon, the font as a whole
        // has half a percent less ink than its outlines enclose.
        CHECK(off.glyph <= 0.04 * emPx + 0.1);
        CHECK_NEAR(off.all, 1.0, emPx > 10 ? 0.004 : 0.006);
    }
}

TEST(glyphdraw_keeps_glyphs_and_draws_those_too_large_to_keep) {
    const std::string pdf = pageWith(squares(), "BT /F1 100 Tf 100 200 Td (AAB) Tj ET");
    auto doc = pdf::Document::fromBytes(pdf);
    const pdf::PageContent content = pdf::interpretPage(*doc, 0);
    GlyphCache cache;
    auto drawn = [&](const pdf::PageContent& page, double scale) {
        int w, h;
        const Matrix m = pageToDevice(doc->page(0), scale, &w, &h);
        Pixmap out(w, h, 0xFFFFFFFF);
        drawDisplayList(page.list, m, out, cache);
        return out;
    };
    // 240 pixels to the em: kept, and the second A is the first one again.
    const Pixmap kept = drawn(content, 2.4);
    CHECK_EQ(cache.entries(), size_t(2));
    CHECK_EQ(cache.misses(), size_t(2));
    CHECK_EQ(cache.hits(), size_t(1));
    CHECK_NEAR(ink(kept), (2 * 2500 + 1600) * 2.4 * 2.4, 0.01);
    // The page read again has the same font, and so the same glyphs.
    const Pixmap again = drawn(pdf::interpretPage(*doc, 0), 2.4);
    CHECK_EQ(cache.misses(), size_t(2));
    CHECK_EQ(cache.hits(), size_t(4));
    CHECK(again.px == kept.px);
    // The file opened again has another font to the cache, though its
    // bytes are the same: no glyph of one font is taken for another's.
    const Pixmap other = draw(pdf, 2.4, &cache);
    CHECK_EQ(cache.misses(), size_t(4));
    CHECK(other.px == kept.px);

    // 260 pixels to the em: drawn where they go, and not kept.
    const size_t before = cache.entries();
    const Pixmap direct = drawn(content, 2.6);
    CHECK_EQ(cache.entries(), before);
    CHECK_NEAR(ink(direct), (2 * 2500 + 1600) * 2.6 * 2.6, 0.01);

    // 6000 pixels to the em, on a picture of 100 by 100 whose corner is
    // 10 pixels outside the top left of the first square: the part of the
    // glyph that is on the picture is drawn, and no more is worked out.
    Pixmap corner(100, 100, 0xFFFFFFFF);
    drawDisplayList(content.list, Matrix{60, 0, 0, -60, 10 - 60 * 110.0, 10 + 60 * 250.0}, corner, cache);
    CHECK_NEAR(ink(corner), 90.0 * 90, 0.001);
    CHECK_EQ(rgb(corner, 9, 50), 0xFFFFFFu);
    CHECK_EQ(rgb(corner, 10, 10), 0x000000u);

    // A font may put its points any distance from the origin: this one
    // has 16 units to the em and a square 6000 units wide around it, 4500
    // points at this size. It is drawn, on what there is of the page, and
    // not kept as a picture of that size.
    ttfwriter::Font wide;
    wide.unitsPerEm = 16;
    wide.glyphs.push_back(shape(".notdef", {square(0, 0, 8, 8)}));
    wide.glyphs.push_back(shape("A", {square(-3000, -3000, 3000, 3000)}));
    ttfwriter::CodeMap map;
    map.glyphs = {{'A', 1}};
    wide.codeMaps.push_back(map);
    GlyphCache small;
    const Pixmap all = draw(pageWith(wide, "BT /F1 12 Tf 300 400 Td (A) Tj ET"), 0.25, &small);
    CHECK_NEAR(ink(all), 1.0 * all.w * all.h, 0.001);
    CHECK(small.bytes() < 4096);
    // And one far off the page is not drawn onto it.
    const Pixmap none = draw(pageWith(wide, "BT /F1 12 Tf 300 9000 Td (A) Tj ET"), 0.25, &small);
    CHECK_NEAR(ink(none), 0.0, 0.001);
}

TEST(glyphdraw_outlines_text_along_the_outline) {
    // Mode 1: a line 4 wide along the square of 50, half of it inside and
    // half outside, with square corners: 54 * 54 - 46 * 46 pixels.
    const Pixmap line = draw(pageWith(squares(), "0 0 1 RG 4 w BT /F1 100 Tf 100 200 Td 1 Tr (A) Tj ET"));
    CHECK_NEAR(ink(line, 16), 54.0 * 54 - 46 * 46, 0.01);
    CHECK_NEAR(ink(line, 0), 0.0, 0.001);
    CHECK_EQ(rgb(line, 108, 792 - 252), 0x0000FFu);   // the corner of the corner
    CHECK_EQ(rgb(line, 111, 792 - 225), 0x0000FFu);
    CHECK_EQ(rgb(line, 135, 792 - 225), 0xFFFFFFu);
    CHECK_EQ(rgb(line, 107, 792 - 225), 0xFFFFFFu);
    const InkBox box = inkBox(line);
    CHECK_EQ(box.x0, 108);
    CHECK_EQ(box.x1, 162);

    // Mode 2: filled, and the line over the fill.
    const Pixmap both = draw(pageWith(squares(), "1 0 0 rg 0 0 1 RG 4 w BT /F1 100 Tf 100 200 Td 2 Tr (A) Tj ET"));
    CHECK_EQ(rgb(both, 135, 792 - 225), 0xFF0000u);
    CHECK_EQ(rgb(both, 111, 792 - 225), 0x0000FFu);
    CHECK_EQ(rgb(both, 109, 792 - 225), 0x0000FFu);

    // The hole of a ring has a line around it too.
    const Pixmap ring = draw(pageWith(squares(), "2 w BT /F1 100 Tf 100 200 Td 1 Tr (B) Tj ET"));
    CHECK_NEAR(ink(ring), (52.0 * 52 - 48 * 48) + (32 * 32 - 28 * 28), 0.01);
}

TEST(glyphdraw_clips_to_the_glyphs_of_a_program) {
    // Mode 7 makes the small square the clip; the square of the same font
    // at 1000 points, which covers it and much more, shows only inside it.
    const Pixmap p = draw(pageWith(squares(), "BT /F1 100 Tf 100 200 Td 7 Tr (A) Tj ET "
                                              "BT /F1 1000 Tf 0 Tr 0 0 Td (A) Tj ET"));
    const InkBox box = inkBox(p);
    CHECK_EQ(box.x0, 110);
    CHECK_EQ(box.x1, 160);
    CHECK_EQ(box.y0, 792 - 250);
    CHECK_EQ(box.y1, 792 - 200);
    CHECK_NEAR(ink(p), 2500.0, 0.001);
}

TEST(glyphdraw_leaves_to_the_built_in_font_what_a_program_cannot_give) {
    // D is made of a part the font does not have. Its place is taken by
    // the D of the built-in font, and the page says so.
    pdf::PageContent content;
    const Pixmap p = draw(pageWith(squares(), "BT /F1 100 Tf 100 200 Td (AD) Tj ET"), 1, nullptr, &content);
    CHECK_EQ(content.glyphsStoodInFor, size_t(1));
    CHECK_EQ(content.list.runs[0].glyphs[0].glyph, 1);
    CHECK_EQ(content.list.runs[0].glyphs[1].glyph, -1);
    const InkBox box = inkBox(p);
    CHECK_EQ(box.x0, 110);
    CHECK(box.x1 > 180 && box.x1 <= 240);   // the D, within its advance of 70 from 170
    CHECK(ink(p) > 2500 + 100);

    // A code the program has no glyph for shows the glyph it keeps for
    // that, its first: here a box of 10.
    const Pixmap missing = draw(pageWith(squares(), "BT /F1 100 Tf 100 200 Td (Z) Tj ET"), 1, nullptr, &content);
    CHECK_EQ(content.list.runs[0].glyphs[0].glyph, 0);
    CHECK_EQ(content.glyphsStoodInFor, size_t(0));
    CHECK_NEAR(ink(missing), 100.0, 0.001);
    CHECK_EQ(inkBox(missing).x0, 100);

    // A program without a code map or names says nothing about which glyph
    // a code is. Its text is left to the built-in font, which shows the
    // right letters, and not drawn as a row of the box for what is missing.
    ttfwriter::Font mute = squares();
    mute.codeMaps.clear();
    mute.postFormat = 3;
    const Pixmap stood = draw(pageWith(mute, "BT /F1 100 Tf 100 200 Td (A) Tj ET"), 1, nullptr, &content);
    const auto font = content.fonts.at("F1");
    CHECK(font->program != nullptr);
    CHECK(!font->drawnFromProgram());
    CHECK(contains(font->describe(), "embedded TrueType program read (5 glyphs), drawn with built-in sans"));
    CHECK_EQ(content.list.runs[0].glyphs[0].glyph, -1);
    CHECK_EQ(content.glyphsStoodInFor, size_t(0));
    const double letter = ink(stood);
    CHECK(letter > 300 && letter < 2000);   // an A drawn with a pen, not a square
}

TEST(glyphdraw_composite_font_is_drawn_by_glyph_number_without_a_map_of_its_text) {
    // Identity-H with a program in the file: the codes are glyph numbers,
    // and the shapes need no /ToUnicode map. Only the text is missing, which
    // `dump` says; there is nothing to say next to the page.
    pdfwriter::Writer w;
    pdfwriter::CompositeFont font;
    font.baseFont = "ABCDEF+Squares";
    font.descriptorEntries = "/FontFile2 " + w.addFontFile(ttfwriter::write(squares()));
    font.cidEntries = "/DW 700";
    const std::string name = w.addFont(font);
    w.addPage().raw("BT /" + name + " 100 Tf 100 200 Td <00010002> Tj ET");
    pdf::PageContent content;
    const Pixmap p = draw(w.build(), 1, nullptr, &content);
    CHECK_EQ(content.list.runs[0].glyphs[0].glyph, 1);
    CHECK_EQ(content.list.runs[0].glyphs[1].glyph, 2);
    CHECK_EQ(content.glyphsWithoutShape, size_t(0));
    CHECK(content.fontTrouble.empty());
    CHECK_EQ(content.warnings.size(), size_t(1));
    if (!content.warnings.empty()) {
        CHECK(contains(content.warnings[0], "does not say what its characters are (it has no /ToUnicode map): they are drawn "
                                            "from the font's program, but their text cannot be read"));
    }
    // The square, and 70 points on the square with a hole.
    CHECK_NEAR(ink(p), 2500.0 + 1600, 0.001);
    const InkBox box = inkBox(p);
    CHECK_EQ(box.x0, 110);
    CHECK_EQ(box.x1, 230);
    CHECK_EQ(rgb(p, 205, 792 - 225), 0xFFFFFFu);
}
