#include <cmath>
#include <string>
#include <vector>

#include "check.h"
#include "helpers.h"
#include "pdf/text.h"
#include "render/glyphcache.h"
#include "render/renderer.h"

using namespace minipdf;
using namespace minipdf::pdf;
using Op = font::Outline::Op;

namespace {

const double kPi = 3.14159265358979323846;

// The path of a shape as text: "M 0 0 L 10 0 Z".
std::string pathText(const font::Outline& path) {
    std::string out;
    size_t at = 0;
    auto point = [&] {
        const Point p = path.points[at++];
        return " " + formatNumber(p.x, 3) + " " + formatNumber(p.y, 3);
    };
    for (Op op : path.ops) {
        if (!out.empty()) out += ' ';
        switch (op) {
            case Op::Move: out += "M" + point(); break;
            case Op::Line: out += "L" + point(); break;
            case Op::Quad: out += "Q" + point(); out += point(); break;
            case Op::Cubic: out += "C" + point(); out += point(); out += point(); break;
            case Op::Close: out += "Z"; break;
        }
    }
    return out;
}

bool anyWarning(const PageContent& c, const std::string& part) {
    for (const std::string& w : c.warnings) {
        if (w.find(part) != std::string::npos) return true;
    }
    return false;
}

// A page of `size` points each way, drawn at `scale` pixels to the point.
Pixmap draw(const std::string& content, double size = 20, double scale = 1, const std::string& pageEntries = "") {
    const std::string box = "[0 0 " + pdfwriter::num(size) + " " + pdfwriter::num(size) + "]";
    auto doc = Document::fromBytes(onePagePdf(content, box, pageEntries));
    PageContent c = interpretPage(*doc, 0);
    CHECK(c.error.empty());
    int w, h;
    const Matrix m = pageToDevice(doc->page(0), scale, &w, &h);
    Pixmap out(w, h, 0xFFFFFFFF);
    GlyphCache cache;
    drawDisplayList(c.list, m, out, cache);
    return out;
}

// How much black a pixel has, 0 to 255, going by its blue.
int black(const Pixmap& p, int x, int y) { return 255 - static_cast<int>(p.at(x, y) & 0xFF); }

// The black of the whole picture, in whole pixels.
double ink(const Pixmap& p) {
    double sum = 0;
    for (uint32_t v : p.px) sum += 255 - (v & 0xFF);
    return sum / 255;
}

// A circle of four curves, counter-clockwise or clockwise.
std::string circle(double cx, double cy, double r, bool clockwise = false) {
    using pdfwriter::num;
    const double k = 0.5522847498 * r, s = clockwise ? -1 : 1;
    auto curve = [&](double x1, double y1, double x2, double y2, double x3, double y3) {
        return num(x1) + " " + num(y1) + " " + num(x2) + " " + num(y2) + " " + num(x3) + " " + num(y3) + " c ";
    };
    return num(cx + r) + " " + num(cy) + " m " + curve(cx + r, cy + s * k, cx + k, cy + s * r, cx, cy + s * r) +
           curve(cx - k, cy + s * r, cx - r, cy + s * k, cx - r, cy) +
           curve(cx - r, cy - s * k, cx - k, cy - s * r, cx, cy - s * r) +
           curve(cx + k, cy - s * r, cx + r, cy - s * k, cx + r, cy) + "h ";
}

// The share of each pixel of a width x height grid that a path covers, the
// slow way: n by n points in every pixel, each inside when the path winds
// around it a number of times that is not 0, or with `evenOdd` an odd
// number of times. Every curve is cut into 200 pieces, whatever its size,
// and every subpath is closed.
std::vector<double> covered(const font::Outline& path, const Matrix& m, int width, int height, int n, bool evenOdd) {
    struct Piece {
        Point a, b;
    };
    std::vector<Piece> pieces;
    size_t next = 0;
    Point start, at;
    auto take = [&] { return m.apply(path.points[next++]); };
    for (Op op : path.ops) {
        if (op == Op::Move) {
            pieces.push_back({at, start});
            start = at = take();
        } else if (op == Op::Line) {
            const Point to = take();
            pieces.push_back({at, to});
            at = to;
        } else if (op == Op::Cubic) {
            const Point c1 = take(), c2 = take(), to = take();
            Point from = at;
            for (int i = 1; i <= 200; ++i) {
                const double t = i / 200.0, u = 1 - t;
                const Point p{u * u * u * at.x + 3 * u * u * t * c1.x + 3 * u * t * t * c2.x + t * t * t * to.x,
                              u * u * u * at.y + 3 * u * u * t * c1.y + 3 * u * t * t * c2.y + t * t * t * to.y};
                pieces.push_back({from, p});
                from = p;
            }
            at = to;
        } else if (op == Op::Close) {
            pieces.push_back({at, start});
            at = start;
        }
    }
    pieces.push_back({at, start});
    std::vector<double> share(static_cast<size_t>(width) * height, 0);
    for (int py = 0; py < height; ++py) {
        for (int px = 0; px < width; ++px) {
            int inside = 0;
            for (int sy = 0; sy < n; ++sy) {
                for (int sx = 0; sx < n; ++sx) {
                    const double x = px + (sx + 0.5) / n, y = py + (sy + 0.5) / n;
                    int winding = 0;
                    for (const Piece& piece : pieces) {
                        const bool down = piece.a.y <= y && piece.b.y > y, up = piece.b.y <= y && piece.a.y > y;
                        if (!down && !up) continue;
                        const double cross = piece.a.x + (y - piece.a.y) / (piece.b.y - piece.a.y) * (piece.b.x - piece.a.x);
                        if (cross > x) winding += down ? 1 : -1;
                    }
                    if (evenOdd ? winding % 2 != 0 : winding != 0) ++inside;
                }
            }
            share[static_cast<size_t>(py) * width + px] = static_cast<double>(inside) / (n * n);
        }
    }
    return share;
}

}  // namespace

