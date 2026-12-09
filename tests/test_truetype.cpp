// TrueType font programs: the tables, the outlines of simple glyphs and of
// glyphs put together from others, code maps and glyph names, what is said
// of a damaged font, and the programs a PDF file embeds.
//
// The fonts are made two ways. RawFont puts one together from bytes written
// out in the test, so that what the reader makes of them is checked against
// the format and not against the project's own writer. tools/ttfwriter
// writes the rest, and tests/truetype_with_ghostscript.py has Ghostscript
// read what that writer writes.

#include <cmath>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "app/script.h"
#include "check.h"
#include "font/truetype.h"
#include "helpers.h"
#include "pdf/error.h"
#include "pdf/object.h"
#include "render/glyphcache.h"
#include "render/renderer.h"
#include "samplefont.h"
#include "ttfwriter.h"

using namespace minipdf;
using font::Outline;
using font::TrueType;

namespace {

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

std::string be16(int v) {
    return {static_cast<char>((v >> 8) & 0xFF), static_cast<char>(v & 0xFF)};
}
std::string be32(uint32_t v) { return be16(static_cast<int>(v >> 16)) + be16(static_cast<int>(v & 0xFFFF)); }
std::string bytes(std::initializer_list<int> values) {
    std::string out;
    for (int v : values) out += static_cast<char>(v);
    return out;
}

// An outline as text: "M 0 0 L 500 1000 L 1000 0 Z", contours separated by " | ".
std::string pathText(const Outline& outline) {
    std::string out;
    size_t at = 0;
    auto point = [&] {
        const Point p = outline.points[at++];
        return " " + pdf::formatNumber(p.x, 3) + " " + pdf::formatNumber(p.y, 3);
    };
    for (Outline::Op op : outline.ops) {
        switch (op) {
            case Outline::Op::Move:
                out += std::string(out.empty() ? "" : " | ") + "M" + point();
                break;
            case Outline::Op::Line:
                out += " L" + point();
                break;
            case Outline::Op::Quad:
                out += " Q" + point();
                out += point();
                break;
            case Outline::Op::Cubic:
                out += " C" + point();
                out += point();
                out += point();
                break;
            case Outline::Op::Close:
                out += " Z";
                break;
        }
    }
    return out;
}

// A font put together from bytes: the glyphs' data as given, and around it
// only the tables that say where the glyphs are.
struct RawFont {
    std::vector<std::string> glyphs;
    bool longLoca = false;
    int unitsPerEm = 1000;
    int glyphCount = -1;                        // what maxp says; -1 for as many as there are
    std::map<std::string, std::string> more;    // further tables, by tag; replaces one of the same tag
    std::vector<std::string> without;           // tables to leave out
    std::string last;                           // the table to put at the end of the file

    std::string build() const {
        std::map<std::string, std::string> tables;
        std::string glyf, loca;
        for (const std::string& g : glyphs) {
            loca += longLoca ? be32(static_cast<uint32_t>(glyf.size())) : be16(static_cast<int>(glyf.size() / 2));
            glyf += g;
            if (glyf.size() % 2) glyf += '\0';
        }
        loca += longLoca ? be32(static_cast<uint32_t>(glyf.size())) : be16(static_cast<int>(glyf.size() / 2));
        std::string head(54, '\0');
        head.replace(0, 4, be32(0x00010000));
        head.replace(12, 4, be32(0x5F0F3CF5));
        head.replace(18, 2, be16(unitsPerEm));
        head.replace(36, 8, be16(-10) + be16(-20) + be16(1000) + be16(900));
        head.replace(50, 2, be16(longLoca ? 1 : 0));
        tables["head"] = head;
        tables["maxp"] = be32(0x00010000) + be16(glyphCount < 0 ? static_cast<int>(glyphs.size()) : glyphCount) +
                         std::string(26, '\0');
        tables["glyf"] = glyf;
        tables["loca"] = loca;
        for (const auto& [tag, data] : more) tables[tag] = data;
        for (const std::string& tag : without) tables.erase(tag);

        std::string file = be32(0x00010000) + be16(static_cast<int>(tables.size())) + be16(0) + be16(0) + be16(0);
        // The list of tables is in the order of their names; the tables
        // themselves may lie in any order.
        std::string body;
        const size_t start = 12 + 16 * tables.size();
        std::map<std::string, size_t> placeOf;
        for (int pass = 0; pass < 2; ++pass) {
            for (const auto& [tag, data] : tables) {
                if ((tag == last) != (pass == 1)) continue;
                placeOf[tag] = start + body.size();
                body += data;
                while (body.size() % 4) body += '\0';
            }
        }
        for (const auto& [tag, data] : tables) {
            file += tag + be32(0) + be32(static_cast<uint32_t>(placeOf[tag])) + be32(static_cast<uint32_t>(data.size()));
        }
        return file + body;
    }
};

// The start of a glyph's data: the number of contours and the box.
std::string glyphHead(int contours, int x0, int y0, int x1, int y1) {
    return be16(contours) + be16(x0) + be16(y0) + be16(x1) + be16(y1);
}

// A square of 100 with its corner at the origin, in full: four points on
// the outline, each step in two bytes.
std::string squareGlyph() {
    return glyphHead(1, 0, 0, 100, 100) + be16(3) + be16(0) + bytes({0x01, 0x01, 0x01, 0x01}) +
           be16(0) + be16(0) + be16(100) + be16(0) +      // x: 0, 0, 100, 100
           be16(0) + be16(100) + be16(0) + be16(-100);    // y: 0, 100, 100, 0
}

std::shared_ptr<const TrueType> opened(const std::string& data) {
    std::string why;
    auto font = TrueType::read(data, &why);
    if (!font) testing::fail(__FILE__, __LINE__, "the font cannot be read: " + why);
    return font;
}

// The outline of a glyph, or "cannot be read: " and the reason.
std::string glyphPath(const TrueType& font, int index) {
    TrueType::Glyph glyph;
    std::string why;
    if (!font.glyph(index, glyph, &why)) return "cannot be read: " + why;
    return pathText(glyph.outline);
}

std::string whyNot(const std::string& data) {
    std::string why;
    return TrueType::read(data, &why) ? "it can be read" : why;
}

bool anyProblem(const TrueType& font, const std::string& needle) {
    for (const std::string& p : font.problems()) {
        if (contains(p, needle)) return true;
    }
    return false;
}

// A writer's font with glyph 0 a box and the glyphs given after it.
ttfwriter::Font designOf(std::vector<ttfwriter::Glyph> glyphs) {
    ttfwriter::Font design;
    ttfwriter::Glyph box;
    box.name = ".notdef";
    box.advance = 500;
    box.contours = {{{0, 0}, {0, 100}, {100, 100}, {100, 0}}};
    design.glyphs.push_back(box);
    for (ttfwriter::Glyph& g : glyphs) design.glyphs.push_back(std::move(g));
    return design;
}

ttfwriter::Glyph shape(const std::string& name, std::vector<ttfwriter::Contour> contours, int advance = 500) {
    ttfwriter::Glyph g;
    g.name = name;
    g.advance = advance;
    g.contours = std::move(contours);
    return g;
}

ttfwriter::Glyph madeOf(const std::string& name, std::vector<ttfwriter::Component> parts) {
    ttfwriter::Glyph g;
    g.name = name;
    g.advance = 500;
    g.components = std::move(parts);
    return g;
}

ttfwriter::Component part(int glyph, int dx = 0, int dy = 0) {
    ttfwriter::Component c;
    c.glyph = glyph;
    c.dx = dx;
    c.dy = dy;
    return c;
}

struct Random {
    uint64_t state;
    uint32_t next() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(state >> 33);
    }
    size_t below(size_t n) { return n ? next() % n : 0; }
};

// Reads everything a font has, whatever its bytes are: this may only finish.
// Returns how many of its glyphs had an outline.
int exercise(const std::string& data) {
    std::string why;
    auto font = TrueType::read(data, &why);
    if (!font) {
        CHECK(!why.empty());
        return -1;
    }
    int drawn = 0;
    for (int g = 0; g < font->glyphCount(); ++g) {
        TrueType::Glyph glyph;
        std::string reason;
        if (font->glyph(g, glyph, &reason)) {
            drawn += !glyph.outline.empty();
            CHECK(glyph.outline.points.size() <= (1u << 19));
        } else {
            CHECK(!reason.empty());
            CHECK(glyph.outline.empty());
        }
        font->advance(g);
        font->leftSideBearing(g);
        font->glyphName(g);
    }
    for (const TrueType::CodeMap& map : font->codeMaps()) {
        for (uint32_t code : {0u, 32u, 65u, 255u, 0x3B1u, 0xF041u, 0xFFFFu, 0x10000u, 0x1F600u, 0xFFFFFFFFu}) {
            const int glyph = font->glyphFor(map.platform, map.encoding, code);
            CHECK(glyph >= 0 && glyph < font->glyphCount());
        }
    }
    font->glyphByName("A");
    font->glyphByName("increment");
    return drawn;
}

}  // namespace

