#include <cmath>
#include <string>
#include <vector>

#include "check.h"
#include "helpers.h"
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

// The black of the whole picture, or of one row of it, in whole pixels.
double ink(const Pixmap& p) {
    double sum = 0;
    for (uint32_t v : p.px) sum += 255 - (v & 0xFF);
    return sum / 255;
}

double inkOfRow(const Pixmap& p, int y) {
    double sum = 0;
    for (int x = 0; x < p.w; ++x) sum += black(p, x, y);
    return sum / 255;
}

// A circle of four curves around the origin.
std::string circle(double r) {
    using pdfwriter::num;
    const double k = 0.5522847498 * r;
    auto curve = [&](double x1, double y1, double x2, double y2, double x3, double y3) {
        return num(x1) + " " + num(y1) + " " + num(x2) + " " + num(y2) + " " + num(x3) + " " + num(y3) + " c ";
    };
    return num(r) + " 0 m " + curve(r, k, k, r, 0, r) + curve(-k, r, -r, k, -r, 0) + curve(-r, -k, -k, -r, 0, -r) +
           curve(k, -r, r, -k, r, 0) + "h ";
}

// The share of each pixel that the line of a shape covers, the slow way,
// for a closed path without corners: n by n points in every pixel, each
// taken back to the units the content had when the line was drawn and
// inside when it is no further than half the line width from the path
// there. Every curve is cut into 100 pieces.
std::vector<double> coveredByLine(const Shape& shape, const Matrix& toDevice, int width, int height, int n) {
    // From pixels to the content's units: back through the page, then
    // through the matrix of the line. Offsets do not matter to distances,
    // so the path is taken through the same matrix without any.
    const double pageDet = toDevice.a * toDevice.d - toDevice.b * toDevice.c;
    const Matrix toPage{toDevice.d / pageDet, -toDevice.b / pageDet, -toDevice.c / pageDet, toDevice.a / pageDet,
                        (toDevice.c * toDevice.f - toDevice.d * toDevice.e) / pageDet,
                        (toDevice.b * toDevice.e - toDevice.a * toDevice.f) / pageDet};
    const double det = shape.a * shape.d - shape.b * shape.c;
    const Matrix toContent{shape.d / det, -shape.b / det, -shape.c / det, shape.a / det, 0, 0};
    struct Piece {
        Point a, b;
    };
    std::vector<Piece> pieces;
    size_t next = 0;
    Point start, at;
    auto take = [&] { return toContent.apply(shape.path.points[next++]); };
    for (Op op : shape.path.ops) {
        if (op == Op::Move) {
            start = at = take();
        } else if (op == Op::Line) {
            const Point to = take();
            pieces.push_back({at, to});
            at = to;
        } else if (op == Op::Cubic) {
            const Point c1 = take(), c2 = take(), to = take();
            Point from = at;
            for (int i = 1; i <= 100; ++i) {
                const double t = i / 100.0, u = 1 - t;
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
    const double reach = shape.lineWidth / 2;
    // How far the point at a place in the picture is from the path, in the content's units.
    auto distance = [&](double x, double y) {
        const Point p = toContent.apply(toPage.apply({x, y}));
        double nearest = 1e300;
        for (const Piece& piece : pieces) {
            const Point a = piece.a, b = piece.b;
            const double dx = b.x - a.x, dy = b.y - a.y, length2 = dx * dx + dy * dy;
            double t = length2 > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / length2 : 0;
            t = std::min(1.0, std::max(0.0, t));
            nearest = std::min(nearest, std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy));
        }
        return nearest;
    };
    // No point of a pixel is further from its middle than this, in the
    // content's units: pixels wholly inside or outside the line need no
    // more than their middle looked at.
    const Matrix both = toPage.then(toContent);
    const double spread = 0.71 * std::sqrt(both.a * both.a + both.b * both.b + both.c * both.c + both.d * both.d);
    std::vector<double> share(static_cast<size_t>(width) * height, 0);
    for (int py = 0; py < height; ++py) {
        for (int px = 0; px < width; ++px) {
            const double middle = distance(px + 0.5, py + 0.5);
            int inside = middle <= reach - spread ? n * n : 0;
            if (std::fabs(middle - reach) < spread) {
                for (int sy = 0; sy < n; ++sy) {
                    for (int sx = 0; sx < n; ++sx) inside += distance(px + (sx + 0.5) / n, py + (sy + 0.5) / n) <= reach;
                }
            }
            share[static_cast<size_t>(py) * width + px] = static_cast<double>(inside) / (n * n);
        }
    }
    return share;
}

// The share of each pixel for which `inside` holds, tried at n by n points
// in the pixel, each taken back through `toDevice` and `matrix` to the
// units the content had.
template <typename Inside>
std::vector<double> coveredWhere(const Inside& inside, const Matrix& matrix, const Matrix& toDevice, int width, int height, int n) {
    auto inverse = [](const Matrix& m) {
        const double det = m.a * m.d - m.b * m.c;
        return Matrix{m.d / det, -m.b / det, -m.c / det, m.a / det, (m.c * m.f - m.d * m.e) / det, (m.b * m.e - m.a * m.f) / det};
    };
    const Matrix back = inverse(toDevice).then(inverse(matrix));
    std::vector<double> share(static_cast<size_t>(width) * height, 0);
    for (int py = 0; py < height; ++py) {
        for (int px = 0; px < width; ++px) {
            int count = 0;
            for (int sy = 0; sy < n; ++sy) {
                for (int sx = 0; sx < n; ++sx) count += inside(back.apply({px + (sx + 0.5) / n, py + (sy + 0.5) / n}));
            }
            share[static_cast<size_t>(py) * width + px] = static_cast<double>(count) / (n * n);
        }
    }
    return share;
}

// What a line `2 * reach` wide around a convex polygon covers, by the kind
// of its corners (0, 1 and 2 as `j` has them), worked out from the sides
// of the polygon and not from pieces of line. With pointed corners it is
// the polygon grown by `reach` with its sides kept straight; with round
// ones, everything no further than `reach` from the polygon; with corners
// cut off, the first with a slice taken off each corner, square to the
// line that halves it, where the grown sides leave the round one. In all
// three the polygon shrunk by `reach` is the hole in the middle.
class LineAround {
public:
    LineAround(const std::vector<Point>& polygon, double reach, int join) : reach_(reach), join_(join) {
        const size_t n = polygon.size();
        double area = 0;
        for (size_t i = 0; i < n; ++i) {
            const Point a = polygon[i], b = polygon[(i + 1) % n];
            area += a.x * b.y - b.x * a.y;
        }
        const double way = area > 0 ? 1 : -1;   // which side of a side is outside
        for (size_t i = 0; i < n; ++i) {
            const Point before = polygon[(i + n - 1) % n], at = polygon[i], after = polygon[(i + 1) % n];
            const double l1 = std::hypot(at.x - before.x, at.y - before.y), l2 = std::hypot(after.x - at.x, after.y - at.y);
            Side side;
            side.from = at;
            side.along = {(after.x - at.x) / l2, (after.y - at.y) / l2};
            side.length = l2;
            side.outward = {way * side.along.y, -way * side.along.x};
            // Out of the corner, along the line that halves it. `length`
            // is twice the cosine of half the corner's angle, and the cut
            // is the sine of that half angle, in reaches, from the corner.
            const Point out{(at.x - before.x) / l1 - side.along.x, (at.y - before.y) / l1 - side.along.y};
            const double length = std::hypot(out.x, out.y);
            side.halving = {out.x / length, out.y / length};
            side.cut = reach * std::sqrt(std::max(0.0, 1 - length * length / 4));
            sides_.push_back(side);
        }
    }

    bool operator()(Point p) const {
        double furthestOut = -1e300;
        for (const Side& s : sides_) {
            furthestOut = std::max(furthestOut, (p.x - s.from.x) * s.outward.x + (p.y - s.from.y) * s.outward.y);
        }
        if (furthestOut < -reach_) return false;   // in the hole
        if (furthestOut <= 0) return true;         // inside the polygon, near a side
        if (furthestOut > reach_) return false;
        if (join_ == 0) return true;
        for (const Side& s : sides_) {
            const double x = p.x - s.from.x, y = p.y - s.from.y;
            if (join_ == 1) {
                const double t = std::min(s.length, std::max(0.0, x * s.along.x + y * s.along.y));
                const double dx = x - t * s.along.x, dy = y - t * s.along.y;
                if (dx * dx + dy * dy <= reach_ * reach_) return true;
            } else if (x * s.halving.x + y * s.halving.y > s.cut) {
                return false;
            }
        }
        return join_ == 2;
    }

private:
    struct Side {
        Point from, along, outward, halving;
        double length = 0, cut = 0;
    };
    std::vector<Side> sides_;
    double reach_;
    int join_;
};

}  // namespace

TEST(lines_S_draws_the_path_and_s_closes_it_first) {
    PageContent c = contentOf("0.2 0.4 0.6 RG 1 0 0 rg 2.5 w 10 20 m 30 20 l 30 40 l S 10 20 m 30 20 l 30 40 l s 0 0 m 5 5 l h S");
    CHECK(c.warnings.empty());
    CHECK(c.notDrawn.empty());
    CHECK_EQ(c.list.shapes.size(), size_t(3));
    CHECK_EQ(c.list.order.size(), size_t(3));
    for (const Shape& shape : c.list.shapes) {
        CHECK(shape.stroked);
        CHECK(!shape.evenOdd);
        CHECK_NEAR(shape.lineWidth, 2.5, 0);
        CHECK_EQ(shape.color.rgb(), 0x336699u);   // the stroke colour, not the fill's
        CHECK_EQ(shape.clip, -1);
        CHECK(shape.a == 1 && shape.b == 0 && shape.c == 0 && shape.d == 1);
    }
    CHECK_EQ(pathText(c.list.shapes[0].path), std::string("M 10 20 L 30 20 L 30 40"));
    CHECK_EQ(pathText(c.list.shapes[1].path), std::string("M 10 20 L 30 20 L 30 40 Z"));
    CHECK_EQ(pathText(c.list.shapes[2].path), std::string("M 0 0 L 5 5 Z"));

    // Without w a line is 1 wide, and black.
    c = contentOf("0 0 m 5 5 l S 0 w 0 0 m 5 5 l S -3 w 0 0 m 5 5 l S");
    CHECK_NEAR(c.list.shapes[0].lineWidth, 1, 0);
    CHECK_EQ(c.list.shapes[0].color.rgb(), 0x000000u);
    CHECK_NEAR(c.list.shapes[1].lineWidth, 0, 0);
    CHECK_NEAR(c.list.shapes[2].lineWidth, 0, 0);   // a width below 0 is not taken

    // A path of points alone draws nothing, and every operator ends the path.
    c = contentOf("5 5 m S 5 5 m h s S s 0 0 m 5 5 l S S");
    CHECK_EQ(c.list.shapes.size(), size_t(1));
    CHECK(c.warnings.empty());
}

TEST(lines_keep_the_matrix_they_are_drawn_under) {
    // The points go through the matrix as they are given; the width is in
    // the units the matrix makes at the time of S.
    PageContent c = contentOf("4 w q 2 0 0 3 5 7 cm 0 0 m 10 0 l S Q 0 0 m 10 0 l S "
                              "q 0 2 -2 0 0 0 cm 1 1 m 2 1 l 0.5 w S Q");
    CHECK_EQ(c.list.shapes.size(), size_t(3));
    CHECK_EQ(pathText(c.list.shapes[0].path), std::string("M 5 7 L 25 7"));
    CHECK_NEAR(c.list.shapes[0].lineWidth, 4, 0);
    CHECK(c.list.shapes[0].a == 2 && c.list.shapes[0].b == 0 && c.list.shapes[0].c == 0 && c.list.shapes[0].d == 3);
    CHECK(c.list.shapes[1].a == 1 && c.list.shapes[1].d == 1);
    CHECK_NEAR(c.list.shapes[1].lineWidth, 4, 0);
    CHECK_EQ(pathText(c.list.shapes[2].path), std::string("M -2 2 L -2 4"));
    CHECK(c.list.shapes[2].a == 0 && c.list.shapes[2].b == 2 && c.list.shapes[2].c == -2 && c.list.shapes[2].d == 0);
    CHECK_NEAR(c.list.shapes[2].lineWidth, 0.5, 0);
}

TEST(lines_after_fills_for_B_and_b) {
    // The fill first, by its rule, and the line over it; b and b* close the path for both.
    PageContent c = contentOf("1 0 0 rg 0 0 1 RG 0 0 5 5 re B 0 0 m 5 0 l 5 5 l b 0 0 5 5 re B* 0 0 m 5 0 l 5 5 l b* 0 0 5 5 re f");
    CHECK(c.warnings.empty());
    CHECK(c.notDrawn.empty());
    CHECK_EQ(c.list.shapes.size(), size_t(9));
    const bool stroked[] = {false, true, false, true, false, true, false, true, false};
    const bool evenOdd[] = {false, false, false, false, true, false, true, false, false};
    for (size_t i = 0; i < 9; ++i) {
        CHECK_EQ(c.list.shapes[i].stroked, stroked[i]);
        CHECK_EQ(c.list.shapes[i].evenOdd, evenOdd[i]);
        CHECK_EQ(c.list.shapes[i].color.rgb(), stroked[i] ? 0x0000FFu : 0xFF0000u);
        CHECK_EQ(c.list.order[i].index, static_cast<uint32_t>(i));
    }
    for (size_t i : {2, 3, 6, 7}) CHECK_EQ(pathText(c.list.shapes[i].path), std::string("M 0 0 L 5 0 L 5 5 Z"));
}

TEST(lines_say_what_is_asked_for_and_not_done) {
    // Dashes, ends other than the default ones and another limit for
    // pointed corners are read and not followed yet: the line is drawn
    // plain and counted. The limit only counts where corners are pointed.
    const std::string line = " 0 0 m 5 5 l S ";
    PageContent c = contentOf("[3 2] 1 d" + line + "[] 0 d" + line + "1 J" + line + "0 J 2 j" + line + "0 j 4 M" + line + "1 j" + line +
                              "0 j 10 M" + line + "q 2 J [1] 0 d Q" + line + "[0 0] 0 d" + line + "[4] 0 d 1 j 0 0 5 5 re b");
    CHECK(c.warnings.empty());
    CHECK_EQ(c.list.shapes.size(), size_t(11));
    CHECK_EQ(c.notDrawn.at("dashes of lines (the lines are drawn solid)"), 2);
    CHECK_EQ(c.notDrawn.at("round or square ends of lines (the ends are cut off where the path ends)"), 1);
    CHECK_EQ(c.notDrawn.at("limits for pointed corners other than ten line widths (ten is kept)"), 1);
    CHECK_EQ(c.notDrawn.size(), size_t(3));
    // They do not count where no line is drawn.
    c = contentOf("[3 2] 0 d 1 J 1 j 0 0 5 5 re f 0 0 5 5 re n");
    CHECK(c.notDrawn.empty());

    // A line in a pattern is left out, not drawn in the colour before it;
    // the fill colour has no say in that, nor the stroke colour in a fill.
    c = contentOf("1 0 0 RG /Pattern CS /P1 SCN" + line + "0 0 5 5 re B /DeviceRGB CS 0 1 0 SC" + line + "/Pattern cs /P2 scn 0 0 5 5 re B");
    CHECK_EQ(c.notDrawn.at("lines drawn with a pattern"), 2);
    CHECK_EQ(c.notDrawn.at("shapes filled with a pattern"), 1);
    CHECK_EQ(c.list.shapes.size(), size_t(3));
    CHECK(!c.list.shapes[0].stroked);
    CHECK(c.list.shapes[1].stroked && c.list.shapes[2].stroked);
    CHECK_EQ(c.list.shapes[1].color.rgb(), 0x00FF00u);
}

TEST(lines_have_exactly_their_width) {
    // A level line 4 wide: 2 to each side of the path, cut off where it ends.
    const Pixmap wide = draw("4 w 2 10 m 18 10 l S");
    CHECK_NEAR(ink(wide), 64, 1e-6);
    for (int y : {8, 9, 10, 11}) CHECK_EQ(black(wide, 2, y), 255);
    CHECK_EQ(black(wide, 10, 7), 0);
    CHECK_EQ(black(wide, 10, 12), 0);
    CHECK_EQ(black(wide, 1, 10), 0);
    CHECK_EQ(black(wide, 17, 10), 255);
    CHECK_EQ(black(wide, 18, 10), 0);

    // Half a point wide between two rows of pixels, and upright between two columns.
    const Pixmap thin = draw("0.5 w 2 10.25 m 18 10.25 l S");
    CHECK_NEAR(ink(thin), 8, 0.05);
    CHECK_EQ(black(thin, 9, 9), 128);
    CHECK_EQ(black(thin, 9, 10), 0);
    const Pixmap upright = draw("0.3 w 7.35 3 m 7.35 15 l S");
    CHECK_NEAR(ink(upright), 3.6, 0.05);
    CHECK_NEAR(black(upright, 7, 10), 0.3 * 255, 1);
    CHECK_EQ(black(upright, 6, 10), 0);

    // At a slant the ink is the length times the width, wherever it falls.
    for (double offset : {0.0, 0.3, 0.71}) {
        for (double width : {0.2, 1.0, 2.5}) {
            const Pixmap slanted = draw(pdfwriter::num(width) + " w " + pdfwriter::num(3 + offset) + " 4 m " +
                                        pdfwriter::num(15 + offset) + " 16.6 l S");
            const double area = std::hypot(12, 12.6) * width;
            CHECK_NEAR(ink(slanted), area, 0.01 * area + 0.02);
        }
    }
    // And at any zoom from the same list.
    for (double scale : {0.5, 3.0, 7.3}) {
        CHECK_NEAR(ink(draw("1.5 w 3 4 m 15 16.6 l S", 20, scale)), std::hypot(12, 12.6) * 1.5 * scale * scale,
                   0.01 * 26 * scale * scale);
    }
}

TEST(lines_take_their_width_from_the_matrix) {
    // Twice the size: twice the width.
    const Pixmap doubled = draw("q 2 0 0 2 0 0 cm 1 w 1 5 m 9 5 l S Q");
    CHECK_NEAR(ink(doubled), 32, 1e-6);
    CHECK_EQ(black(doubled, 10, 9), 255);
    CHECK_EQ(black(doubled, 10, 8), 0);

    // Stretched four times upwards: a level line is 4 high, an upright one 1 across,
    // and both end where their paths end.
    const Pixmap level = draw("q 1 0 0 4 0 0 cm 1 w 2 2.5 m 18 2.5 l S Q");
    CHECK_NEAR(ink(level), 64, 1e-6);
    for (int y : {8, 9, 10, 11}) CHECK_EQ(black(level, 2, y), 255);
    CHECK_EQ(black(level, 10, 7), 0);
    CHECK_EQ(black(level, 1, 10), 0);
    const Pixmap across = draw("q 1 0 0 4 0 0 cm 1 w 10 0.5 m 10 4.5 l S Q");
    CHECK_NEAR(ink(across), 16, 0.07);   // half a pixel is 128 of 255
    CHECK_EQ(black(across, 9, 10), 128);
    CHECK_EQ(black(across, 10, 10), 128);
    CHECK_EQ(black(across, 10, 1), 0);
    CHECK_EQ(black(across, 10, 2), 128);

    // The matrix at the time of S counts, also when it turns the page over.
    const Pixmap mirrored = draw("q -1 0 0 1 20 0 cm 3 w 2 10 m 18 10 l S Q");
    CHECK_NEAR(ink(mirrored), 48, 0.07);
    // A matrix that squeezes everything onto a line leaves a pen that covers nothing.
    CHECK_NEAR(ink(draw("q 1 0 0 0 0 10 cm 3 w 2 1 m 18 5 l S Q")), 0, 0);
}

TEST(lines_open_and_closed) {
    // Three sides of a square, 2 wide: two pointed corners and two ends cut
    // off; closed, four corners.
    const std::string sides = "2 w 5 5 m 15 5 l 15 15 l 5 15 l ";
    const Pixmap open = draw(sides + "S");
    CHECK_NEAR(ink(open), 22 + 22 + 16, 1e-6);
    CHECK_EQ(black(open, 15, 15), 255);   // the corner at the bottom right, drawn out to its point
    CHECK_EQ(black(open, 15, 4), 255);
    CHECK_EQ(black(open, 4, 15), 0);      // the end at the bottom left, cut off at the path's end
    CHECK_EQ(black(open, 4, 10), 0);      // no fourth side
    CHECK_EQ(black(open, 10, 10), 0);     // and nothing inside
    const Pixmap closed = draw(sides + "s");
    CHECK_NEAR(ink(closed), 144 - 64, 1e-6);
    CHECK_EQ(black(closed, 4, 15), 255);
    CHECK_EQ(black(closed, 4, 4), 255);
    CHECK_EQ(black(closed, 4, 10), 255);
    CHECK_EQ(black(closed, 10, 10), 0);
    // h and re close a path as s does, and a path that only comes back to
    // its start has two ends there, not a corner.
    CHECK(draw(sides + "h S").px == closed.px);
    CHECK(draw("2 w 5 5 10 10 re S").px == closed.px);
    const Pixmap back = draw(sides + "5 5 l S");
    CHECK_NEAR(ink(back), 80 - 1, 1e-6);
    CHECK_EQ(black(back, 4, 15), 0);
}

TEST(lines_corners_are_pointed_up_to_ten_line_widths) {
    // A V whose sides are 2 x 6 degrees apart has a point 1 / sin(6 degrees)
    // = 9.6 line widths long, which is drawn; at 2 x 5.5 degrees it would
    // be 10.4, and the corner is cut off instead.
    const double pointed = 12 * std::tan(6 * kPi / 180), blunt = 12 * std::tan(5.5 * kPi / 180);
    auto v = [](double half) {
        return "2 w " + pdfwriter::num(10 - half) + " 2 m 10 14 l " + pdfwriter::num(10 + half) + " 2 l S";
    };
    const Pixmap sharp = draw(v(pointed)), cut = draw(v(blunt));
    // The corner is 6 below the top of the page; the point would reach 9.6 above the corner.
    CHECK(inkOfRow(sharp, 0) > 0.5);
    CHECK(inkOfRow(sharp, 3) > 0.2);
    CHECK_NEAR(inkOfRow(cut, 0), 0, 0);
    CHECK_NEAR(inkOfRow(cut, 4), 0, 0);
    CHECK(inkOfRow(cut, 6) > 1);
    // A right angle has its corner square: the pixel beyond both sides.
    const Pixmap right = draw("2 w 4 4 m 10 4 l 10 10 l S");
    CHECK_EQ(black(right, 10, 16), 255);
    CHECK_NEAR(ink(right), 14 + 10, 1e-6);
}

TEST(lines_of_width_0_are_one_pixel_wide) {
    // At any zoom, whatever the matrix, and at any angle.
    for (double scale : {0.5, 1.0, 3.0}) {
        const Pixmap level = draw("0 w 2 10.5 m 18 10.5 l S", 20, scale);
        CHECK_NEAR(ink(level), 16 * scale, 0.02);
        const Pixmap scaled = draw("q 10 0 0 10 0 0 cm 0 w 0.2 1.05 m 1.8 1.05 l S Q", 20, scale);
        CHECK_NEAR(ink(scaled), 16 * scale, 0.02);
        const Pixmap slanted = draw("0 w 3 4 m 15 16.6 l S", 20, scale);
        CHECK_NEAR(ink(slanted), std::hypot(12, 12.6) * scale, 0.02 * 17.4 * scale + 0.02);
    }
    const Pixmap one = draw("0 w 2 10.5 m 18 10.5 l S");
    CHECK_EQ(black(one, 5, 9), 255);
    CHECK_EQ(black(one, 5, 8), 0);
    CHECK_EQ(black(one, 5, 10), 0);
}

TEST(lines_along_curves) {
    // The line along a circle is a ring: 2 pi r w.
    for (double scale : {1.0, 3.0}) {
        const Pixmap ring = draw("1 0 0 1 50 50 cm 4 w " + circle(30) + "S", 100, scale);
        const double area = 2 * kPi * 30 * 4 * scale * scale;
        CHECK_NEAR(ink(ring), area, 0.004 * area);
        CHECK_EQ(black(ring, static_cast<int>(50 * scale), static_cast<int>(50 * scale)), 0);
        CHECK_EQ(black(ring, static_cast<int>(80 * scale), static_cast<int>(50 * scale)), 255);
        CHECK_EQ(black(ring, static_cast<int>(83 * scale), static_cast<int>(50 * scale)), 0);
        CHECK_EQ(black(ring, static_cast<int>(76.5 * scale), static_cast<int>(50 * scale)), 0);
    }
}

TEST(lines_agree_with_the_pen_point_by_point) {
    // Closed curves without corners, under matrices that turn, widen and
    // slant the pen: every pixel's share against the distance from the
    // path in the units the line was drawn in, tried at 8 x 8 points.
    const char* const matrices[] = {
        "1 0 0 1 30 30 cm",                 // as it is
        "1.8 0 0 0.6 30 30 cm",             // widened: the line is thick at the sides and thin above and below
        "1.2 0.9 -0.3 0.5 30 30 cm",        // turned and slanted
        "0.4 0 0 -2.2 30 30 cm",            // narrowed and turned over
    };
    for (const char* matrix : matrices) {
        for (double width : {0.7, 3.0, 6.0}) {
            const std::string content = std::string("q ") + matrix + " " + pdfwriter::num(width) + " w " + circle(12) + "S Q";
            auto doc = Document::fromBytes(onePagePdf(content, "[0 0 60 60]"));
            const PageContent c = interpretPage(*doc, 0);
            CHECK_EQ(c.list.shapes.size(), size_t(1));
            for (double scale : {1.0, 2.3}) {
                int w, h;
                const Matrix m = pageToDevice(doc->page(0), scale, &w, &h);
                Pixmap p(w, h, 0xFFFFFFFF);
                GlyphCache cache;
                drawDisplayList(c.list, m, p, cache);
                const std::vector<double> truth = coveredByLine(c.list.shapes[0], m, w, h, 8);
                double worst = 0, sum = 0, total = 0;
                for (int y = 0; y < h; ++y) {
                    for (int x = 0; x < w; ++x) {
                        const double share = truth[static_cast<size_t>(y) * w + x];
                        worst = std::max(worst, std::fabs(black(p, x, y) / 255.0 - share));
                        sum += black(p, x, y) / 255.0;
                        total += share;
                    }
                }
                // The 64 points of a pixel place an edge to an eighth of it. Where the
                // matrix leaves the thinnest line a third of a pixel wide, that is
                // a good part of the line, and the sum of the points is itself out.
                CHECK(worst < 0.15);
                CHECK(total > 20 * width * scale * scale);
                CHECK_NEAR(sum, total, (width < 1 ? 0.03 : 0.004) * total);
            }
        }
    }
}

TEST(lines_are_painted_once_and_in_order) {
    // Where a line crosses itself, or runs back over itself, it is as dark as anywhere.
    const Pixmap cross = draw("0.5 G 4 w 2 10 m 18 10 l 10 2 m 10 18 l S");
    CHECK_EQ(cross.at(10, 10), 0xFF808080u);
    CHECK_EQ(cross.at(5, 9), 0xFF808080u);
    CHECK_NEAR(ink(cross), (64 + 64 - 16) * 127 / 255.0, 1e-6);
    const Pixmap folded = draw("0.5 G 4 w 2 10 m 18 10 l 6 10 l 14 10 l S");
    CHECK_EQ(folded.at(10, 10), 0xFF808080u);
    CHECK_NEAR(ink(folded), 64 * 127 / 255.0, 1e-6);

    // B: the line lies over the fill, half of it inside the shape.
    const Pixmap both = draw("1 0 0 rg 0 0 1 RG 4 w 5 5 10 10 re B");
    CHECK_EQ(both.at(10, 10), 0xFFFF0000u);
    CHECK_EQ(both.at(7, 10), 0xFFFF0000u);
    CHECK_EQ(both.at(6, 10), 0xFF0000FFu);
    CHECK_EQ(both.at(3, 10), 0xFF0000FFu);
    CHECK_EQ(both.at(2, 10), 0xFFFFFFFFu);
    // What is painted later covers the line.
    const Pixmap covered = draw("0 0 1 RG 4 w 2 10 m 18 10 l S 1 0 0 rg 8 0 4 20 re f");
    CHECK_EQ(covered.at(9, 10), 0xFFFF0000u);
    CHECK_EQ(covered.at(5, 10), 0xFF0000FFu);
}

TEST(lines_are_clipped_by_text_and_turned_with_the_page) {
    // A line 40 wide is the rectangle it covers, also through a clip of text.
    const std::string word = "q BT /F1 60 Tf 10 30 Td 7 Tr (HI) Tj ET ";
    const Pixmap filled = draw(word + "0 30 100 40 re f Q", 100);
    const Pixmap drawn = draw(word + "40 w 0 50 m 100 50 l S Q", 100);
    CHECK(inkBox(drawn).pixels > 300);
    CHECK(drawn.px == filled.px);

    // On a page shown turned a quarter clockwise, the bottom of the page is at the left.
    const InkBox turned = inkBox(draw("4 w 0 2 m 60 2 l S", 100, 1, "/Rotate 90"));
    CHECK_EQ(turned.x0, 0);
    CHECK_EQ(turned.x1, 4);
    CHECK_EQ(turned.y0, 0);
    CHECK_EQ(turned.y1, 60);
}

TEST(lines_far_beyond_the_page_and_wider_than_it) {
    // A line from far left of the page to far right of it crosses the page.
    for (double scale : {1.0, 50.0}) {
        const Pixmap across = draw("2 w -100000000 10 m 100000000 10 l S", 20, scale);
        CHECK_NEAR(ink(across), 40 * scale * scale, 1e-6 * scale * scale);
    }
    const Pixmap slanted = draw("2 w -100000000 -100000000 m 100000000 100000000 l S");
    CHECK_NEAR(ink(slanted), std::sqrt(2.0) * 20 * 2 - 2, 0.05);
    CHECK_EQ(black(slanted, 10, 9), 255);
    CHECK_EQ(black(slanted, 2, 2), 0);
    // A line wider than the page covers it; one of no sensible width is not drawn.
    for (uint32_t v : draw("100000000 w 10 -5 m 10 30 l S").px) CHECK_EQ(v, 0xFF000000u);
    CHECK_NEAR(ink(draw(std::string(400, '9') + " w 2 2 m 18 18 l S")), 0, 0);
    // Paths that go nowhere draw nothing and do no harm.
    CHECK_NEAR(ink(draw("4 w 5 5 m 5 5 l S 5 5 m 5 5 l 5 5 l h S 5 5 m 5 5 5 5 5 5 c S")), 0, 0);
}

TEST(lines_j_sets_the_corners) {
    const std::string line = " 0 0 m 5 0 l 5 5 l S ";
    PageContent c = contentOf(line + "1 j" + line + "2 j" + line + "q 0 j" + line + "1 j Q" + line + "0 j" + line +
                              "1 j 0 0 5 5 re B 2 j 0 0 m 5 0 l 5 5 l b*");
    CHECK(c.warnings.empty());
    CHECK(c.notDrawn.empty());
    CHECK_EQ(c.list.shapes.size(), size_t(10));
    const LineJoin joins[] = {LineJoin::Miter, LineJoin::Round, LineJoin::Bevel, LineJoin::Miter, LineJoin::Bevel, LineJoin::Miter};
    for (size_t i = 0; i < 6; ++i) CHECK(c.list.shapes[i].join == joins[i]);
    // The outline of a filled shape has the corners of the moment too.
    CHECK(!c.list.shapes[6].stroked && c.list.shapes[7].stroked && c.list.shapes[7].join == LineJoin::Round);
    CHECK(!c.list.shapes[8].stroked && c.list.shapes[9].stroked && c.list.shapes[9].join == LineJoin::Bevel);

    // A number that names no kind of corner is not taken, and neither is
    // anything that is no number; the corners stay as they were.
    c = contentOf("2 j 3 j" + line + "-1 j" + line + "1.5 j" + line + "/Round j" + line + "j" + line + "1.0 j" + line);
    CHECK_EQ(c.list.shapes.size(), size_t(6));
    for (size_t i = 0; i < 5; ++i) CHECK(c.list.shapes[i].join == LineJoin::Bevel);
    CHECK(c.list.shapes[5].join == LineJoin::Round);
    CHECK_EQ(c.warnings.size(), size_t(5));
    for (size_t i = 0; i < 3; ++i) CHECK_EQ(c.warnings[i], std::string("operator j asks for a kind of corner other than 0, 1 or 2; skipped"));
}

TEST(lines_corners_are_pointed_round_or_cut_off) {
    // A right angle 2 wide, at 8 pixels to the point. Its two sides cover
    // 23 square points between them; the corner outside the bend is a
    // square of 1 when it is pointed, half of that when it is cut off, and
    // a quarter of a disc of radius 1 when it is round.
    const std::string angle = " j 2 w 4 4 m 10 4 l 10 10 l S";
    const Pixmap pointed = draw("0" + angle, 20, 8), round = draw("1" + angle, 20, 8), cut = draw("2" + angle, 20, 8);
    CHECK_NEAR(ink(pointed), 24 * 64, 1e-6);
    CHECK_NEAR(ink(cut), 23.5 * 64, 0.1);
    CHECK_NEAR(ink(round), (23 + kPi / 4) * 64, 0.4);   // an arc of straight pieces is a little inside the arc
    CHECK(ink(round) < (23 + kPi / 4) * 64);
    // The square outside the bend is pixels 80 to 87 across and 128 to 135
    // down, the corner of the path at its top left.
    CHECK_EQ(black(pointed, 87, 135), 255);
    CHECK_EQ(black(round, 87, 135), 0);
    CHECK_EQ(black(cut, 87, 135), 0);
    // Two thirds of the way out: inside the arc, on the far side of the cut.
    CHECK_EQ(black(round, 85, 132), 255);
    CHECK_EQ(black(cut, 85, 132), 0);
    CHECK_EQ(black(cut, 85, 133), 0);
    // The cut runs through the corners of the pixels on the diagonal.
    CHECK_NEAR(black(cut, 84, 131), 128, 1);
    CHECK_EQ(black(cut, 83, 131), 255);
    // Nothing differs away from the corner.
    for (int y = 0; y < 160; ++y) {
        for (int x = 0; x < 160; ++x) {
            if (x >= 80 && x < 88 && y >= 128 && y < 136) continue;
            CHECK_EQ(pointed.at(x, y), round.at(x, y));
            CHECK_EQ(pointed.at(x, y), cut.at(x, y));
        }
    }

    // The default is pointed, and so is 0 j.
    CHECK(draw("2 w 4 4 m 10 4 l 10 10 l S", 20, 8).px == pointed.px);
    // A closed path has its corner where it starts as well: a square of
    // side 8 with a line 4 wide is 12 across with pointed corners, and
    // loses 4 - pi of ink with round ones and 2 with them cut off.
    const std::string square = " j 4 w 6 6 m 14 6 l 14 14 l 6 14 l s";
    CHECK_NEAR(ink(draw("0" + square, 20, 8)), (144 - 16) * 64, 1e-6);
    CHECK_NEAR(ink(draw("1" + square, 20, 8)), (144 - 16 - (16 - 4 * kPi)) * 64, 4);
    CHECK_NEAR(ink(draw("2" + square, 20, 8)), (144 - 16 - 8) * 64, 0.2);
    // Left open, it is three sides of 8 by 4 that share a square of 2
    // at each of two corners, and a cut-off corner of 2 outside each.
    CHECK_NEAR(ink(draw("2 j 4 w 6 6 m 14 6 l 14 14 l 6 14 l S", 20, 8)), (3 * 32 - 2 * 4 + 2 * 2) * 64, 0.2);
}

TEST(lines_corners_too_sharp_for_a_point) {
    // Where a pointed corner would be longer than ten line widths it is
    // cut off, which is what 2 j draws; a round corner is round at any
    // angle.
    const double half = 12 * std::tan(5.5 * kPi / 180);
    const std::string v = " j 2 w " + pdfwriter::num(10 - half) + " 2 m 10 14 l " + pdfwriter::num(10 + half) + " 2 l S";
    const Pixmap pointed = draw("0" + v, 20, 4), round = draw("1" + v, 20, 4), cut = draw("2" + v, 20, 4);
    CHECK(pointed.px == cut.px);
    // The corner is 6 points below the top: the round one reaches 1 point above it.
    CHECK_NEAR(inkOfRow(cut, 19), 0, 0);
    CHECK(inkOfRow(round, 21) > 2);
    CHECK_NEAR(inkOfRow(round, 19), 0, 0);
    CHECK(ink(round) > ink(cut) + 0.4 * kPi * 16);

    // A path that turns straight back has half a disc around the turn
    // with round corners, and nothing beyond it with the others.
    const std::string back = " j 2 w 4 10 m 14 10 l 4 10 l S";
    CHECK_NEAR(ink(draw("0" + back, 20, 8)), 20 * 64, 1e-6);
    CHECK_NEAR(ink(draw("2" + back, 20, 8)), 20 * 64, 1e-6);
    const Pixmap turned = draw("1" + back, 20, 8);
    CHECK_NEAR(ink(turned), (20 + kPi / 2) * 64, 1);
    CHECK_EQ(black(turned, 14 * 8 + 6, 80), 255);
    CHECK_EQ(black(turned, 14 * 8 + 8, 80), 0);
    CHECK_EQ(black(turned, 4 * 8 - 1, 80), 0);   // the ends stay cut off square
}

TEST(lines_corners_agree_with_their_shape_point_by_point) {
    // Lines around a triangle and a lopsided five-sided shape, with each
    // kind of corner, under matrices that turn, widen, slant and turn over
    // the pen, thin at one pixel to the point and wide at two: every
    // pixel's share against what the sides of the shape say the line
    // covers, tried at 8 x 8 points.
    const std::vector<std::vector<Point>> polygons = {
        {{-9, -6}, {10, -7}, {1, 10}},
        {{-10, -4}, {-2, -10}, {9, -6}, {11, 5}, {-5, 9}},
    };
    const Matrix matrices[] = {
        {1, 0, 0, 1, 24, 24},
        {1.7, 0, 0, 0.7, 24, 24},
        {1.1, 0.8, -0.3, 0.6, 24, 24},
        {0.5, 0, 0, -1.6, 24, 24},
    };
    const double sizes[][2] = {{1.5, 1.0}, {5.0, 2.0}};   // the width of the line, and pixels to the point
    using pdfwriter::num;
    for (const std::vector<Point>& polygon : polygons) {
        for (const Matrix& matrix : matrices) {
            for (int join = 0; join < 3; ++join) {
                for (const double* size : sizes) {
                    const double width = size[0], scale = size[1];
                    std::string content = "q " + num(matrix.a) + " " + num(matrix.b) + " " + num(matrix.c) + " " + num(matrix.d) + " " +
                                          num(matrix.e) + " " + num(matrix.f) + " cm " + num(join) + " j " + num(width) + " w ";
                    for (size_t i = 0; i < polygon.size(); ++i) content += num(polygon[i].x) + " " + num(polygon[i].y) + (i == 0 ? " m " : " l ");
                    content += "s Q";
                    auto doc = Document::fromBytes(onePagePdf(content, "[0 0 48 48]"));
                    const PageContent c = interpretPage(*doc, 0);
                    CHECK_EQ(c.list.shapes.size(), size_t(1));
                    int w, h;
                    const Matrix m = pageToDevice(doc->page(0), scale, &w, &h);
                    Pixmap p(w, h, 0xFFFFFFFF);
                    GlyphCache cache;
                    drawDisplayList(c.list, m, p, cache);
                    const std::vector<double> truth = coveredWhere(LineAround(polygon, width / 2, join), matrix, m, w, h, 8);
                    double worst = 0, sum = 0, total = 0;
                    for (int y = 0; y < h; ++y) {
                        for (int x = 0; x < w; ++x) {
                            const double share = truth[static_cast<size_t>(y) * w + x];
                            worst = std::max(worst, std::fabs(black(p, x, y) / 255.0 - share));
                            sum += black(p, x, y) / 255.0;
                            total += share;
                        }
                    }
                    // The 64 points of a pixel place an edge to an eighth of it, which
                    // is a good part of a line that is not much wider than a pixel.
                    CHECK(worst < 0.12);
                    CHECK(total > 30 * width * scale * scale);
                    CHECK_NEAR(sum, total, (width < 2 ? 0.008 : 0.004) * total);
                }
            }
        }
    }
}

TEST(lines_along_curves_have_no_corners_to_show) {
    // A curve is drawn as many short straight pieces, each joined to the
    // next by the kind of corner asked for, and at that size the three
    // kinds are all but the same.
    const std::string ring = " j 6 w 1 0 0 1 20 20 cm " + circle(12) + "S";
    const Pixmap pointed = draw("0" + ring, 40, 3), round = draw("1" + ring, 40, 3), cut = draw("2" + ring, 40, 3);
    const double area = kPi * (15 * 15 - 9 * 9) * 9;
    CHECK_NEAR(ink(pointed), area, 0.003 * area);
    CHECK_NEAR(ink(round), area, 0.003 * area);
    CHECK_NEAR(ink(cut), area, 0.003 * area);
    for (size_t i = 0; i < pointed.px.size(); ++i) {
        CHECK(std::abs(static_cast<int>(pointed.px[i] & 0xFF) - static_cast<int>(round.px[i] & 0xFF)) <= 12);
        CHECK(std::abs(static_cast<int>(cut.px[i] & 0xFF) - static_cast<int>(round.px[i] & 0xFF)) <= 12);
    }
    // Round corners far beyond the page, and wider than it, do no harm.
    for (uint32_t v : draw("1 j 100000000 w 10 -5 m 10 30 l 40 50 l S").px) CHECK_EQ(v, 0xFF000000u);
    for (uint32_t v : draw("1 j " + std::string(40, '9') + " w 10 -5 m 10 30 l 40 50 l S").px) CHECK_EQ(v, 0xFF000000u);
    CHECK_NEAR(ink(draw("1 j 2 w -100000000 10 m 100000000 10 l 100000000 100000000 l S")), 40, 1e-6);
}