TEST(shapes_rectangle_is_four_corners_and_a_close) {
    PageContent c = contentOf("0.2 0.4 0.6 rg 10 20 30 40 re f");
    CHECK(c.warnings.empty());
    CHECK(c.notDrawn.empty());
    CHECK_EQ(c.list.shapes.size(), size_t(1));
    CHECK_EQ(pathText(c.list.shapes[0].path), std::string("M 10 20 L 40 20 L 40 60 L 10 60 Z"));
    CHECK_EQ(c.list.shapes[0].color.rgb(), 0x336699u);
    CHECK_EQ(c.list.shapes[0].clip, -1);
}

TEST(shapes_lines_and_the_three_curve_operators) {
    PageContent c = contentOf("1 2 m 3 4 l 5 6 7 8 9 10 c 11 12 13 14 v 15 16 17 18 y h f");
    CHECK(c.warnings.empty());
    CHECK_EQ(c.list.shapes.size(), size_t(1));
    // v starts with the point it comes from as its first control point, and
    // y ends with the point it goes to as its second.
    CHECK_EQ(pathText(c.list.shapes[0].path),
             std::string("M 1 2 L 3 4 C 5 6 7 8 9 10 C 9 10 11 12 13 14 C 15 16 17 18 17 18 Z"));
}

TEST(shapes_points_go_through_the_matrix_in_force) {
    PageContent c = contentOf("q 2 0 0 3 5 7 cm 0 0 10 10 re f 1 1 m 2 1 l 2 2 3 2 3 3 c f Q 0 0 10 10 re f");
    CHECK_EQ(c.list.shapes.size(), size_t(3));
    CHECK_EQ(pathText(c.list.shapes[0].path), std::string("M 5 7 L 25 7 L 25 37 L 5 37 Z"));
    CHECK_EQ(pathText(c.list.shapes[1].path), std::string("M 7 10 L 9 10 C 9 13 11 13 11 16"));
    CHECK_EQ(pathText(c.list.shapes[2].path), std::string("M 0 0 L 10 0 L 10 10 L 0 10 Z"));
}

TEST(shapes_subpaths) {
    // After h the next piece starts a subpath where the closed one started.
    PageContent c = contentOf("1 1 m 9 1 l 9 9 l h 1 5 l 5 9 l f");
    CHECK_EQ(pathText(c.list.shapes[0].path), std::string("M 1 1 L 9 1 L 9 9 Z M 1 1 L 1 5 L 5 9"));
    // The same after re, whose subpath starts at its first corner.
    c = contentOf("2 3 4 5 re 0 0 l 9 0 l f");
    CHECK_EQ(pathText(c.list.shapes[0].path), std::string("M 2 3 L 6 3 L 6 8 L 2 8 Z M 2 3 L 0 0 L 9 0"));
    // Several subpaths are one shape; an m that nothing is drawn from adds nothing.
    c = contentOf("0 0 m 5 5 m 9 5 l 9 9 l h 20 20 m 1 1 3 3 re 30 30 m f");
    CHECK_EQ(c.list.shapes.size(), size_t(1));
    CHECK_EQ(pathText(c.list.shapes[0].path), std::string("M 5 5 L 9 5 L 9 9 Z M 1 1 L 4 1 L 4 4 L 1 4 Z M 30 30"));
    // h twice closes once, and h with no path does nothing.
    c = contentOf("h 0 0 m 5 0 l 5 5 l h h f");
    CHECK(c.warnings.empty());
    CHECK_EQ(pathText(c.list.shapes[0].path), std::string("M 0 0 L 5 0 L 5 5 Z"));
}

TEST(shapes_painting_operators) {
    // f and F fill; every painting operator and n leave no path behind.
    PageContent c = contentOf("0 0 5 5 re f 10 0 5 5 re F 20 0 5 5 re n 30 0 m 35 0 l 35 5 l f f");
    CHECK(c.notDrawn.empty());
    CHECK_EQ(c.list.shapes.size(), size_t(3));
    CHECK_EQ(pathText(c.list.shapes[2].path), std::string("M 30 0 L 35 0 L 35 5"));

    // B and b fill as well, b after closing the path, and the operators
    // with a star fill by the even-odd rule. (B and b also draw the line
    // along the path, as S and s do: tests/test_lines.cpp.)
    c = contentOf("0 0 5 5 re B 0 0 m 5 0 l 5 5 l b 0 0 5 5 re S 0 0 m 5 5 l s "
                  "0 0 5 5 re f* 0 0 5 5 re B* 0 0 m 5 0 l 5 5 l b* 0 0 5 5 re f");
    CHECK(c.warnings.empty());
    CHECK(c.notDrawn.empty());
    std::vector<const Shape*> fills;
    for (const Shape& shape : c.list.shapes) {
        if (!shape.stroked) fills.push_back(&shape);
    }
    CHECK_EQ(fills.size(), size_t(6));
    const bool evenOdd[] = {false, false, true, true, true, false};
    for (size_t i = 0; i < 6 && i < fills.size(); ++i) CHECK_EQ(fills[i]->evenOdd, evenOdd[i]);
    CHECK_EQ(pathText(fills[1]->path), std::string("M 0 0 L 5 0 L 5 5 Z"));
    CHECK_EQ(pathText(fills[4]->path), std::string("M 0 0 L 5 0 L 5 5 Z"));

    // A path that encloses nothing is no shape.
    c = contentOf("f 5 5 m f 5 5 m h f");
    CHECK(c.list.shapes.empty());
    CHECK(c.warnings.empty());
}