TEST(truetype_reads_a_glyph_written_out_by_hand) {
    // A triangle. The first point stays at the origin, which the flag says
    // without any coordinate bytes (0x31: on the outline, x the same, y the
    // same). The other two have steps of two bytes each way and share a
    // flag, written once with a count of one more (0x09, 0x01).
    RawFont raw;
    raw.glyphs = {squareGlyph(), glyphHead(1, 0, 0, 1000, 1000) + be16(2) + be16(0) + bytes({0x31, 0x09, 0x01}) +
                                     be16(500) + be16(500) + be16(1000) + be16(-1000)};
    auto font = opened(raw.build());
    CHECK_EQ(font->glyphCount(), 2);
    CHECK_EQ(font->unitsPerEm(), 1000);
    CHECK_EQ(font->box().x0, -10.0);
    CHECK_EQ(font->box().y1, 900.0);
    CHECK(font->problems().size() == 1);   // no hmtx: that is all
    CHECK(anyProblem(*font, "its glyphs have no widths of their own"));

    TrueType::Glyph glyph;
    CHECK(font->glyph(1, glyph));
    CHECK_EQ(pathText(glyph.outline), std::string("M 0 0 L 500 1000 L 1000 0 Z"));
    CHECK_EQ(glyph.contours, 1);
    CHECK_EQ(glyph.points, 3);
    CHECK(glyph.components.empty());
    CHECK_EQ(glyph.box.x1, 1000.0);
    CHECK_EQ(glyph.box.y1, 1000.0);
    CHECK_EQ(glyphPath(*font, 0), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z"));

    // The same file with four bytes for each place in loca.
    raw.longLoca = true;
    auto wide = opened(raw.build());
    CHECK_EQ(glyphPath(*wide, 1), std::string("M 0 0 L 500 1000 L 1000 0 Z"));
    CHECK_EQ(glyphPath(*wide, 0), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z"));
}

TEST(truetype_reads_steps_of_one_byte_and_passes_over_instructions) {
    // Four points with steps of one byte, whose sign is in the flag, and
    // steps of nothing; three bytes of instructions before the flags.
    //   (10,20)    x +10, y +20   0x37
    //   (110,20)   x +100, y same 0x33
    //   (110,-30)  x same, y -50  0x15
    //   (10,-30)   x -100, y same 0x23
    RawFont raw;
    raw.glyphs = {glyphHead(1, 10, -30, 110, 20) + be16(3) + be16(3) + bytes({0xB0, 0x01, 0x2D}) +
                  bytes({0x37, 0x33, 0x15, 0x23}) + bytes({10, 100, 100}) + bytes({20, 50})};
    auto font = opened(raw.build());
    CHECK_EQ(glyphPath(*font, 0), std::string("M 10 20 L 110 20 L 110 -30 L 10 -30 Z"));
}

TEST(truetype_makes_curves_of_points_off_the_outline) {
    using ttfwriter::Contour;
    const bool off = false;
    auto font = opened(ttfwriter::write(designOf({
        // A point off the outline between two on it is the control point of
        // one curve; two in a row have a point on the outline half way
        // between them, which the font leaves out.
        shape("curves", {Contour{{0, 0}, {0, 100, off}, {100, 100}, {200, 100, off}, {200, 0, off}, {100, -50}}}),
        // No point on the outline at all: it starts half way between the
        // last point and the first.
        shape("round", {Contour{{0, 0, off}, {100, 0, off}, {100, 100, off}, {0, 100, off}}}),
        // The first point is off the outline: the contour starts at the
        // first one that is on it and comes round to the others.
        shape("late", {Contour{{50, 100, off}, {100, 0}, {0, 0}}}),
        // The last point is off the outline: a curve closes the contour.
        shape("closing", {Contour{{0, 0}, {100, 0}, {100, 100, off}}}),
        // One point alone is no shape; two are a line there and back.
        shape("marks", {Contour{{40, 40}}, Contour{{0, 0}, {10, 30}}, Contour{{7, 7, off}}}),
        shape("empty", {}),
    })));
    CHECK_EQ(glyphPath(*font, 1), std::string("M 0 0 Q 0 100 100 100 Q 200 100 200 50 Q 200 0 100 -50 Z"));
    CHECK_EQ(glyphPath(*font, 2), std::string("M 0 50 Q 0 0 50 0 Q 100 0 100 50 Q 100 100 50 100 Q 0 100 0 50 Z"));
    CHECK_EQ(glyphPath(*font, 3), std::string("M 100 0 L 0 0 Q 50 100 100 0 Z"));
    CHECK_EQ(glyphPath(*font, 4), std::string("M 0 0 L 100 0 Q 100 100 0 0 Z"));
    CHECK_EQ(glyphPath(*font, 5), std::string("M 0 0 L 10 30 Z"));
    CHECK_EQ(glyphPath(*font, 6), std::string(""));

    TrueType::Glyph marks, empty;
    CHECK(font->glyph(5, marks));
    CHECK_EQ(marks.contours, 3);   // as the font has them, shape or not
    CHECK_EQ(marks.points, 4);
    CHECK(font->glyph(6, empty));
    CHECK(empty.outline.empty());
    CHECK_EQ(empty.points, 0);
}

TEST(truetype_points_written_short_and_in_full_read_alike) {
    // Steps of every size a point can be written with: none, one byte either
    // way up to 255, two bytes from 256 on; and 700 points with the same
    // flag, which the short form writes as a flag and a count, three times.
    ttfwriter::Contour steps;
    int x = 0, y = 0;
    for (int step : {0, 1, -1, 255, -255, 256, -256, 3000, -3000, 0, 7, 0, -9, 12000, -11000}) {
        x += step;
        steps.push_back({x, y});
        y -= step / 2;
        steps.push_back({x, y});
    }
    ttfwriter::Contour stairs;
    for (int i = 0; i < 700; ++i) stairs.push_back({i * 3, i * 5, i % 7 != 0});
    std::string expected[2];
    for (int form = 0; form < 4; ++form) {
        ttfwriter::Font design = designOf({shape("steps", {steps}), shape("stairs", {stairs})});
        design.compactPoints = form & 1;
        design.longOffsets = form & 2;
        const std::string file = ttfwriter::write(design);
        auto font = opened(file);
        std::string path = "M 0 0";
        for (size_t i = 1; i < steps.size(); ++i) {
            path += " L " + std::to_string(steps[i].x) + " " + std::to_string(steps[i].y);
        }
        CHECK_EQ(glyphPath(*font, 1), path + " Z");
        TrueType::Glyph glyph;
        CHECK(font->glyph(2, glyph));
        CHECK_EQ(glyph.points, 700);
        // Every point of the stairs is in the outline: as a corner, or as
        // the control point of a curve.
        size_t found = 0;
        for (const ttfwriter::Pt& p : stairs) {
            for (const Point& q : glyph.outline.points) {
                if (q.x == p.x && q.y == p.y) {
                    ++found;
                    break;
                }
            }
        }
        CHECK_EQ(found, stairs.size());
        if (form < 2) expected[form] = pathText(glyph.outline);
        else CHECK_EQ(pathText(glyph.outline), expected[form - 2]);
    }
    CHECK_EQ(expected[0], expected[1]);
}

TEST(truetype_puts_a_glyph_together_from_parts_written_out_by_hand) {
    // Two parts, both the square of glyph 0.
    //   0x0023  the offsets are two bytes each, they are offsets, more follow:  glyph 0 moved by (300, -50)
    //   0x000A  one byte each, offsets, one scale: glyph 0 at half size (0x2000 of 0x4000), moved by (-10, 5)
    RawFont raw;
    raw.glyphs = {squareGlyph(), glyphHead(-1, -10, -50, 400, 55) + be16(0x0023) + be16(0) + be16(300) + be16(-50) +
                                     be16(0x000A) + be16(0) + bytes({0xF6, 0x05}) + be16(0x2000)};
    auto font = opened(raw.build());
    TrueType::Glyph glyph;
    std::string why;
    CHECK(font->glyph(1, glyph, &why));
    CHECK_EQ(why, std::string());
    CHECK_EQ(pathText(glyph.outline), std::string("M 300 -50 L 300 50 L 400 50 L 400 -50 Z | M -10 5 L -10 55 L 40 55 L 40 5 Z"));
    CHECK_EQ(glyph.contours, 2);
    CHECK_EQ(glyph.points, 8);
    CHECK_EQ(glyph.components.size(), size_t(2));
    CHECK_EQ(glyph.components[0], 0);
    CHECK_EQ(glyph.box.x0, -10.0);
    CHECK_EQ(glyph.box.x1, 400.0);

    // Two scales (0x0040): x at -1 (0xC000), y at 1.5 (0x6000). And a whole
    // matrix (0x0080) that turns the square a quarter round to the left:
    // x' = -y, y' = x, written as xx 0, yx 1, xy -1, yy 0.
    raw.glyphs[1] = glyphHead(-1, 0, 0, 0, 0) + be16(0x0062) + be16(0) + bytes({0, 0}) + be16(0xC000) + be16(0x6000) +
                    be16(0x0083) + be16(0) + be16(1000) + be16(0) + be16(0) + be16(0x4000) + be16(0xC000) + be16(0);
    font = opened(raw.build());
    CHECK_EQ(glyphPath(*font, 1),
             std::string("M 0 0 L 0 150 L -100 150 L -100 0 Z | M 1000 0 L 900 0 L 900 100 L 1000 100 Z"));
}

TEST(truetype_fits_parts_by_offsets_scaled_or_not_and_by_points) {
    using ttfwriter::Component;
    // Glyph 1 is a triangle; the others are made of it and of the box.
    ttfwriter::Component half = part(1, 100, 60);
    half.transform = Component::Transform::Scale;
    half.xx = 0.5;
    ttfwriter::Component halfScaled = half;
    halfScaled.scaledOffset = true;     // the offset is halved with the part
    ttfwriter::Component sheared = part(1, 101, 100);
    sheared.transform = Component::Transform::Matrix;
    sheared.xx = 0.75;
    sheared.xy = 1;                     // x' = 0.75 x + y
    sheared.yy = 0.5;
    sheared.scaledOffset = true;        // by the lengths of the matrix's rows, 1.25 and 0.5, and rounded: 126, 50
    // The triangle's second point (its top) is put on the box's third point
    // (its top right corner, 100 100).
    ttfwriter::Component fitted = part(1);
    fitted.match = true;
    fitted.dx = 2;
    fitted.dy = 1;
    // The same with the triangle at half size: the point is found after scaling.
    ttfwriter::Component fittedHalf = fitted;
    fittedHalf.transform = Component::Transform::Scale;
    fittedHalf.xx = 0.5;
    ttfwriter::Component wide = part(1, 5, -3);
    wide.words = true;
    ttfwriter::Component small = part(7);   // a part that is itself made of parts
    small.transform = Component::Transform::Scale;
    small.xx = 0.5;
    small.dx = 1000;
    auto font = opened(ttfwriter::write(designOf({
        shape("triangle", {{{0, 0}, {200, 400}, {400, 0}}}),
        madeOf("half", {half}),
        madeOf("halfScaled", {halfScaled}),
        madeOf("sheared", {sheared}),
        madeOf("fitted", {part(0), fitted}),
        madeOf("fittedHalf", {part(0), fittedHalf}),
        madeOf("pair", {part(0, -128, 127), wide}),
        madeOf("deep", {small, part(0)}),
    })));
    CHECK_EQ(glyphPath(*font, 2), std::string("M 100 60 L 200 260 L 300 60 Z"));
    CHECK_EQ(glyphPath(*font, 3), std::string("M 50 30 L 150 230 L 250 30 Z"));
    CHECK_EQ(glyphPath(*font, 4), std::string("M 126 50 L 676 250 L 426 50 Z"));
    CHECK_EQ(glyphPath(*font, 5), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z | M -100 -300 L 100 100 L 300 -300 Z"));
    CHECK_EQ(glyphPath(*font, 6), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z | M 0 -100 L 100 100 L 200 -100 Z"));
    CHECK_EQ(glyphPath(*font, 7), std::string("M -128 127 L -128 227 L -28 227 L -28 127 Z | M 5 -3 L 205 397 L 405 -3 Z"));
    CHECK_EQ(glyphPath(*font, 8), std::string("M 936 63.5 L 936 113.5 L 986 113.5 L 986 63.5 Z | M 1002.5 -1.5 L 1102.5 198.5 "
                                              "L 1202.5 -1.5 Z | M 0 0 L 0 100 L 100 100 L 100 0 Z"));
    TrueType::Glyph deep;
    CHECK(font->glyph(8, deep));
    CHECK_EQ(deep.components.size(), size_t(2));   // the two it names, not what those are made of
    CHECK_EQ(deep.components[0], 7);
    CHECK_EQ(deep.points, 11);
}

TEST(truetype_refuses_a_glyph_whose_parts_cannot_be_put_together) {
    using ttfwriter::Component;
    ttfwriter::Component missingPoint = part(1);
    missingPoint.match = true;
    missingPoint.dx = 4;   // the box has points 0 to 3
    missingPoint.dy = 0;
    std::vector<ttfwriter::Component> many(5000, part(1));
    ttfwriter::Contour heavy;   // 50 points; 3000 of it are more points than any glyph has
    for (int i = 0; i < 50; ++i) heavy.push_back({i * 10, (i % 2) * 100});
    ttfwriter::Font design = designOf({
        shape("triangle", {{{0, 0}, {200, 400}, {400, 0}}}),
        madeOf("itself", {part(0), part(2)}),
        madeOf("round", {part(4)}),
        madeOf("andRound", {part(3)}),
        madeOf("lost", {part(0), part(99)}),
        madeOf("unfitted", {part(0), missingPoint}),
        madeOf("many", many),
        madeOf("sound", {part(0), part(1, 10, 10)}),
        shape("heavy", {heavy}),
        madeOf("tooHeavy", std::vector<ttfwriter::Component>(3000, part(9))),
    });
    // A chain of glyphs each made of the next: 16 deep reads, 17 does not.
    const int chain = static_cast<int>(design.glyphs.size());
    for (int i = 0; i < 20; ++i) design.glyphs.push_back(madeOf("chain", {part(i == 19 ? 1 : chain + i + 1)}));
    auto font = opened(ttfwriter::write(design));

    CHECK(contains(glyphPath(*font, 2), "cannot be read: its part, glyph 2, cannot be read: its part, glyph 2, cannot be read"));
    CHECK(contains(glyphPath(*font, 2), "its parts are made of parts more than 16 deep"));
    CHECK(contains(glyphPath(*font, 3), "its parts are made of parts more than 16 deep"));
    CHECK_EQ(glyphPath(*font, 5), std::string("cannot be read: it names glyph 99 as a part, and the font has only 31 glyphs"));
    CHECK_EQ(glyphPath(*font, 6), std::string("cannot be read: its part, glyph 1, is fitted to a point that is not there"));
    CHECK_EQ(glyphPath(*font, 7), std::string("cannot be read: it is put together from more than 4096 parts"));
    CHECK_EQ(glyphPath(*font, 10), std::string("cannot be read: it has more points than a glyph can have (131072 at most)"));
    // The glyphs around them are not harmed.
    CHECK_EQ(glyphPath(*font, 8), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z | M 10 10 L 210 410 L 410 10 Z"));
    CHECK_EQ(glyphPath(*font, chain + 19 - 15), std::string("M 0 0 L 200 400 L 400 0 Z"));
    CHECK(contains(glyphPath(*font, chain + 19 - 16), "more than 16 deep"));
    // A glyph that cannot be read gives nothing, not half of itself.
    TrueType::Glyph glyph;
    CHECK(!font->glyph(5, glyph));
    CHECK(glyph.outline.empty());
    CHECK(glyph.components.empty());
}

TEST(truetype_refuses_a_glyph_whose_data_is_damaged) {
    const std::string square = squareGlyph();
    RawFont raw;
    raw.glyphs = {
        square,
        // The ends of the contours go backwards.
        glyphHead(2, 0, 0, 0, 0) + be16(3) + be16(2) + be16(0) + bytes({1, 1, 1, 1}) + std::string(16, '\0'),
        // A flag is to be repeated 200 times, for a glyph of four points.
        glyphHead(1, 0, 0, 0, 0) + be16(3) + be16(0) + bytes({0x09, 200}) + std::string(16, '\0'),
        // The coordinates stop half way.
        square.substr(0, square.size() - 5),
        // Only the number of contours is there.
        be16(1) + be16(0),
        // Instructions said to be longer than the glyph.
        glyphHead(1, 0, 0, 0, 0) + be16(3) + be16(5000) + bytes({1, 1, 1, 1}) + std::string(16, '\0'),
        // A list of parts that says more follow, and ends.
        glyphHead(-1, 0, 0, 0, 0) + be16(0x0023) + be16(0) + be16(1) + be16(1),
        square,
    };
    auto font = opened(raw.build());
    CHECK_EQ(glyphPath(*font, 1), std::string("cannot be read: the ends of its contours are not in order"));
    CHECK_EQ(glyphPath(*font, 2), std::string("cannot be read: its flags go on after its last point"));
    CHECK_EQ(glyphPath(*font, 3), std::string("cannot be read: its data is cut short"));
    CHECK_EQ(glyphPath(*font, 4), std::string("cannot be read: its data is cut short"));
    CHECK_EQ(glyphPath(*font, 5), std::string("cannot be read: its data is cut short"));
    CHECK_EQ(glyphPath(*font, 6), std::string("cannot be read: its list of parts is cut short"));
    CHECK_EQ(glyphPath(*font, 0), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z"));
    CHECK_EQ(glyphPath(*font, 7), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z"));
    CHECK_EQ(glyphPath(*font, 8), std::string("cannot be read: the font has no such glyph (it has 8)"));
    CHECK_EQ(glyphPath(*font, -1), std::string("cannot be read: the font has no such glyph (it has 8)"));

    // Places in loca that cannot be: an end before its start, and a start
    // beyond the glyph data. An end beyond the data is let pass when the
    // glyph is whole all the same.
    RawFont places;
    places.glyphs = {square, square, square};
    const int size = static_cast<int>(square.size() / 2);
    places.more["loca"] = be16(0) + be16(size) + be16(size - 2) + be16(3 * size);
    font = opened(places.build());
    CHECK_EQ(glyphPath(*font, 0), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z"));
    CHECK_EQ(glyphPath(*font, 1), std::string("cannot be read: the loca table has its end before its start"));
    places.more["loca"] = be16(0) + be16(size) + be16(30000) + be16(30001);
    font = opened(places.build());
    CHECK_EQ(glyphPath(*font, 1), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z"));
    CHECK_EQ(glyphPath(*font, 2), std::string("cannot be read: the loca table puts it beyond the end of the glyf table"));
    places.more["loca"] = be16(0) + be16(size) + be16(2 * size) + be16(40000);
    font = opened(places.build());
    CHECK_EQ(glyphPath(*font, 2), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z"));
}

TEST(truetype_gives_each_glyph_its_advance) {
    // Three glyphs have an advance of their own; the two after them share
    // the last one's, and have only their left side bearing in the table.
    RawFont raw;
    raw.glyphs = std::vector<std::string>(5, squareGlyph());
    std::string hhea(36, '\0');
    hhea.replace(4, 4, be16(800) + be16(-200));
    hhea.replace(34, 2, be16(3));
    raw.more["hhea"] = hhea;
    raw.more["hmtx"] = be16(500) + be16(10) + be16(600) + be16(-20) + be16(65000) + be16(30) + be16(40) + be16(-50);
    auto font = opened(raw.build());
    CHECK(font->problems().empty());
    CHECK_EQ(font->ascent(), 800);
    CHECK_EQ(font->descent(), -200);
    CHECK_EQ(font->advance(0), 500);
    CHECK_EQ(font->advance(1), 600);
    CHECK_EQ(font->advance(2), 65000);
    CHECK_EQ(font->advance(3), 65000);
    CHECK_EQ(font->advance(4), 65000);
    CHECK_EQ(font->advance(5), 0);
    CHECK_EQ(font->advance(-1), 0);
    CHECK_EQ(font->leftSideBearing(1), -20);
    CHECK_EQ(font->leftSideBearing(2), 30);
    CHECK_EQ(font->leftSideBearing(3), 40);
    CHECK_EQ(font->leftSideBearing(4), -50);

    // The writer's fonts, with every glyph its own advance and with two.
    for (int advances : {0, 2}) {
        ttfwriter::Font design = designOf({shape("a", {{{10, 0}, {10, 5}, {20, 0}}}, 700), shape("b", {}, 250)});
        design.advances = advances;
        font = opened(ttfwriter::write(design));
        CHECK_EQ(font->advance(0), 500);
        CHECK_EQ(font->advance(1), 700);
        CHECK_EQ(font->advance(2), advances == 2 ? 700 : 250);
        CHECK_EQ(font->leftSideBearing(1), 10);
    }
}

TEST(truetype_reads_a_code_map_written_out_by_hand) {
    // Format 4 with three stretches of codes:
    //   U+0041 to U+0043  add 0xFFC0 to the code (glyphs 1 to 3)
    //   U+0061 to U+0063  look in the list after the stretches, which has glyphs 5, 0 (none) and 4;
    //                     the offset to it counts from where the offset itself is: 4 bytes on
    //   U+FFFF            the stretch that ends every such map
    const std::string format4 = be16(4) + be16(46) + be16(0) + be16(6) + be16(4) + be16(1) + be16(2) +
                                be16(0x43) + be16(0x63) + be16(0xFFFF) + be16(0) +
                                be16(0x41) + be16(0x61) + be16(0xFFFF) +
                                be16(0xFFC0) + be16(0) + be16(1) +
                                be16(0) + be16(4) + be16(0) +
                                be16(5) + be16(0) + be16(4);
    // Format 12 with two stretches: U+1F600 to U+1F602 are glyphs 2 to 4, U+20000 is glyph 1.
    const std::string format12 = be16(12) + be16(0) + be32(40) + be32(0) + be32(2) +
                                 be32(0x1F600) + be32(0x1F602) + be32(2) + be32(0x20000) + be32(0x20000) + be32(1);
    // Format 6: the codes 100 to 102 are glyphs 3, 0 and 5.
    const std::string format6 = be16(6) + be16(16) + be16(0) + be16(100) + be16(3) + be16(3) + be16(0) + be16(5);
    // Format 0: a byte for each of 256 codes.
    std::string format0 = be16(0) + be16(262) + be16(0) + std::string(256, '\0');
    format0[6 + 65] = 2;
    format0[6 + 255] = 5;
    // Format 2, for the two-byte encodings of East Asia, is not read.
    const std::string format2 = be16(2) + be16(6) + be16(0);
    RawFont raw;
    raw.glyphs = std::vector<std::string>(6, squareGlyph());
    const int first = 4 + 8 * 6;
    auto at = [&](size_t before) { return be32(static_cast<uint32_t>(first + before)); };
    raw.more["cmap"] = be16(0) + be16(6) +
                       be16(1) + be16(0) + at(0) +
                       be16(3) + be16(0) + at(format0.size()) +
                       be16(3) + be16(1) + at(format0.size() + format6.size()) +
                       be16(3) + be16(2) + at(format0.size() + format6.size() + format4.size()) +
                       be16(3) + be16(10) + at(format0.size() + format6.size() + format4.size() + format2.size()) +
                       be16(0) + be16(3) + be32(60000) +
                       format0 + format6 + format4 + format2 + format12;
    auto font = opened(raw.build());
    CHECK_EQ(font->codeMaps().size(), size_t(6));
    CHECK_EQ(font->codeMaps()[2].format, 4);
    CHECK(font->codeMaps()[2].readable);
    CHECK_EQ(font->codeMaps()[3].format, 2);
    CHECK(!font->codeMaps()[3].readable);
    CHECK(!font->codeMaps()[5].readable);   // it lies beyond the table
    CHECK(font->hasCodeMap(3, 1) && font->hasCodeMap(1, 0) && font->hasCodeMap(3, 10));
    CHECK(!font->hasCodeMap(3, 2) && !font->hasCodeMap(0, 3) && !font->hasCodeMap(3, 4));

    CHECK_EQ(font->glyphFor(3, 1, 0x40), 0);
    CHECK_EQ(font->glyphFor(3, 1, 0x41), 1);
    CHECK_EQ(font->glyphFor(3, 1, 0x43), 3);
    CHECK_EQ(font->glyphFor(3, 1, 0x44), 0);
    CHECK_EQ(font->glyphFor(3, 1, 0x61), 5);
    CHECK_EQ(font->glyphFor(3, 1, 0x62), 0);
    CHECK_EQ(font->glyphFor(3, 1, 0x63), 4);
    CHECK_EQ(font->glyphFor(3, 1, 0x64), 0);
    CHECK_EQ(font->glyphFor(3, 1, 0xFFFF), 0);
    CHECK_EQ(font->glyphFor(3, 1, 0x10041), 0);   // not the code's low 16 bits

    CHECK_EQ(font->glyphFor(3, 10, 0x1F5FF), 0);
    CHECK_EQ(font->glyphFor(3, 10, 0x1F600), 2);
    CHECK_EQ(font->glyphFor(3, 10, 0x1F602), 4);
    CHECK_EQ(font->glyphFor(3, 10, 0x1F603), 0);
    CHECK_EQ(font->glyphFor(3, 10, 0x20000), 1);
    CHECK_EQ(font->glyphFor(3, 10, 0xFFFFFFFF), 0);

    CHECK_EQ(font->glyphFor(3, 0, 99), 0);
    CHECK_EQ(font->glyphFor(3, 0, 100), 3);
    CHECK_EQ(font->glyphFor(3, 0, 101), 0);
    CHECK_EQ(font->glyphFor(3, 0, 102), 5);
    CHECK_EQ(font->glyphFor(3, 0, 103), 0);

    CHECK_EQ(font->glyphFor(1, 0, 65), 2);
    CHECK_EQ(font->glyphFor(1, 0, 255), 5);
    CHECK_EQ(font->glyphFor(1, 0, 256), 0);
    CHECK_EQ(font->glyphFor(3, 2, 65), 0);   // the map that is not read
    CHECK_EQ(font->glyphFor(7, 7, 65), 0);   // a map that is not there

    // A glyph number the font does not have counts as none.
    raw.glyphCount = 4;
    font = opened(raw.build());
    CHECK_EQ(font->glyphFor(3, 1, 0x43), 3);
    CHECK_EQ(font->glyphFor(3, 1, 0x61), 0);
    CHECK_EQ(font->glyphFor(3, 1, 0x63), 0);
    CHECK_EQ(font->glyphFor(1, 0, 255), 0);
}

TEST(truetype_code_maps_of_the_writer_read_back) {
    // The same codes and glyphs through each format the writer has. In
    // format 4 the first stretch has glyphs that follow each other and the
    // second has not, so that both ways of writing a stretch come up.
    std::vector<ttfwriter::Glyph> glyphs;
    for (int i = 0; i < 40; ++i) glyphs.push_back(shape("g" + std::to_string(i), {}));
    const std::map<uint32_t, int> codes = {{32, 3}, {33, 4}, {34, 5}, {65, 9}, {66, 7}, {67, 8}, {68, 30}, {200, 12}, {255, 40}};
    for (int format : {0, 4, 6, 12}) {
        ttfwriter::Font design = designOf(glyphs);
        ttfwriter::CodeMap map;
        map.platform = 3;
        map.encoding = format == 12 ? 10 : 1;
        map.format = format;
        map.glyphs = codes;
        if (format == 12) map.glyphs[0x1F600] = 20;
        design.codeMaps = {map};
        auto font = opened(ttfwriter::write(design));
        CHECK_EQ(font->codeMaps().size(), size_t(1));
        CHECK_EQ(font->codeMaps()[0].format, format);
        for (uint32_t code = 0; code < 300; ++code) {
            const auto found = codes.find(code);
            CHECK_EQ(font->glyphFor(3, map.encoding, code), found != codes.end() ? found->second : 0);
        }
        if (format == 12) CHECK_EQ(font->glyphFor(3, 10, 0x1F600), 20);
    }
}

TEST(truetype_names_its_glyphs_from_the_post_table) {
    // Format 2 by hand: five glyphs. The numbers below 258 are places in
    // the standard list (0 .notdef, 3 space, 36 A); the others count on
    // through the names that follow, each written after its length.
    std::string post = be32(0x00020000) + std::string(28, '\0') + be16(5) + be16(0) + be16(259) + be16(36) + be16(258) +
                       be16(3) + bytes({5}) + "Delta" + bytes({4}) + "a.sc";
    RawFont raw;
    raw.glyphs = std::vector<std::string>(5, squareGlyph());
    raw.more["post"] = post;
    auto font = opened(raw.build());
    CHECK(font->hasGlyphNames());
    CHECK_EQ(std::string(font->glyphName(0)), std::string(".notdef"));
    CHECK_EQ(std::string(font->glyphName(1)), std::string("a.sc"));
    CHECK_EQ(std::string(font->glyphName(2)), std::string("A"));
    CHECK_EQ(std::string(font->glyphName(3)), std::string("Delta"));
    CHECK_EQ(std::string(font->glyphName(4)), std::string("space"));
    CHECK_EQ(std::string(font->glyphName(5)), std::string());
    CHECK_EQ(font->glyphByName("A"), 2);
    CHECK_EQ(font->glyphByName("space"), 4);
    CHECK_EQ(font->glyphByName("a.sc"), 1);
    CHECK_EQ(font->glyphByName("B"), 0);
    // Another name of the same character finds the glyph; a variant of a
    // character does not stand in for the character itself.
    CHECK_EQ(font->glyphByName("increment"), 3);
    CHECK_EQ(font->glyphByName("uni2206"), 3);
    CHECK_EQ(font->glyphByName("a"), 0);

    // Format 1: no names in the table, the glyphs are the standard list.
    raw.glyphs = std::vector<std::string>(40, squareGlyph());
    raw.more["post"] = be32(0x00010000) + std::string(28, '\0');
    font = opened(raw.build());
    CHECK_EQ(std::string(font->glyphName(3)), std::string("space"));
    CHECK_EQ(std::string(font->glyphName(36)), std::string("A"));
    CHECK_EQ(font->glyphByName("B"), 37);

    // Format 3 has none, and neither has a font without the table.
    raw.more["post"] = be32(0x00030000) + std::string(28, '\0');
    font = opened(raw.build());
    CHECK(!font->hasGlyphNames());
    CHECK_EQ(font->glyphByName("A"), 0);
    raw.more.clear();
    CHECK(!opened(raw.build())->hasGlyphNames());

    // A name that runs past the end of the table, and a number with no
    // name behind it: the glyphs have no name, the others keep theirs.
    raw.glyphs = std::vector<std::string>(3, squareGlyph());
    raw.more["post"] = be32(0x00020000) + std::string(28, '\0') + be16(3) + be16(258) + be16(259) + be16(300) +
                       bytes({2}) + "ok" + bytes({200}) + "cut";
    font = opened(raw.build());
    CHECK_EQ(std::string(font->glyphName(0)), std::string("ok"));
    CHECK_EQ(std::string(font->glyphName(1)), std::string());
    CHECK_EQ(std::string(font->glyphName(2)), std::string());

    // The writer's names, by name and by place in the standard list.
    ttfwriter::Font design = designOf({shape("Aacute", {}), shape("whatever", {})});
    design.glyphs[2].standardName = 37;   // B
    font = opened(ttfwriter::write(design));
    CHECK_EQ(font->glyphByName("Aacute"), 1);
    CHECK_EQ(font->glyphByName("B"), 2);
    CHECK_EQ(font->glyphByName("whatever"), 0);
}

TEST(truetype_says_why_a_font_cannot_be_read) {
    RawFont raw;
    raw.glyphs = {squareGlyph(), squareGlyph()};
    CHECK_EQ(whyNot(""), std::string("it is too short to be a font (0 bytes)"));
    CHECK_EQ(whyNot("%!PS-AdobeFont-1.0: Sample 001.000\n"), std::string("it does not start as a TrueType font does"));
    CHECK_EQ(whyNot(be32(0x00010000) + be16(0) + std::string(6, '\0')), std::string("it has no tables"));

    RawFont lacking = raw;
    lacking.without = {"glyf"};
    CHECK_EQ(whyNot(lacking.build()), std::string("it has no glyf table, which holds the outlines"));
    lacking.more["CFF "] = "data";
    CHECK_EQ(whyNot(lacking.build()), std::string("its outlines are in the CFF format, which is not read yet"));
    lacking = raw;
    lacking.without = {"loca"};
    CHECK_EQ(whyNot(lacking.build()), std::string("it has no loca table, which says where each glyph is"));
    lacking.without = {"head"};
    CHECK_EQ(whyNot(lacking.build()), std::string("it has no head table"));
    lacking = raw;
    lacking.more["head"] = std::string(20, '\0');
    CHECK_EQ(whyNot(lacking.build()), std::string("its head table is cut short"));
    lacking = raw;
    lacking.unitsPerEm = 0;
    CHECK_EQ(whyNot(lacking.build()), std::string("its head table gives the em a size of 0"));
    lacking = raw;
    lacking.glyphCount = 0;
    CHECK_EQ(whyNot(lacking.build()), std::string("it has no glyphs"));
    lacking = raw;
    lacking.more["loca"] = be16(0);
    CHECK_EQ(whyNot(lacking.build()), std::string("its loca table has no glyph in it"));

    // An OpenType font starts with "OTTO" when its outlines are CFF; glyf
    // outlines under that heading read all the same.
    CHECK(TrueType::read(raw.build()) != nullptr);
    std::string otto = raw.build();
    otto.replace(0, 4, "OTTO");
    CHECK(TrueType::read(otto) != nullptr);
    // And "true" is how Apple's fonts start.
    otto.replace(0, 4, "true");
    CHECK(TrueType::read(otto) != nullptr);
}

TEST(truetype_reads_what_is_left_of_a_font_with_tables_missing_or_cut) {
    RawFont raw;
    raw.glyphs = {squareGlyph(), squareGlyph(), squareGlyph()};

    // Without maxp the loca table says how many glyphs there are.
    RawFont lacking = raw;
    lacking.without = {"maxp"};
    auto font = opened(lacking.build());
    CHECK_EQ(font->glyphCount(), 3);
    CHECK(anyProblem(*font, "it has no maxp table: the number of glyphs is taken from the loca table"));

    // More glyphs than loca has places for: the ones it has are read.
    lacking = raw;
    lacking.glyphCount = 10;
    font = opened(lacking.build());
    CHECK_EQ(font->glyphCount(), 3);
    CHECK(anyProblem(*font, "its loca table has the places of only 3 of its 10 glyphs"));
    CHECK_EQ(glyphPath(*font, 2), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z"));

    // A loca format that does not exist.
    lacking = raw;
    lacking.longLoca = true;
    std::string bytesOf = lacking.build();
    size_t offset = 0, length = 0;
    CHECK(ttfwriter::findTable(bytesOf, "head", offset, length));
    bytesOf[offset + 51] = 7;
    font = opened(bytesOf);
    CHECK(anyProblem(*font, "its head table names a loca format 7, which does not exist"));
    CHECK_EQ(glyphPath(*font, 2), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z"));

    // The file ends inside the glyph data: the table is cut short, the
    // glyphs before the cut read and the one it runs through does not.
    lacking = raw;
    lacking.last = "glyf";
    bytesOf = lacking.build();
    CHECK(ttfwriter::findTable(bytesOf, "glyf", offset, length));
    const size_t one = squareGlyph().size();
    font = opened(bytesOf.substr(0, offset + 2 * one + 9));
    CHECK(anyProblem(*font, "its table 'glyf' is cut short: " + std::to_string(2 * one + 9) + " of " + std::to_string(length) +
                                " bytes are there"));
    CHECK_EQ(glyphPath(*font, 1), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z"));
    CHECK_EQ(glyphPath(*font, 2), std::string("cannot be read: its data is cut short"));

    // The list of tables is cut short.
    const std::string whole = raw.build();
    std::string why;
    CHECK(TrueType::read(whole.substr(0, 12 + 16 * 2 + 5), &why) == nullptr);
    CHECK(!why.empty());

    // A table listed twice: the first one counts.
    std::string twice = whole;
    for (size_t record = 12; record < 12 + 16 * 4; record += 16) {
        if (twice.compare(record, 4, "loca") == 0) twice.replace(record, 4, "glyf");
    }
    CHECK_EQ(whyNot(twice), std::string("it has no loca table, which says where each glyph is"));

    // A collection: the first font in it is read.
    const std::string collection = std::string("ttcf") + be32(0x00010000) + be32(2) + be32(20) + be32(20);
    std::string inside = whole;
    for (size_t record = 12; record < 12 + 16 * 4; record += 16) {
        uint32_t at = 0;
        for (int i = 0; i < 4; ++i) at = (at << 8) | static_cast<uint8_t>(inside[record + 8 + static_cast<size_t>(i)]);
        inside.replace(record + 8, 4, be32(at + 20));
    }
    font = opened(collection + inside);
    CHECK_EQ(font->glyphCount(), 3);
    CHECK(anyProblem(*font, "it is a collection of 2 fonts: the first is used"));
    CHECK_EQ(glyphPath(*font, 2), std::string("M 0 0 L 0 100 L 100 100 L 100 0 Z"));
    CHECK_EQ(whyNot(std::string("ttcf") + be32(0x00010000) + be32(1) + be32(5000)), std::string("it is a font collection with no font in it"));
}

TEST(truetype_sample_font_reads_as_it_was_designed) {
    // Every glyph of the sample font, in each layout the writer has, against
    // what the writer itself makes of the design. (Ghostscript is what says
    // that the two are right: tests/truetype_with_ghostscript.py.)
    const ttfwriter::Font design = samplefont::make();
    CHECK(design.glyphs.size() > 95);
    for (int form = 0; form < 4; ++form) {
        ttfwriter::Font laidOut = design;
        laidOut.compactPoints = form & 1;
        laidOut.longOffsets = form & 2;
        laidOut.postFormat = form == 0 ? 2 : 3;
        laidOut.advances = form == 3 ? 60 : 0;
        auto font = opened(ttfwriter::write(laidOut));
        CHECK(font->problems().empty());
        CHECK_EQ(font->glyphCount(), static_cast<int>(design.glyphs.size()));
        CHECK_EQ(font->unitsPerEm(), 1000);
        CHECK_EQ(font->ascent(), 900);
        for (int g = 0; g < font->glyphCount(); ++g) {
            TrueType::Glyph glyph;
            std::string why;
            CHECK(font->glyph(g, glyph, &why));
            CHECK_EQ(why, std::string());
            const auto placed = ttfwriter::placed(design, g);
            size_t points = 0;
            for (const auto& contour : placed) points += contour.size();
            CHECK_EQ(glyph.contours, static_cast<int>(placed.size()));
            CHECK_EQ(glyph.points, static_cast<int>(points));
            // Each point of the design is a point of the outline.
            size_t found = 0;
            for (const auto& contour : placed) {
                for (const ttfwriter::PlacedPoint& p : contour) {
                    for (const Point& q : glyph.outline.points) {
                        if (std::fabs(q.x - p.x) < 1e-9 && std::fabs(q.y - p.y) < 1e-9) {
                            ++found;
                            break;
                        }
                    }
                }
            }
            CHECK_EQ(found, points);
            if (form != 3 || g < 60) CHECK_EQ(font->advance(g), design.glyphs[static_cast<size_t>(g)].advance);
            if (form == 0) CHECK_EQ(std::string(font->glyphName(g)), design.glyphs[static_cast<size_t>(g)].name);
        }
        CHECK_EQ(font->glyphFor(3, 1, 'A'), samplefont::glyphOf(design, U'A'));
        CHECK_EQ(font->glyphFor(3, 1, 0xE5), samplefont::glyphOf(design, 0xE5));
        CHECK_EQ(font->glyphFor(1, 0, 0x8C), samplefont::glyphOf(design, 0xE5));   // aring in Mac OS Roman
        CHECK(samplefont::glyphOf(design, 0xE5) != 0);
    }
}

TEST(truetype_survives_fonts_cut_short_and_damaged) {
    ttfwriter::Font design = samplefont::make();
    design.codeMaps.push_back(design.codeMaps[1]);
    design.codeMaps.back().format = 12;
    design.codeMaps.back().encoding = 10;
    design.codeMaps.push_back(design.codeMaps[0]);
    design.codeMaps.back().format = 6;
    design.codeMaps.back().platform = 3;
    design.codeMaps.back().encoding = 0;
    const std::string good = ttfwriter::write(design);
    CHECK(exercise(good) > 90);

    // Cut at every length.
    int readable = 0;
    for (size_t length = 0; length < good.size(); ++length) readable += exercise(good.substr(0, length)) >= 0;
    CHECK(readable > 0);

    // Bytes changed at random: anywhere, then in the tables that say where
    // things are, where a change does the most.
    Random random{4242};
    int opened = 0, drew = 0;
    const int rounds = 6000;
    for (int round = 0; round < rounds; ++round) {
        std::string data = good;
        const size_t edits = 1 + random.below(4);
        for (size_t e = 0; e < edits; ++e) {
            size_t at = random.below(data.size());
            if (round % 3 == 1) {
                size_t offset = 0, length = 0;
                const char* const tags[] = {"loca", "maxp", "head", "cmap", "post", "hhea", "glyf"};
                ttfwriter::findTable(good, tags[random.below(7)], offset, length);
                at = offset + random.below(std::min<size_t>(length, 300));
            } else if (round % 3 == 2) {
                at = random.below(12 + 16 * 9);   // the list of tables
            }
            switch (random.below(4)) {
                case 0:
                    data[at] = static_cast<char>(random.next());
                    break;
                case 1:
                    data[at] = static_cast<char>(0xFF);
                    break;
                case 2:
                    data[at] = static_cast<char>(data[at] ^ (1 << random.below(8)));
                    break;
                case 3: {
                    const std::string piece = data.substr(random.below(data.size()), random.below(24));
                    data.replace(at, std::min(piece.size(), data.size() - at), piece, 0, data.size() - at);
                    break;
                }
            }
        }
        const int outlines = exercise(data);
        opened += outlines >= 0;
        drew += outlines > 0;
    }
    CHECK(opened > rounds / 3);
    CHECK(drew > rounds / 3);
}

// ---- Font programs embedded in a PDF file ----

namespace {

using pdf::Document;
using pdf::Font;
using pdf::PageContent;

// A simple TrueType font /F1 of a one-page file, with its program.
struct Embedded {
    std::string entries = "/Encoding /WinAnsiEncoding";   // of the font dictionary
    int flags = 32;                                        // of the descriptor: 32 not symbolic, 4 symbolic
    std::string program;                                   // the bytes of the font file
    bool flate = false;
    std::string fileKey = "FontFile2", fileEntries;
};

std::string embeddedPdf(const Embedded& e, const std::string& content = "BT /F1 12 Tf 72 700 Td (A) Tj ET") {
    pdfwriter::Writer w;
    w.flate = e.flate;
    const std::string file = w.addStream("/Length1 " + std::to_string(e.program.size()) + " " + e.fileEntries, e.program);
    const std::string descriptor = w.addObject("<< /Type /FontDescriptor /FontName /Test /Flags " + std::to_string(e.flags) +
                                               " /FontBBox [0 -200 1000 900] /ItalicAngle 0 /Ascent 900 /Descent -200 "
                                               "/CapHeight 700 /StemV 80 /" + e.fileKey + " " + file + " >>");
    std::string widths;
    for (int i = 0; i < 256; ++i) widths += "500 ";
    w.addFont("/Subtype /TrueType /BaseFont /Test " + e.entries + " /FirstChar 0 /LastChar 255 /Widths [" + widths +
              "] /FontDescriptor " + descriptor);
    w.addPage().raw(content);
    return w.build();
}

std::shared_ptr<const Font> embeddedFont(const Embedded& e) {
    auto doc = Document::fromBytes(embeddedPdf(e));
    PageContent c = pdf::interpretPage(*doc, 0);
    CHECK(c.error.empty());
    CHECK_EQ(c.glyphs, size_t(1));
    return c.fonts.at("F1");
}

// The sample font with only the code maps given: 'm' Macintosh, 'u'
// Unicode, 's' a symbol map with the Unicode map's codes moved to U+F000.
ttfwriter::Font sampleWith(const std::string& maps, int postFormat = 3) {
    ttfwriter::Font design = samplefont::make();
    const ttfwriter::CodeMap mac = design.codeMaps[0], unicode = design.codeMaps[1];
    design.codeMaps.clear();
    for (char kind : maps) {
        if (kind == 'm') design.codeMaps.push_back(mac);
        if (kind == 'u') design.codeMaps.push_back(unicode);
        if (kind == 's') {
            ttfwriter::CodeMap symbol;
            symbol.platform = 3;
            symbol.encoding = 0;
            for (const auto& [code, glyph] : unicode.glyphs) {
                if (code < 256) symbol.glyphs[0xF000 + code] = glyph;
            }
            design.codeMaps.push_back(symbol);
        }
    }
    design.postFormat = postFormat;
    return design;
}

int sampleGlyph(char32_t character) {
    static const ttfwriter::Font design = samplefont::make();
    return samplefont::glyphOf(design, character);
}

// The number of the object whose dictionary has the given text in it.
int objectWith(const std::string& pdf, const std::string& text) {
    const size_t at = pdf.find(text);
    if (at == std::string::npos) return 0;
    const size_t obj = pdf.rfind(" 0 obj", at);
    size_t start = obj;
    while (start > 0 && pdf[start - 1] >= '0' && pdf[start - 1] <= '9') --start;
    return std::atoi(pdf.substr(start, obj - start).c_str());
}

struct TempFile {
    std::string path;
    TempFile(const std::string& name, const std::string& data) : path(tempPath(name)) {
        std::ofstream(path, std::ios::binary) << data;
    }
    ~TempFile() { std::remove(path.c_str()); }
};

struct ScriptResult {
    bool ok;
    std::string out, error;
};

ScriptResult script(const std::string& commands) {
    Session session;
    session.useWindow = false;
    std::ostringstream out;
    ScriptResult result;
    result.ok = runScript(session, commands, out, &result.error);
    result.out = out.str();
    return result;
}

}  // namespace

TEST(embedded_truetype_goes_by_glyph_names_when_the_font_names_an_encoding) {
    // Not symbolic, WinAnsiEncoding: the name of a code's glyph, as a
    // character in the program's Unicode map.
    Embedded e;
    e.program = ttfwriter::write(samplefont::make());
    auto font = embeddedFont(e);
    CHECK(font->program != nullptr);
    CHECK(font->embedded && font->supported);
    CHECK(font->programTrouble.empty());
    CHECK_EQ(font->program->glyphCount(), 101);
    CHECK_EQ(static_cast<int>(font->glyph['A']), sampleGlyph(U'A'));
    CHECK_EQ(static_cast<int>(font->glyph['z']), sampleGlyph(U'z'));
    CHECK_EQ(static_cast<int>(font->glyph[0xC1]), sampleGlyph(0xC1));   // Aacute
    CHECK_EQ(static_cast<int>(font->glyph[0xE5]), sampleGlyph(0xE5));   // aring
    CHECK_EQ(static_cast<int>(font->glyph[' ']), 3);
    CHECK_EQ(static_cast<int>(font->glyph[0x80]), 0);                   // Euro: the font has none
    CHECK_EQ(static_cast<int>(font->glyph[7]), 0);                      // no glyph name for the code
    CHECK(sampleGlyph(U'A') > 3 && sampleGlyph(0xC1) > 3 && sampleGlyph(0xE5) > 3);
    CHECK_EQ(font->glyphOf('A'), sampleGlyph(U'A'));
    CHECK(contains(font->glyphSource, "the names of the encoding, by the program's Unicode code map"));
    CHECK(contains(font->describe(), "embedded TrueType program read (101 glyphs), drawn from the program"));
    // What is drawn and extracted is as before: the program is not drawn from yet.
    CHECK_EQ(font->unicode['A'], U'A');

    // MacRomanEncoding and a program with a Macintosh map only: the name's
    // code in Mac OS Roman. Aacute is 0xE7 there.
    e.entries = "/Encoding /MacRomanEncoding";
    e.program = ttfwriter::write(sampleWith("m"));
    font = embeddedFont(e);
    CHECK_EQ(static_cast<int>(font->glyph['A']), sampleGlyph(U'A'));
    CHECK_EQ(static_cast<int>(font->glyph[0xE7]), sampleGlyph(0xC1));
    CHECK_EQ(static_cast<int>(font->glyph[0xC1]), sampleGlyph(0xA1));   // exclamdown
    CHECK(contains(font->glyphSource, "by the program's Macintosh code map"));
    // The same program under WinAnsiEncoding: other codes, the same glyphs.
    e.entries = "/Encoding /WinAnsiEncoding";
    font = embeddedFont(e);
    CHECK_EQ(static_cast<int>(font->glyph[0xC1]), sampleGlyph(0xC1));
    CHECK_EQ(static_cast<int>(font->glyph[0xA1]), sampleGlyph(0xA1));

    // /Differences and a program with no code map: the names themselves,
    // in the post table. "increment" finds the glyph another name of the
    // same character has.
    ttfwriter::Font named = sampleWith("", 2);
    named.glyphs[static_cast<size_t>(sampleGlyph(U'Q'))].name = "Delta";
    e.entries = "/Encoding << /Type /Encoding /Differences [1 /A /Aacute /increment /nosuchglyph 200 /semicolon] >>";
    e.program = ttfwriter::write(named);
    font = embeddedFont(e);
    CHECK_EQ(static_cast<int>(font->glyph[1]), sampleGlyph(U'A'));
    CHECK_EQ(static_cast<int>(font->glyph[2]), sampleGlyph(0xC1));
    CHECK_EQ(static_cast<int>(font->glyph[3]), sampleGlyph(U'Q'));
    CHECK_EQ(static_cast<int>(font->glyph[4]), 0);
    CHECK_EQ(static_cast<int>(font->glyph[200]), sampleGlyph(U';'));
    CHECK(contains(font->glyphSource, "by the program's glyph names"));

    // An encoding is named, but the program has only a symbol map: the codes.
    e.entries = "/Encoding /WinAnsiEncoding";
    e.program = ttfwriter::write(sampleWith("s"));
    font = embeddedFont(e);
    CHECK_EQ(static_cast<int>(font->glyph['A']), sampleGlyph(U'A'));
    CHECK(contains(font->glyphSource, "the codes, by the program's symbol code map (it has no other)"));

    // Nothing to go by at all: no glyphs, and the font says so.
    e.program = ttfwriter::write(sampleWith(""));
    font = embeddedFont(e);
    CHECK(font->program != nullptr);
    CHECK_EQ(static_cast<int>(font->glyph['A']), 0);
    CHECK_EQ(font->glyphOf('A'), 0);
    CHECK(contains(font->glyphSource, "nothing: the program has no code map and no glyph names"));
}

TEST(embedded_truetype_goes_by_codes_when_the_font_is_symbolic) {
    // Symbolic, no encoding: the code itself in the symbol map, where it
    // is as it is or moved up to U+F000, U+F100 or U+F200.
    ttfwriter::Font design = sampleWith("");
    ttfwriter::CodeMap symbol;
    symbol.platform = 3;
    symbol.encoding = 0;
    symbol.glyphs = {{0x21, sampleGlyph(U'C')}, {0xF022, sampleGlyph(U'A')}, {0xF023, sampleGlyph(U'B')},
                     {0xF124, sampleGlyph(U'D')}, {0xF225, sampleGlyph(U'E')}};
    design.codeMaps = {symbol};
    Embedded e;
    e.entries = "";
    e.flags = 4;
    e.program = ttfwriter::write(design);
    auto font = embeddedFont(e);
    CHECK_EQ(static_cast<int>(font->glyph[0x21]), sampleGlyph(U'C'));
    CHECK_EQ(static_cast<int>(font->glyph[0x22]), sampleGlyph(U'A'));
    CHECK_EQ(static_cast<int>(font->glyph[0x23]), sampleGlyph(U'B'));
    CHECK_EQ(static_cast<int>(font->glyph[0x24]), sampleGlyph(U'D'));
    CHECK_EQ(static_cast<int>(font->glyph[0x25]), sampleGlyph(U'E'));
    CHECK_EQ(static_cast<int>(font->glyph[0x41]), 0);
    CHECK(contains(font->glyphSource, "the codes, by the program's symbol code map"));

    // Not symbolic, but no encoding either: the same rule.
    e.flags = 32;
    font = embeddedFont(e);
    CHECK_EQ(static_cast<int>(font->glyph[0x22]), sampleGlyph(U'A'));

    // A Macintosh map only: the code itself in that.
    e.flags = 4;
    e.program = ttfwriter::write(sampleWith("m"));
    font = embeddedFont(e);
    CHECK_EQ(static_cast<int>(font->glyph['A']), sampleGlyph(U'A'));
    CHECK_EQ(static_cast<int>(font->glyph[0xE7]), sampleGlyph(0xC1));   // Aacute's code in Mac OS Roman
    CHECK_EQ(static_cast<int>(font->glyph[0xC1]), sampleGlyph(0xA1));
    CHECK(contains(font->glyphSource, "the codes, by the program's Macintosh code map"));
    // The symbol map comes first where a program has both.
    e.program = ttfwriter::write(sampleWith("ms"));
    font = embeddedFont(e);
    CHECK_EQ(static_cast<int>(font->glyph[0xC1]), sampleGlyph(0xC1));
    CHECK_EQ(static_cast<int>(font->glyph[0xE7]), sampleGlyph(0xC1));   // not in the symbol map, so the other one

    // Flagged symbolic, as many files flag every font, but with glyph
    // names and a Unicode map: the names are used where the codes find nothing.
    e.entries = "/Encoding << /Type /Encoding /Differences [1 /A /Aacute] >>";
    e.program = ttfwriter::write(sampleWith("u"));
    font = embeddedFont(e);
    CHECK_EQ(static_cast<int>(font->glyph[1]), sampleGlyph(U'A'));
    CHECK_EQ(static_cast<int>(font->glyph[2]), sampleGlyph(0xC1));

    // Symbolic, no encoding, and a Unicode map is all there is: the code
    // is taken as the character.
    e.entries = "";
    font = embeddedFont(e);
    CHECK_EQ(static_cast<int>(font->glyph['A']), sampleGlyph(U'A'));
    CHECK_EQ(static_cast<int>(font->glyph[0xE5]), sampleGlyph(0xE5));
    CHECK(contains(font->glyphSource, "the codes, by the program's Unicode code map (it has no other)"));
}

TEST(embedded_truetype_in_a_composite_font_goes_by_cid) {
    const std::string program = ttfwriter::write(sampleWith(""));
    for (int mapped = 0; mapped < 3; ++mapped) {
        pdfwriter::Writer w;
        w.flate = mapped == 2;
        pdfwriter::CompositeFont parts;
        parts.baseFont = "ABCDEF+Sample";
        parts.descriptorEntries = "/FontFile2 " + w.addFontFile(program);
        parts.cidEntries = "/DW 600";
        // CID 5 is glyph 30, CID 6 has none, CID 7 a glyph the font does
        // not have, CID 8 glyph 258; and a last byte that is half an entry.
        const std::string map = std::string(10, '\0') + bytes({0, 30, 0, 0, 0x12, 0x34, 0x01, 0x02, 0x00});
        if (mapped) parts.cidEntries += " /CIDToGIDMap " + w.addStream("", mapped == 2 ? map + std::string(3000, '\0') : map);
        w.addFont(parts);
        w.addPage().raw("BT /F1 12 Tf 72 700 Td <0005> Tj ET");
        std::string bytesOf = w.build();
        // The map of the compressed file is damaged from its middle on.
        if (mapped == 2) bytesOf = pdfwriter::corruptStream(bytesOf, objectWith(bytesOf, "/Length1") + 1);
        auto doc = Document::fromBytes(bytesOf);
        PageContent c = pdf::interpretPage(*doc, 0);
        auto font = c.fonts.at("F1");
        CHECK(font->program != nullptr);
        CHECK(font->composite);
        if (mapped == 0) {
            CHECK(font->cidIsGlyph);
            CHECK_EQ(font->glyphOf(5), 5);
            CHECK_EQ(font->glyphOf(100), 100);
            CHECK_EQ(font->glyphOf(101), 0);      // the font has 101 glyphs
            CHECK_EQ(font->glyphOf(70000), 0);
            CHECK(font->programTrouble.empty());
            CHECK(contains(font->glyphSource, "the CIDs, which are the program's glyph numbers"));
        } else if (mapped == 1) {
            CHECK(!font->cidIsGlyph);
            CHECK_EQ(font->glyphOf(5), 30);
            CHECK_EQ(font->glyphOf(4), 0);
            CHECK_EQ(font->glyphOf(6), 0);
            CHECK_EQ(font->glyphOf(7), 0);
            CHECK_EQ(font->glyphOf(9), 0);
            CHECK_EQ(font->glyphOf(70000), 0);
            CHECK_EQ(static_cast<int>(font->cidToGlyph[8]), 258);
            CHECK(contains(font->glyphSource, "by the /CIDToGIDMap of the file (9 CIDs)"));
            CHECK(font->programTrouble.empty());
        } else {
            // What unpacked of the map before the damage is used, and the
            // CIDs after it have no glyph.
            CHECK(!font->cidIsGlyph);
            CHECK(font->cidToGlyph.size() < 1500);
            CHECK_EQ(font->glyphOf(1400), 0);
            CHECK(!font->programTrouble.empty());
            CHECK(contains(font->programTrouble.front(), "its /CIDToGIDMap is damaged (its compressed data is damaged"));
        }
    }
}

TEST(embedded_truetype_says_what_is_wrong_with_a_program) {
    // Not a font at all.
    Embedded e;
    e.program = "This is not a font, whatever the dictionary says about it.";
    auto font = embeddedFont(e);
    CHECK(font->program == nullptr);
    CHECK(font->embedded && font->supported);
    CHECK_EQ(font->glyphOf('A'), 0);
    CHECK(contains(font->describe(), "embedded program cannot be read (it does not start as a TrueType font does), drawn with"));

    // The end of the program is missing: what is before it is read.
    const std::string whole = ttfwriter::write(samplefont::make());
    e.program = whole.substr(0, whole.size() - 100);
    font = embeddedFont(e);
    CHECK(font->program != nullptr);
    CHECK_EQ(static_cast<int>(font->glyph['A']), sampleGlyph(U'A'));
    CHECK(contains(font->describe(), "embedded TrueType program read in part (101 glyphs; its table 'post' is cut short: "));

    // A compressed program whose data is damaged half way: the tables that
    // unpacked are read, and the font says both what happened and what it cost.
    e.program = whole;
    e.flate = true;
    std::string damaged = embeddedPdf(e);
    damaged = pdfwriter::corruptStream(damaged, objectWith(damaged, "/Length1"));
    PageContent c = pdf::interpretPage(*Document::fromBytes(damaged), 0);
    font = c.fonts.at("F1");
    CHECK(c.error.empty());
    CHECK_EQ(c.glyphs, size_t(1));   // the page reads whatever became of the program
    CHECK(!font->programTrouble.empty());
    CHECK(contains(font->programTrouble.front(), "its compressed data is damaged"));
    CHECK(contains(font->describe(), "its compressed data is damaged"));
    e.flate = false;

    // An OpenType file with TrueType outlines, as /FontFile3.
    e.fileKey = "FontFile3";
    e.fileEntries = "/Subtype /OpenType";
    font = embeddedFont(e);
    CHECK(font->program != nullptr);
    CHECK_EQ(static_cast<int>(font->glyph['A']), sampleGlyph(U'A'));
    // The other kinds of program are not read yet, and are not mistaken for TrueType.
    e.fileEntries = "/Subtype /Type1C";
    font = embeddedFont(e);
    CHECK(font->program == nullptr);
    CHECK(contains(font->describe(), "embedded program not read yet"));
    e.fileKey = "FontFile";
    e.fileEntries = "";
    font = embeddedFont(e);
    CHECK(font->program == nullptr);
    CHECK(contains(font->describe(), "embedded program not read yet"));
}

TEST(script_prints_a_font_program_and_its_outlines) {
    using ttfwriter::Contour;
    ttfwriter::Font design = designOf({
        shape("A", {Contour{{0, 0}, {200, 400}, {400, 0}}, Contour{{150, 100}, {250, 100}, {200, 200, false}}}, 450),
        shape("space", {}, 250),
        madeOf("Aacute", {part(1), part(1, 300, 500)}),
    });
    design.glyphs[3].components[1].transform = ttfwriter::Component::Transform::Scale;
    design.glyphs[3].components[1].xx = 0.25;
    ttfwriter::CodeMap map;
    map.glyphs = {{'A', 1}, {' ', 2}, {0xC1, 3}};
    design.codeMaps = {map};
    Embedded e;
    e.program = ttfwriter::write(design);
    TempFile file("truetype-script.pdf", embeddedPdf(e));

    ScriptResult r = script("open " + file.path + "; font F1");
    CHECK(r.ok);
    CHECK(contains(r.out, "font /F1  Test, TrueType, WinAnsiEncoding, widths from the file, embedded TrueType program read (4 glyphs)"));
    CHECK(contains(r.out, "  program    TrueType, " + std::to_string(e.program.size()) + " bytes, 4 glyphs, 1000 units to the em\n"));
    CHECK(contains(r.out, "  box        0 0 400 600, ascent 800, descent -200\n"));
    CHECK(contains(r.out, "'glyf' "));
    CHECK(contains(r.out, "  code maps  Windows Unicode (platform 3, encoding 1), format 4\n"));
    CHECK(contains(r.out, "  names      4 glyphs have a name\n"));
    CHECK(contains(r.out, "  problems   none\n"));
    CHECK(contains(r.out, "  glyphs by  the names of the encoding, by the program's Unicode code map\n"));
    CHECK(contains(r.out, "  codes      4 codes have a glyph\n"));   // the space twice: 32 and 160
    CHECK(contains(r.out, "      32      2      250  space\n"));
    CHECK(contains(r.out, "      65      1      450  A\n"));
    CHECK(contains(r.out, "     193      3      500  Aacute\n"));

    r = script("open " + file.path + "; outlines /F1");
    CHECK(r.ok);
    CHECK_EQ(r.out, std::string("glyph 0 \".notdef\": advance 500, 1 contour, 4 points, box 0 0 100 100\n"
                                "  M 0 0 L 0 100 L 100 100 L 100 0 Z\n"
                                "glyph 1 \"A\": advance 450, 2 contours, 6 points, box 0 0 400 400\n"
                                "  M 0 0 L 200 400 L 400 0 Z\n"
                                "  M 150 100 L 250 100 Q 200 200 150 100 Z\n"
                                "glyph 2 \"space\": advance 250, no outline\n"
                                "glyph 3 \"Aacute\": advance 500, 4 contours, 12 points, made of glyphs 1, 1, box 0 0 400 600\n"
                                "  M 0 0 L 200 400 L 400 0 Z\n"
                                "  M 150 100 L 250 100 Q 200 200 150 100 Z\n"
                                "  M 300 500 L 350 600 L 400 500 Z\n"
                                "  M 337.5 525 L 362.5 525 Q 350 550 337.5 525 Z\n"
                                "4 glyphs, 0 of them cannot be read\n"));
    r = script("open " + file.path + "; outlines F1 2; outlines F1 1");
    CHECK(r.ok);
    CHECK_EQ(r.out, std::string("glyph 2 \"space\": advance 250, no outline\n"
                                "glyph 1 \"A\": advance 450, 2 contours, 6 points, box 0 0 400 400\n"
                                "  M 0 0 L 200 400 L 400 0 Z\n"
                                "  M 150 100 L 250 100 Q 200 200 150 100 Z\n"));

    // What cannot be printed ends the script with the reason.
    r = script("open " + file.path + "; outlines F1 4");
    CHECK(!r.ok);
    CHECK_EQ(r.error, std::string("outlines: the program of font /F1 has no glyph 4; it has 4"));
    r = script("open " + file.path + "; font F7");
    CHECK(!r.ok);
    CHECK_EQ(r.error, std::string("font: page 1 uses no font /F7 (it uses /F1)"));
    CHECK(!script("open " + file.path + "; font").ok);
    CHECK(!script("open " + file.path + "; outlines F1 x").ok);

    // A font with no program, and one whose program cannot be read.
    TempFile plain("truetype-script-plain.pdf", onePagePdf("BT /F1 12 Tf 72 700 Td (A) Tj ET"));
    r = script("open " + plain.path + "; outlines F1");
    CHECK(!r.ok);
    CHECK_EQ(r.error, std::string("outlines: font /F1 has no font program that can be read: the file does not embed one"));
    Embedded bad;
    bad.program = "no font";
    TempFile unreadable("truetype-script-bad.pdf", embeddedPdf(bad));
    r = script("open " + unreadable.path + "; font F1");
    CHECK(!r.ok);
    CHECK_EQ(r.error, std::string("font: font /F1 has no font program that can be read: it is too short to be a font (7 bytes)"));

    // A glyph whose data is damaged: the list says so and goes on; asked
    // for by itself, the glyph ends the script.
    std::string cut = e.program;
    size_t offset = 0, length = 0;
    CHECK(ttfwriter::findTable(cut, "loca", offset, length));
    cut[offset + 5] = static_cast<char>(cut[offset + 5] - 4);   // glyph 2 now starts inside glyph 1
    Embedded damaged;
    damaged.program = cut;
    TempFile third("truetype-script-damaged.pdf", embeddedPdf(damaged));
    r = script("open " + third.path + "; outlines F1");
    CHECK(r.ok);
    CHECK(contains(r.out, "glyph 1 \"A\": cannot be read: its data is cut short\n"));
    CHECK(contains(r.out, "glyph 0 \".notdef\": advance 500, 1 contour, 4 points"));
    CHECK(contains(r.out, "glyph 3 \"Aacute\": cannot be read: its part, glyph 1, cannot be read: its data is cut short\n"));
    CHECK(contains(r.out, "4 glyphs, 3 of them cannot be read\n"));   // the space has the end of the A for its data
    r = script("open " + third.path + "; outlines F1 1");
    CHECK(!r.ok);
    CHECK_EQ(r.error, std::string("outlines: glyph 1 cannot be read: its data is cut short"));
    CHECK(contains(r.out, "glyph 1 \"A\": cannot be read: its data is cut short\n"));
}

TEST(robust_against_damaged_embedded_fonts) {
    // A page set in embedded fonts of both kinds, plain and compressed,
    // with bytes changed at random and cut at every few bytes: reading the
    // page and every outline of every program, and drawing the page, may
    // only finish.
    for (int packed = 0; packed < 2; ++packed) {
        pdfwriter::Writer w;
        w.flate = packed == 1;
        const std::string program = ttfwriter::write(samplefont::make());
        const std::string descriptor = w.addObject("<< /Type /FontDescriptor /FontName /Test /Flags 32 /FontBBox [0 -200 1000 900] "
                                                   "/ItalicAngle 0 /Ascent 900 /Descent -200 /CapHeight 700 /StemV 80 /FontFile2 " +
                                                   w.addFontFile(program) + " >>");
        const std::string simple = w.addFont("/Subtype /TrueType /BaseFont /Test /Encoding /WinAnsiEncoding /FontDescriptor " + descriptor);
        pdfwriter::CompositeFont parts;
        parts.baseFont = "ABCDEF+Sample";
        parts.descriptorEntries = "/FontFile2 " + w.addFontFile(ttfwriter::write(sampleWith("")));
        parts.cidEntries = "/DW 600 /CIDToGIDMap " + w.addStream("", std::string(60, '\x01'));
        const std::string composite = w.addFont(parts);
        w.addPage().raw("BT /" + simple + " 12 Tf 72 700 Td (Sphinx of black quartz) Tj /" + composite + " 12 Tf <00050006> Tj ET");
        const std::string good = w.build();

        auto exercisePdf = [](const std::string& data) {
            int outlines = 0;
            try {
                auto doc = Document::fromBytes(data);
                for (int i = 0; i < doc->pageCount() && i < 4; ++i) {
                    PageContent c = pdf::interpretPage(*doc, i);
                    int w, h;
                    const Matrix m = pageToDevice(doc->page(i), 0.2, &w, &h);
                    if (w <= 400 && h <= 400) {
                        Pixmap picture(w, h, 0xFFFFFFFF);
                        GlyphCache cache;
                        drawDisplayList(c.list, m, picture, cache);
                    }
                    for (const auto& [name, font] : c.fonts) {
                        if (!font) continue;
                        font->describe();
                        for (uint32_t cid : {0u, 5u, 65u, 300u, 65535u}) font->glyphOf(cid);
                        if (!font->program) continue;
                        for (int g = 0; g < font->program->glyphCount() && g < 400; ++g) {
                            TrueType::Glyph glyph;
                            outlines += font->program->glyph(g, glyph);
                        }
                    }
                }
            } catch (const pdf::PdfError&) {
                return -1;
            }
            return outlines;
        };
        CHECK_EQ(exercisePdf(good), 202);
        Random random{31337 + static_cast<uint64_t>(packed)};
        int opened = 0;
        const int rounds = 1500;
        for (int round = 0; round < rounds; ++round) {
            std::string data = good;
            const size_t edits = 1 + random.below(3);
            for (size_t i = 0; i < edits; ++i) {
                const size_t at = random.below(data.size());
                if (round % 5 == 0) data.resize(at);
                else data[at] = static_cast<char>(random.next());
                if (data.empty()) break;
            }
            opened += exercisePdf(data) >= 0;
        }
        CHECK(opened > rounds / 2);
        for (size_t length = 0; length < good.size(); length += 37) exercisePdf(good.substr(0, length));
    }
}