TEST(shapes_take_the_fill_colour_at_the_time_of_filling) {
    PageContent c = contentOf("1 0 0 rg 0 0 5 5 re 0 0 1 rg f 0.5 g 0 0 5 5 re f 0 1 0 0 k 0 0 5 5 re f "
                              "q 1 1 0 rg Q 0 0 5 5 re f 1 0 0 RG 0 0 5 5 re f");
    CHECK_EQ(c.list.shapes.size(), size_t(5));
    CHECK_EQ(c.list.shapes[0].color.rgb(), 0x0000FFu);
    CHECK_EQ(c.list.shapes[1].color.rgb(), 0x808080u);
    CHECK_EQ(c.list.shapes[2].color.rgb(), 0xFF00FFu);
    CHECK_EQ(c.list.shapes[3].color.rgb(), 0xFF00FFu);  // Q brought the colour back
    CHECK_EQ(c.list.shapes[4].color.rgb(), 0xFF00FFu);  // the stroke colour is not the fill's
}

TEST(shapes_filled_with_a_pattern_are_left_out) {
    // A pattern is no colour that can be painted with yet: such a shape is
    // counted, not drawn in whatever colour was there before.
    PageContent c = contentOf("1 0 0 rg /Pattern cs /P1 scn 0 0 5 5 re f 0.5 0.5 0.5 /P2 scn 0 0 5 5 re f "
                              "q 0 1 0 rg 0 0 5 5 re f Q 0 0 5 5 re f /DeviceRGB cs 0 0 1 sc 0 0 5 5 re f "
                              "/Pattern cs 0 0 5 5 re f 0 g 0 0 5 5 re f");
    CHECK(c.warnings.empty());
    CHECK_EQ(c.notDrawn.at("shapes filled with a pattern"), 4);
    CHECK_EQ(c.list.shapes.size(), size_t(3));
    CHECK_EQ(c.list.shapes[0].color.rgb(), 0x00FF00u);
    CHECK_EQ(c.list.shapes[1].color.rgb(), 0x0000FFu);
    CHECK_EQ(c.list.shapes[2].color.rgb(), 0x000000u);
}

TEST(shapes_and_text_keep_their_order) {
    PageContent c = contentOf("BT /F1 10 Tf 0 0 Td (a) Tj ET 0 0 5 5 re f 0 0 5 5 re f BT /F1 10 Tf (b) Tj ET 0 0 5 5 re f");
    CHECK_EQ(c.list.runs.size(), size_t(2));
    CHECK_EQ(c.list.shapes.size(), size_t(3));
    CHECK_EQ(c.list.order.size(), size_t(5));
    const DisplayList::Item::Kind kinds[] = {DisplayList::Item::Run, DisplayList::Item::Shape, DisplayList::Item::Shape,
                                             DisplayList::Item::Run, DisplayList::Item::Shape};
    const uint32_t indexes[] = {0, 0, 1, 1, 2};
    for (size_t i = 0; i < 5; ++i) {
        CHECK_EQ(c.list.order[i].kind, kinds[i]);
        CHECK_EQ(c.list.order[i].index, indexes[i]);
    }
    CHECK_EQ(extractText(c.list), std::string("a\nb\n"));
}

TEST(shapes_survive_nonsense) {
    // A line or curve with nothing to start from, too few numbers, a
    // number that is none, and points beyond any page: each is skipped
    // with a warning, and the shapes around it are kept.
    PageContent c = contentOf("5 5 l 1 2 3 4 5 6 c 3 4 v 0 0 5 5 re f 1 m 1 2 3 re (x) 2 l "
                              "0 0 m 99999999999 0 l 5 0 l 5 5 l f "
                              "100000000000 0 0 1 0 0 cm 1 0 m 2 0 l 2 2 l f");
    CHECK_EQ(c.list.shapes.size(), size_t(2));
    CHECK_EQ(pathText(c.list.shapes[0].path), std::string("M 0 0 L 5 0 L 5 5 L 0 5 Z"));
    CHECK_EQ(pathText(c.list.shapes[1].path), std::string("M 0 0 L 5 0 L 5 5"));
    CHECK(anyWarning(c, "operator l has no point to start from"));
    CHECK(anyWarning(c, "operator c has no point to start from"));
    CHECK(anyWarning(c, "operator v has too few operands"));
    CHECK(anyWarning(c, "operator m has too few operands"));
    CHECK(anyWarning(c, "operator re has too few operands"));
    CHECK(anyWarning(c, "operator l has an operand that is not a number"));
    CHECK(anyWarning(c, "operator l gives a point too far away to be on a page"));
    CHECK(anyWarning(c, "operator m gives a point too far away to be on a page"));
    CHECK(c.error.empty());

    // A matrix that is not one, and a number of 400 digits.
    c = contentOf("q 0 0 0 0 0 0 cm 0 0 5 5 re f Q 1 0 0 1 " + std::string(400, '9') + " 0 cm 0 0 5 5 re f");
    CHECK(c.error.empty());
    CHECK_EQ(c.list.shapes.size(), size_t(1));
    CHECK(anyWarning(c, "operator re gives a point too far away to be on a page"));
    Pixmap page(50, 50, 0xFFFFFFFF);
    GlyphCache cache;
    drawDisplayList(c.list, Matrix{1, 0, 0, -1, 0, 50}, page, cache);
    CHECK_EQ(inkBox(page).pixels, 0L);
}

TEST(shapes_a_page_of_shapes_alone_is_not_empty) {
    // Problems on a page that still draws a shape are warnings.
    PageContent c = contentOf("frobnicate 0 0 5 5 re f");
    CHECK(c.error.empty());
    CHECK_EQ(c.warnings.size(), size_t(1));
    // And when the shape was all there was and could not be read, the page says so.
    c = contentOf("frobnicate 0 0 5 re f");
    CHECK(!c.error.empty());
}

TEST(shapes_rectangle_coverage_is_exact) {
    // From 2.5 to 6.75 across and 3 to 8.5 up a page 20 high: rows 11.5 to 17 from the top.
    const Pixmap p = draw("2.5 3 4.25 5.5 re f");
    CHECK_EQ(black(p, 1, 14), 0);
    CHECK_EQ(black(p, 2, 14), 128);   // half a pixel wide
    CHECK_EQ(black(p, 3, 14), 255);
    CHECK_EQ(black(p, 5, 14), 255);
    CHECK_EQ(black(p, 6, 14), 191);   // three quarters
    CHECK_EQ(black(p, 7, 14), 0);
    CHECK_EQ(black(p, 4, 10), 0);
    CHECK_EQ(black(p, 4, 11), 128);   // half a pixel high
    CHECK_EQ(black(p, 2, 11), 64);    // the corner: a quarter
    CHECK_EQ(black(p, 4, 16), 255);
    CHECK_EQ(black(p, 4, 17), 0);
    CHECK_NEAR(ink(p), 4.25 * 5.5, 0.03);
}

TEST(shapes_thinner_than_a_pixel_have_the_ink_of_their_size) {
    // Upright and level bars from a twentieth of a pixel wide, wherever
    // they fall between the pixels, and a wedge that thins to nothing.
    for (double offset : {0.0, 0.13, 0.5, 0.77}) {
        std::string bars;
        double total = 0, at = 2 + offset;
        for (double width : {0.05, 0.1, 0.25, 0.5, 0.75}) {
            bars += pdfwriter::num(at) + " 3.3 " + pdfwriter::num(width) + " 12.4 re " + "22 " + pdfwriter::num(at) + " 12.4 " +
                    pdfwriter::num(width) + " re ";
            total += 2 * width * 12.4;
            at += width + 2.37;
        }
        CHECK_NEAR(ink(draw(bars + "f", 40)), total, 0.01 * total);
        const Pixmap wedge = draw("3 " + pdfwriter::num(10 + offset) + " m 37 " + pdfwriter::num(10.4 + offset) + " l 3 " +
                                  pdfwriter::num(10.8 + offset) + " l f", 40);
        CHECK_NEAR(ink(wedge), 0.5 * 0.8 * 34, 0.01 * 13.6);
    }
}

TEST(shapes_are_drawn_at_any_zoom_from_one_list) {
    for (double scale : {0.5, 1.0, 3.0, 7.3}) {
        const Pixmap p = draw("2.5 3 4.25 5.5 re 12 12 m 18 12 l 15 18 l f", 20, scale);
        CHECK_NEAR(ink(p), (4.25 * 5.5 + 18) * scale * scale, 0.002 * scale * scale * 41 + 0.05);
    }
}

TEST(shapes_colour_covers_what_is_below) {
    const Pixmap p = draw("1 0 0 rg 0 0 20 20 re f 0 0 1 rg 5 5 10 10 re f");
    CHECK_EQ(p.at(2, 2), 0xFFFF0000u);
    CHECK_EQ(p.at(10, 10), 0xFF0000FFu);
    CHECK_EQ(p.at(5, 14), 0xFF0000FFu);
    CHECK_EQ(p.at(4, 14), 0xFFFF0000u);
}

TEST(shapes_an_open_subpath_is_closed_by_the_fill) {
    const Pixmap open = draw("3 3 m 17 4 l 9 16 l f", 20, 2);
    const Pixmap closed = draw("3 3 m 17 4 l 9 16 l h f", 20, 2);
    CHECK(open.px == closed.px);
    // The triangle's area: half of |(14, 1) x (6, 13)|, at two pixels to the point.
    CHECK_NEAR(ink(open), 0.5 * (14 * 13 - 1 * 6) * 4, 0.5);
}

TEST(shapes_winding_decides_what_is_inside) {
    // A square inside a square: the other way round it is a hole, the same way it is not.
    const std::string outer = "2 2 m 18 2 l 18 18 l 2 18 l h ";
    const Pixmap hole = draw(outer + "6 6 m 6 14 l 14 14 l 14 6 l h f");
    CHECK_EQ(black(hole, 10, 10), 0);
    CHECK_EQ(black(hole, 4, 10), 255);
    CHECK_NEAR(ink(hole), 256 - 64, 1e-6);
    const Pixmap solid = draw(outer + "6 6 m 14 6 l 14 14 l 6 14 l h f");
    CHECK_EQ(black(solid, 10, 10), 255);
    CHECK_NEAR(ink(solid), 256, 1e-6);

    // Two squares across each other: filled once where both are the same
    // way round, and left out where they are not.
    const Pixmap once = draw("0.5 g 2 2 m 12 2 l 12 12 l 2 12 l h 8 8 m 18 8 l 18 18 l 8 18 l h f");
    CHECK_EQ(once.at(10, 10), 0xFF808080u);
    CHECK_EQ(once.at(4, 16), 0xFF808080u);   // y runs up the page and down the picture
    CHECK_EQ(once.at(16, 16), 0xFFFFFFFFu);
    const Pixmap apart = draw("0.5 g 2 2 m 12 2 l 12 12 l 2 12 l h 8 8 m 8 18 l 18 18 l 18 8 l h f");
    CHECK_EQ(apart.at(10, 10), 0xFFFFFFFFu);
    CHECK_EQ(apart.at(4, 16), 0xFF808080u);
    CHECK_EQ(apart.at(16, 4), 0xFF808080u);

    // A five-pointed star drawn as one line goes twice around its middle,
    // which is therefore inside.
    std::string star;
    for (int i = 0; i < 5; ++i) {
        const double a = (90 + 144 * i) * kPi / 180;
        star += pdfwriter::num(50 + 40 * std::cos(a)) + " " + pdfwriter::num(50 + 40 * std::sin(a)) + (i == 0 ? " m " : " l ");
    }
    const Pixmap middle = draw(star + "h f", 100);
    CHECK_EQ(black(middle, 50, 50), 255);
    CHECK_EQ(black(middle, 50, 20), 255);    // in the point at the top
    CHECK_EQ(black(middle, 30, 20), 0);      // beside it
}

TEST(shapes_even_odd_rule_decides_what_is_inside) {
    // A square inside a square is a hole whichever way round it runs.
    const std::string outer = "2 2 m 18 2 l 18 18 l 2 18 l h ";
    for (const char* inner : {"6 6 m 6 14 l 14 14 l 14 6 l h ", "6 6 m 14 6 l 14 14 l 6 14 l h "}) {
        const Pixmap hole = draw(outer + inner + "f*");
        CHECK_EQ(black(hole, 10, 10), 0);
        CHECK_EQ(black(hole, 4, 10), 255);
        CHECK_NEAR(ink(hole), 256 - 64, 1e-6);
    }
    // Three inside each other: the innermost is inside again.
    const Pixmap three = draw(outer + "5 5 10 10 re 8 8 4 4 re f*");
    CHECK_EQ(black(three, 10, 10), 255);
    CHECK_EQ(black(three, 6, 10), 0);
    CHECK_EQ(black(three, 3, 10), 255);
    CHECK_NEAR(ink(three), 256 - 100 + 16, 1e-6);
    CHECK_NEAR(ink(draw(outer + "5 5 10 10 re 8 8 4 4 re f")), 256, 1e-6);

    // Two squares across each other: the overlap is outside, whichever way they run.
    for (const char* second : {"8 8 m 18 8 l 18 18 l 8 18 l h ", "8 8 m 8 18 l 18 18 l 18 8 l h "}) {
        const Pixmap apart = draw(std::string("0.5 g 2 2 m 12 2 l 12 12 l 2 12 l h ") + second + "f*");
        CHECK_EQ(apart.at(10, 10), 0xFFFFFFFFu);
        CHECK_EQ(apart.at(4, 16), 0xFF808080u);
        CHECK_EQ(apart.at(16, 4), 0xFF808080u);
    }

    // The star that is one line: its middle, which the line goes around
    // twice, is outside, and its five points are inside.
    std::string star;
    for (int i = 0; i < 5; ++i) {
        const double a = (90 + 144 * i) * kPi / 180;
        star += pdfwriter::num(50 + 40 * std::cos(a)) + " " + pdfwriter::num(50 + 40 * std::sin(a)) + (i == 0 ? " m " : " l ");
    }
    const Pixmap open = draw(star + "h f*", 100), solid = draw(star + "h f", 100);
    CHECK_EQ(black(open, 50, 50), 0);
    CHECK_EQ(black(open, 50, 20), 255);    // in the point at the top
    CHECK_EQ(black(open, 30, 20), 0);      // beside it
    // The middle is a pentagon whose corners are 40 sin 18 / cos 36 from the centre.
    const double corner = 40 * std::sin(18 * kPi / 180) / std::cos(36 * kPi / 180);
    CHECK_NEAR(ink(solid) - ink(open), 2.5 * corner * corner * std::sin(72 * kPi / 180), 0.5);

    // Rings of circles: two the same way round are a ring, three a ring and a disc.
    const Pixmap ring = draw(circle(50, 50, 40) + circle(50, 50, 20) + "f*", 100);
    CHECK_EQ(black(ring, 50, 50), 0);
    CHECK_NEAR(ink(ring), kPi * (1600 - 400), 0.003 * kPi * 1200);
    const Pixmap target = draw(circle(50, 50, 40) + circle(50, 50, 28) + circle(50, 50, 16) + "f*", 100);
    CHECK_EQ(black(target, 50, 50), 255);
    CHECK_EQ(black(target, 50, 28), 0);
    CHECK_EQ(black(target, 50, 14), 255);
    CHECK_NEAR(ink(target), kPi * (1600 - 784 + 256), 0.004 * kPi * 1072);

    // B* and b* fill the same way, under a line along the path: here a white one of no width
    // to speak of, which leaves the hole open and the ring where it was.
    for (const char* both : {"B*", "b*"}) {
        const Pixmap outlined = draw("1 G 0.01 w " + circle(50, 50, 40) + circle(50, 50, 20) + both, 100);
        CHECK_EQ(black(outlined, 50, 50), 0);
        CHECK_EQ(black(outlined, 50, 15), 255);
        CHECK_NEAR(ink(outlined), ink(ring), 0.01 * ink(ring));
    }

    // Each shape has its own rule, and a shape far beyond the page keeps its holes.
    const Pixmap both = draw(outer + "6 6 8 8 re f* 1 0 0 rg 8 8 4 4 re 9 9 2 2 re f");
    CHECK_EQ(both.at(4, 10), 0xFF000000u);
    CHECK_EQ(both.at(7, 10), 0xFFFFFFFFu);
    CHECK_EQ(both.at(10, 10), 0xFFFF0000u);
    const Pixmap far = draw("-100000000 -100000000 200000000 200000000 re 5 5 10 10 re 8 8 4 4 re f*");
    CHECK_EQ(black(far, 2, 10), 255);
    CHECK_EQ(black(far, 6, 10), 0);
    CHECK_EQ(black(far, 10, 10), 255);
    CHECK_NEAR(ink(far), 400 - 100 + 16, 1e-6);
}

TEST(shapes_curves_enclose_what_they_should) {
    // A circle of four curves: its area, and the middle of each side.
    for (double scale : {1.0, 4.0}) {
        const Pixmap p = draw(circle(50, 50, 40) + "f", 100, scale);
        const double r = 40 * scale;
        // The curves are within 0.03% of a circle, and the straight pieces a twentieth of a pixel inside them.
        CHECK_NEAR(ink(p), kPi * r * r, 0.0006 * kPi * r * r + 2 * kPi * r * 0.05);
        CHECK_EQ(black(p, static_cast<int>(50 * scale), static_cast<int>(11 * scale)), 255);
        CHECK_EQ(black(p, static_cast<int>(50 * scale), static_cast<int>(8 * scale)), 0);
        CHECK_EQ(black(p, static_cast<int>(88 * scale), static_cast<int>(50 * scale)), 255);
        CHECK_EQ(black(p, static_cast<int>(92 * scale), static_cast<int>(50 * scale)), 0);
    }
    // A ring: the inner circle the other way round.
    const Pixmap ring = draw(circle(50, 50, 40) + circle(50, 50, 20, true) + "f", 100);
    CHECK_NEAR(ink(ring), kPi * (1600 - 400), 0.003 * kPi * 1200);
    CHECK_EQ(black(ring, 50, 50), 0);
    const Pixmap disc = draw(circle(50, 50, 40) + circle(50, 50, 20) + "f", 100);
    CHECK_EQ(black(disc, 50, 50), 255);

    // v and y are c with one control point given by the curve's own ends.
    const Pixmap leaf = draw("10 10 m 90 10 90 90 v 10 90 10 10 y f", 100, 2);
    const Pixmap same = draw("10 10 m 10 10 90 10 90 90 c 10 90 10 10 10 10 c f", 100, 2);
    CHECK(leaf.px == same.px);
    CHECK(inkBox(leaf).pixels > 3000);
}

TEST(shapes_curves_agree_with_the_outline_point_by_point) {
    // Curves with loops, cusps and turns, at three sizes and by both
    // rules: every pixel's share against what the path winds around, tried
    // at 12 x 12 points.
    const char* const paths[] = {
        "10 10 m 90 90 10 90 90 10 c ",                          // crosses itself
        "10 50 m 30 100 70 0 90 50 c 70 100 30 0 10 50 c ",      // two S curves: a figure of eight
        "20 20 m 20 80 80 80 80 20 c 60 35 40 35 20 20 c ",      // an arch
        "10 10 m 50 95 50 95 90 10 c 70 20 50 30 v 20 20 10 10 y ",  // a cusp, v and y
        "50 5 m 95 5 95 95 50 95 c 5 95 5 5 50 5 c 50 30 m 30 30 30 70 50 70 c 70 70 70 30 50 30 c ",  // an oval with a hole
        // Two ovals the same way round: across each other, and one inside the other.
        "30 10 m 70 10 70 70 30 70 c -10 70 -10 10 30 10 c 70 30 m 110 30 110 90 70 90 c 30 90 30 30 70 30 c ",
        "50 10 m 110 10 110 90 50 90 c -10 90 -10 10 50 10 c 50 30 m 80 30 80 70 50 70 c 20 70 20 30 50 30 c ",
    };
    for (int at = 0; at < 14; ++at) {
        const bool evenOdd = at % 2 == 1;
        const std::string content = std::string(paths[at / 2]) + (evenOdd ? "f*" : "f");
        auto doc = Document::fromBytes(onePagePdf(content, "[0 0 100 100]"));
        const PageContent c = interpretPage(*doc, 0);
        CHECK_EQ(c.list.shapes.size(), size_t(1));
        CHECK_EQ(c.list.shapes[0].evenOdd, evenOdd);
        for (double scale : {0.37, 1.0, 2.6}) {
            int w, h;
            const Matrix m = pageToDevice(doc->page(0), scale, &w, &h);
            Pixmap p(w, h, 0xFFFFFFFF);
            GlyphCache cache;
            drawDisplayList(c.list, m, p, cache);
            const std::vector<double> truth = covered(c.list.shapes[0].path, m, w, h, 12, evenOdd);
            double worst = 0, sum = 0, total = 0;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const double share = truth[static_cast<size_t>(y) * w + x];
                    worst = std::max(worst, std::fabs(black(p, x, y) / 255.0 - share));
                    sum += black(p, x, y) / 255.0;
                    total += share;
                }
            }
            // The 144 points of a pixel place an edge to a twelfth of it.
            CHECK(worst < 0.1);
            CHECK(total > 80 * scale * scale);
            CHECK_NEAR(sum, total, 0.006 * total);
        }
    }
}

TEST(shapes_on_a_turned_and_cropped_page) {
    // A bar along the bottom of the page, from its left edge.
    const std::string bar = "0 0 60 10 re f";
    const InkBox upright = inkBox(draw(bar, 100));
    CHECK_EQ(upright.x0, 0);
    CHECK_EQ(upright.x1, 60);
    CHECK_EQ(upright.y0, 90);
    CHECK_EQ(upright.y1, 100);
    // Turned a quarter clockwise, the bottom of the page is at the left.
    const InkBox turned = inkBox(draw(bar, 100, 1, "/Rotate 90"));
    CHECK_EQ(turned.x0, 0);
    CHECK_EQ(turned.x1, 10);
    CHECK_EQ(turned.y0, 0);
    CHECK_EQ(turned.y1, 60);
    // A crop box cuts the bar and moves the origin.
    const InkBox cropped = inkBox(draw(bar, 100, 1, "/CropBox [20 5 80 45]"));
    CHECK_EQ(cropped.x0, 0);
    CHECK_EQ(cropped.x1, 40);
    CHECK_EQ(cropped.y0, 35);
    CHECK_EQ(cropped.y1, 40);
}

TEST(shapes_and_text_cover_each_other_in_order) {
    // Text over a shape shows; a shape over text hides it.
    const std::string text = "BT /F1 40 Tf 10 30 Td (H) Tj ET ";
    const std::string shape = "1 1 0 rg 0 0 100 100 re f ";
    const Pixmap over = draw(shape + "0 g " + text, 100);
    const Pixmap under = draw(text + shape, 100);
    long dark = 0;
    for (uint32_t v : over.px) dark += v == 0xFF000000u;
    CHECK(dark > 80);
    for (uint32_t v : under.px) CHECK_EQ(v, 0xFFFFFF00u);
}

TEST(shapes_are_clipped_by_text) {
    // Text in render mode 7 is the clip of the shape after it, until Q.
    const std::string word = "BT /F1 60 Tf 10 30 Td 7 Tr (HI) Tj ET ";
    const Pixmap letters = draw("BT /F1 60 Tf 10 30 Td (HI) Tj ET", 100);
    PageContent c = contentOf("q " + word + "0 0 100 100 re f Q 0 0 5 5 re f");
    CHECK_EQ(c.list.shapes.size(), size_t(2));
    CHECK_EQ(c.list.shapes[0].clip, 0);
    CHECK_EQ(c.list.shapes[1].clip, -1);
    // The page filled through the letters is the letters themselves.
    const Pixmap clipped = draw("q " + word + "0 0 100 100 re f Q", 100);
    CHECK(inkBox(letters).pixels > 400);
    CHECK(clipped.px == letters.px);
    // A shape that misses the letters shows nothing; after Q it shows whole.
    CHECK_EQ(inkBox(draw("q " + word + "0 0 100 20 re f Q", 100)).pixels, 0L);
    CHECK_EQ(inkBox(draw("q " + word + "Q 0 0 100 20 re f", 100)).pixels, 2000L);
}

TEST(shapes_of_one_colour_that_meet_leave_no_seam) {
    // Two bars side by side that meet at x = 9.25, inside a pixel: one
    // covers a quarter of that column and the other three quarters. Painted
    // one after the other, a pale line would stand between them.
    const std::string blue = "0 0 1 rg ";
    const Pixmap bars = draw(blue + "3 4 6.25 12 re f 9.25 4 7 12 re f");
    for (int x = 3; x < 16; ++x) CHECK_EQ(bars.at(x, 10), 0xFF0000FFu);
    // They are what one path of both pieces is, pixel for pixel.
    CHECK(bars.px == draw(blue + "3 4 6.25 12 re 9.25 4 7 12 re f").px);
    // One above the other, meeting at y = 9.6; and in the other order.
    const Pixmap stacked = draw(blue + "3 4 12 5.6 re f 3 9.6 12 6.4 re f");
    for (int y = 4; y < 16; ++y) CHECK_EQ(stacked.at(8, y), 0xFF0000FFu);
    CHECK(stacked.px == draw(blue + "3 4 12 5.6 re 3 9.6 12 6.4 re f").px);
    CHECK(stacked.px == draw(blue + "3 9.6 12 6.4 re f 3 4 12 5.6 re f").px);
    // At any zoom, and with a third shape far away drawn between the two.
    const Pixmap zoomed = draw(blue + "3 4 6.25 12 re f 18 0 1 1 re f 9.25 4 7 12 re f", 20, 1.37);
    for (int x = 5; x < 22; ++x) CHECK_EQ(zoomed.at(x, 14), 0xFF0000FFu);
    // Two triangles that make a square, and a line along the edge of a fill
    // in its colour: the line is 4 wide about x = 11.25 and starts at 9.25.
    const Pixmap halves = draw(blue + "3.3 3.3 m 16.7 3.3 l 16.7 16.7 l f 16.7 16.7 m 3.3 16.7 l 3.3 3.3 l f");
    for (int i = 4; i < 16; ++i) CHECK_EQ(halves.at(i, 19 - i), 0xFF0000FFu);
    const Pixmap lined = draw(blue + "0 0 1 RG 4 w 3 4 6.25 12 re f 11.25 4 m 11.25 16 l S");
    for (int x = 3; x < 13; ++x) CHECK_EQ(lined.at(x, 10), 0xFF0000FFu);

    // The same shape painted twice, or three thousand times, is the shape
    // painted once: its edges get no darker.
    const std::string square = "2.5 3 4.25 5.5 re f ";
    const Pixmap once = draw(square);
    CHECK(draw(square + square).px == once.px);
    std::string often;
    for (int i = 0; i < 3000; ++i) often += square;
    CHECK(draw(often).px == once.px);

    // Shapes of one colour that share no pixel are painted as they were.
    const std::string apart = "2.5 3 4.25 5.5 re f 8.5 3 4.25 5.5 re f 2.5 10.5 4.25 5.5 re f ";
    const Pixmap three = draw(apart);
    CHECK_EQ(black(three, 2, 14), 128);
    CHECK_EQ(black(three, 6, 14), 191);
    CHECK_EQ(black(three, 8, 14), 128);
    CHECK_EQ(black(three, 12, 14), 191);
    CHECK_NEAR(ink(three), 3 * 4.25 * 5.5, 0.1);

    // Only what follows in the paint order in one colour is painted as one.
    // A red bar between two blue ones is over the first and under the second,
    const Pixmap between = draw(blue + "2 4 8 12 re f 1 0 0 rg 6 4 8 12 re f " + blue + "10 4 8 12 re f");
    CHECK_EQ(between.at(4, 10), 0xFF0000FFu);
    CHECK_EQ(between.at(8, 10), 0xFFFF0000u);
    CHECK_EQ(between.at(12, 10), 0xFF0000FFu);
    // text between two shapes of its colour is under the second,
    const Pixmap covered = draw("0 0 100 100 re f 1 g BT /F1 40 Tf 10 30 Td (H) Tj ET 0 g 0 0 100 100 re f", 100);
    for (uint32_t v : covered.px) CHECK_EQ(v, 0xFF000000u);
    // and shapes under different clips keep their clips: one filled through
    // letters and a strip that is not are the letters and the strip.
    const std::string word = "BT /F1 60 Tf 10 30 Td 7 Tr (HI) Tj ET ";
    const Pixmap letters = draw("q " + word + "0 0 100 100 re f Q", 100), strip = draw("0 0 100 20.5 re f", 100);
    const Pixmap both = draw("q " + word + "0 0 100 100 re f Q 0 0 100 20.5 re f", 100);
    CHECK(inkBox(letters).pixels > 400);
    for (size_t i = 0; i < both.px.size(); ++i) {
        if (strip.px[i] == 0xFFFFFFFFu) CHECK_EQ(both.px[i], letters.px[i]);
        else if (letters.px[i] == 0xFFFFFFFFu) CHECK_EQ(both.px[i], strip.px[i]);
    }
}

TEST(shapes_that_meet_are_the_same_in_every_part_of_the_page) {
    // Squares that meet, with lines across them in their colour, drawn
    // whole and in parts as the viewer draws its tiles: the same shapes are
    // painted together in every part, so the parts are the whole.
    std::string content = "0.1 0.2 0.6 rg 0.1 0.2 0.6 RG 0.7 w ";
    for (int i = 0; i < 12; ++i) {
        for (int j = 0; j < 12; ++j) {
            if ((i * 7 + j * 3) % 11 == 0) continue;   // a few are left out
            content += pdfwriter::num(5 + i * 4.3) + " " + pdfwriter::num(6 + j * 4.3) + " 4.3 4.3 re f ";
        }
    }
    for (int i = 0; i < 6; ++i) content += pdfwriter::num(2 + i * 9.1) + " 2 m " + pdfwriter::num(58 - i * 3.7) + " 58 l S ";
    auto doc = Document::fromBytes(onePagePdf(content, "[0 0 60 60]"));
    const PageContent c = interpretPage(*doc, 0);
    CHECK(c.error.empty());
    int w, h;
    const Matrix m = pageToDevice(doc->page(0), 1.7, &w, &h);
    GlyphCache cache;
    Pixmap whole(w, h, 0xFFFFFFFF);
    drawDisplayList(c.list, m, whole, cache);
    CHECK(inkBox(whole).pixels > 4000);
    long compared = 0;
    for (int top = 0; top < h; top += 37) {
        for (int left = 0; left < w; left += 41) {
            Matrix moved = m;
            moved.e -= left;
            moved.f -= top;
            Pixmap part(std::min(41, w - left), std::min(37, h - top), 0xFFFFFFFF);
            drawDisplayList(c.list, moved, part, cache);
            for (int y = 0; y < part.h; ++y) {
                for (int x = 0; x < part.w; ++x) {
                    if (part.at(x, y) != whole.at(left + x, top + y)) CHECK_EQ(part.at(x, y), whole.at(left + x, top + y));
                    ++compared;
                }
            }
        }
    }
    CHECK_EQ(compared, static_cast<long>(w) * h);
}

TEST(shapes_far_beyond_the_page) {
    // A rectangle a hundred million points each way covers the page, at any zoom.
    for (double scale : {1.0, 50.0}) {
        const Pixmap all = draw("-100000000 -100000000 200000000 200000000 re f", 20, scale);
        for (uint32_t v : all.px) CHECK_EQ(v, 0xFF000000u);
    }
    // One that lies off to the side leaves it alone.
    CHECK_EQ(inkBox(draw("100000000 -100000000 200000000 200000000 re f")).pixels, 0L);
    // A triangle with a corner on the page and two far off covers what lies
    // between its sides: here, the half of the page under the line from
    // the bottom-left corner up at 45 degrees.
    const Pixmap half = draw("0 0 m 100000000 0 l 100000000 100000000 l f");
    CHECK_EQ(black(half, 15, 15), 255);
    CHECK_EQ(black(half, 5, 5), 0);
    CHECK_EQ(black(half, 10, 9), 128);   // the line goes through the corners of this pixel
    CHECK_NEAR(ink(half), 200, 0.5);
    // A hole stays a hole when its outside is far away.
    const Pixmap hole = draw("-100000000 -100000000 200000000 200000000 re 5 5 m 5 15 l 15 15 l 15 5 l h f");
    CHECK_EQ(black(hole, 10, 10), 0);
    CHECK_EQ(black(hole, 2, 10), 255);
    CHECK_NEAR(ink(hole), 300, 1e-6);
}
