#include "font/builtin.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <vector>

#include "render/raster.h"

namespace minipdf::font {

namespace {

// Glyph shapes. Units are thousandths of an em with the baseline at y = 0 and
// y up. The numbers are centre lines for a pen of radius 38, so a line at
// y = 38 sits on the baseline and one at y = 680 reaches the cap height.
//
//   M x y                  start a line
//   L x y                  straight piece
//   A cx cy rx ry a0 a1    arc of an ellipse from angle a0 to a1 (degrees,
//                          counter-clockwise positive), joined to the line so far
//   C x1 y1 x2 y2 x y      cubic curve
//   E cx cy rx ry          a whole ellipse
//
// `advance` is the width the shape is designed for (Helvetica's).
struct GlyphDef {
    char32_t code;
    int advance;
    const char* path;
};

const GlyphDef kGlyphs[] = {
    {' ', 278, ""},
    {'!', 278, "M 139 680 L 139 230 E 139 48 10 10"},
    {'"', 355, "M 115 680 L 115 480 M 240 680 L 240 480"},
    {'#', 556, "M 215 680 L 150 38 M 420 680 L 355 38 M 60 470 L 520 470 M 40 250 L 500 250"},
    {'$', 556, "A 278 505 185 145 30 270 A 278 214 200 146 90 -150 M 278 760 L 278 -50"},
    {'%', 889, "E 210 520 130 160 E 680 198 130 160 M 660 700 L 230 20"},
    {'&', 667, "M 620 38 L 192 522 A 300 565 115 125 200 -30 L 125 311 A 290 200 215 172 140 365 L 580 330"},
    {'\'', 191, "M 96 680 L 96 480"},
    {'(', 333, "A 887 255 777 777 145 215"},
    {')', 333, "A -554 255 777 777 35 -35"},
    {'*', 389, "M 195 680 L 195 440 M 90 620 L 300 500 M 300 620 L 90 500"},
    {'+', 584, "M 292 60 L 292 470 M 85 265 L 499 265"},
    {',', 278, "M 150 60 L 100 -100"},
    {'-', 333, "M 65 270 L 268 270"},
    {'.', 278, "E 139 48 10 10"},
    {'/', 278, "M 20 -10 L 258 700"},
    {'0', 556, "E 278 359 190 331"},
    {'1', 556, "M 150 550 L 310 680 L 310 38"},
    {'2', 556, "A 278 490 190 200 160 -48 L 85 38 L 480 38"},
    {'3', 556, "A 270 525 170 165 150 -90 A 270 194 195 166 90 -150"},
    {'4', 556, "M 400 38 L 400 680 L 60 220 L 510 220"},
    {'5', 556, "M 470 680 L 150 680 L 113 376 A 270 240 205 212 140 -150"},
    {'6', 556, "M 430 660 C 250 700 95 520 95 235 E 285 235 190 207"},
    {'7', 556, "M 70 680 L 490 680 L 220 38"},
    {'8', 556, "E 278 525 160 165 E 278 194 195 166"},
    {'9', 556, "M 126 58 C 306 18 461 198 461 483 E 271 483 190 207"},
    {':', 278, "E 139 48 10 10 E 139 440 10 10"},
    {';', 278, "E 139 440 10 10 M 150 60 L 100 -100"},
    {'<', 584, "M 500 480 L 80 265 L 500 50"},
    {'=', 584, "M 80 360 L 504 360 M 80 170 L 504 170"},
    {'>', 584, "M 84 480 L 504 265 L 84 50"},
    {'?', 556, "A 278 505 180 185 170 -45 C 345 312 278 300 278 215 E 278 48 10 10"},
    {'@', 1015, "E 490 290 140 160 M 630 450 L 630 230 A 778 230 148 110 180 360 A 507 290 420 400 -8 300"},
    {'A', 667, "M 52 38 L 333 680 L 615 38 M 140 240 L 526 240"},
    {'B', 667, "M 117 38 L 117 680 A 400 525 155 155 90 -90 L 117 370 M 400 370 A 410 204 185 166 90 -90 L 117 38"},
    {'C', 722, "A 375 359 292 331 42 318"},
    {'D', 722, "M 124 38 L 124 680 A 330 359 300 321 90 -90 L 124 38"},
    {'E', 667, "M 585 680 L 124 680 L 124 38 L 595 38 M 124 370 L 550 370"},
    {'F', 611, "M 560 680 L 124 680 L 124 38 M 124 360 L 510 360"},
    {'G', 778, "A 395 359 310 331 42 360 L 430 359"},
    {'H', 722, "M 119 38 L 119 680 M 603 38 L 603 680 M 119 370 L 603 370"},
    {'I', 278, "M 139 38 L 139 680"},
    {'J', 500, "M 385 680 L 385 200 A 215 200 170 172 0 -160"},
    {'K', 667, "M 119 38 L 119 680 M 600 680 L 119 290 M 280 420 L 620 38"},
    {'L', 556, "M 124 680 L 124 38 L 520 38"},
    {'M', 833, "M 119 38 L 119 680 L 416 38 L 714 680 L 714 38"},
    {'N', 722, "M 119 38 L 119 680 L 603 38 L 603 680"},
    {'O', 778, "E 389 359 312 331"},
    {'P', 667, "M 124 38 L 124 680 A 395 505 190 175 90 -90 L 124 330"},
    {'Q', 778, "E 389 359 312 331 M 470 180 L 700 10"},
    {'R', 722, "M 124 38 L 124 680 A 420 512 190 168 90 -90 L 124 344 M 430 344 L 640 38"},
    {'S', 667, "A 333 520 230 170 30 270 A 333 189 250 161 90 -150"},
    {'T', 611, "M 40 680 L 571 680 M 305 680 L 305 38"},
    {'U', 722, "M 119 680 L 119 280 A 361 280 242 252 180 360 L 603 680"},
    {'V', 667, "M 50 680 L 333 38 L 617 680"},
    {'W', 944, "M 45 680 L 250 38 L 472 680 L 694 38 L 899 680"},
    {'X', 667, "M 60 680 L 607 38 M 607 680 L 60 38"},
    {'Y', 667, "M 50 680 L 333 300 L 617 680 M 333 300 L 333 38"},
    {'Z', 611, "M 70 680 L 545 680 L 62 38 L 560 38"},
    {'[', 278, "M 230 700 L 110 700 L 110 -170 L 230 -170"},
    {'\\', 278, "M 20 700 L 258 -10"},
    {']', 278, "M 48 700 L 168 700 L 168 -170 L 48 -170"},
    {'^', 469, "M 50 380 L 234 680 L 419 380"},
    {'_', 556, "M 20 -100 L 536 -100"},
    {'`', 333, "M 80 720 L 220 600"},
    {'a', 556, "M 440 38 L 440 340 A 270 340 170 153 0 150 M 440 300 L 245 300 A 245 165 175 135 90 330 L 440 130"},
    {'b', 556, "M 103 680 L 103 38 E 290 262 187 231"},
    {'c', 500, "A 265 262 195 231 45 315"},
    {'d', 556, "M 453 680 L 453 38 E 266 262 187 231"},
    {'e', 556, "M 88 262 L 468 262 A 278 262 190 231 0 318"},
    {'f', 278, "M 125 38 L 125 570 A 225 570 100 110 180 90 M 30 485 L 240 485"},
    {'g', 556, "M 453 485 L 453 -10 A 266 -10 187 160 0 -150 E 266 262 187 231"},
    {'h', 556, "M 103 680 L 103 38 M 103 300 A 278 300 175 193 180 0 L 453 38"},
    {'i', 222, "M 111 38 L 111 485 E 111 650 10 10"},
    {'j', 222, "M 111 485 L 111 -60 A 1 -60 110 110 0 -80 E 111 650 10 10"},
    {'k', 500, "M 103 680 L 103 38 M 440 485 L 103 200 M 230 308 L 460 38"},
    {'l', 222, "M 111 680 L 111 38"},
    {'m', 833, "M 103 485 L 103 38 M 103 310 A 259.5 310 156.5 183 180 0 L 416 38 M 416 310 A 573 310 157 183 180 0 L 730 38"},
    {'n', 556, "M 103 485 L 103 38 M 103 300 A 278 300 175 193 180 0 L 453 38"},
    {'o', 556, "E 278 262 197 231"},
    {'p', 556, "M 103 485 L 103 -170 E 290 262 187 231"},
    {'q', 556, "M 453 485 L 453 -170 E 266 262 187 231"},
    {'r', 333, "M 103 485 L 103 38 M 103 300 A 253 300 150 185 180 75"},
    {'s', 500, "A 250 378 165 115 25 270 A 250 146.5 180 116.5 90 -155"},
    {'t', 278, "M 125 640 L 125 130 A 225 130 100 100 180 275 M 30 485 L 245 485"},
    {'u', 556, "M 103 485 L 103 222 A 278 222 175 192 180 360 M 453 485 L 453 38"},
    {'v', 500, "M 45 485 L 250 38 L 455 485"},
    {'w', 722, "M 40 485 L 195 38 L 361 485 L 527 38 L 682 485"},
    {'x', 500, "M 55 485 L 445 38 M 445 485 L 55 38"},
    {'y', 500, "M 45 485 L 250 38 M 455 485 L 155 -170"},
    {'z', 500, "M 60 485 L 440 485 L 55 38 L 450 38"},
    {'{', 334, "M 260 700 C 120 700 220 265 70 265 C 220 265 120 -170 260 -170"},
    {'|', 260, "M 130 720 L 130 -190"},
    {'}', 334, "M 74 700 C 214 700 114 265 264 265 C 114 265 214 -170 74 -170"},
    {'~', 584, "M 80 235 C 150 340 230 330 292 265 C 354 200 434 190 504 295"},
    {0x00B0, 400, "E 200 560 80 80"},                                            // degree
    {0x2013, 556, "M 40 270 L 516 270"},                                         // en dash
    {0x2014, 1000, "M 40 270 L 960 270"},                                        // em dash
    {0x2022, 350, "E 175 350 40 40"},                                            // bullet
    {0x2026, 1000, "E 167 48 10 10 E 500 48 10 10 E 833 48 10 10"},              // ellipsis
    {0xFB01, 500, "M 125 38 L 125 570 A 225 570 100 110 180 90 M 30 485 L 240 485 M 389 38 L 389 485 E 389 650 10 10"},  // fi
    {0xFB02, 500, "M 125 38 L 125 570 A 225 570 100 110 180 90 M 30 485 L 240 485 M 389 38 L 389 680"},                  // fl
};

// Characters drawn with another character's shape.
const struct { char32_t from, to; } kLookAlikes[] = {
    {0x00A0, ' '},  {0x00AD, '-'},  {0x2010, '-'},  {0x2011, '-'},  {0x2212, '-'},    {0x2018, '\''},
    {0x2019, '\''}, {0x201A, ','},  {0x201C, '"'},  {0x201D, '"'},  {0x201E, '"'},    {0x2044, '/'},
    {0x02C6, '^'},  {0x02DC, '~'},  {0x00B7, 0x2022}, {0x2219, 0x2022},
};

struct Op {
    char kind;
    double v[6];
};

struct Glyph {
    int advance = 0;
    std::vector<Op> ops;
};

int operandCount(char kind) {
    switch (kind) {
        case 'M': case 'L': return 2;
        case 'E': return 4;
        case 'A': case 'C': return 6;
        default: return 0;
    }
}

class GlyphTable {
public:
    GlyphTable() {
        for (const GlyphDef& def : kGlyphs) {
            Glyph g;
            g.advance = def.advance;
            const char* p = def.path;
            while (*p) {
                if (*p == ' ') {
                    ++p;
                    continue;
                }
                Op op{*p++, {}};
                for (int i = 0; i < operandCount(op.kind); ++i) {
                    char* end = nullptr;
                    op.v[i] = std::strtod(p, &end);
                    p = end;
                }
                g.ops.push_back(op);
            }
            glyphs_.emplace_back(def.code, std::move(g));
        }
        std::sort(glyphs_.begin(), glyphs_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    }

    const Glyph* find(char32_t code) const {
        for (const auto& alias : kLookAlikes) {
            if (alias.from == code) {
                code = alias.to;
                break;
            }
        }
        auto it = std::lower_bound(glyphs_.begin(), glyphs_.end(), code,
                                   [](const auto& entry, char32_t c) { return entry.first < c; });
        return it != glyphs_.end() && it->first == code ? &it->second : nullptr;
    }

private:
    std::vector<std::pair<char32_t, Glyph>> glyphs_;
};

const GlyphTable& table() {
    static const GlyphTable t;
    return t;
}

struct Polyline {
    std::vector<Point> points;
    bool closed = false;
};

const double kPi = 3.14159265358979323846;

double distance(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Adds a polygon so that every piece of a stroke winds the same way; pieces
// that wound in opposite directions would cancel where they overlap.
void addOriented(Rasterizer& r, Point* points, int n) {
    double area = 0;
    for (int i = 0; i < n; ++i) {
        const Point& a = points[i];
        const Point& b = points[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
    }
    if (area > 0) std::reverse(points, points + n);
    r.addPolygon(points, n);
}

void addDisc(Rasterizer& r, Point centre, double radius) {
    Point points[96];
    const int n = std::clamp(static_cast<int>(std::ceil(std::sqrt(radius) * 10)), 8, 96);
    for (int i = 0; i < n; ++i) {
        const double angle = 2 * kPi * i / n;
        points[i] = {centre.x + radius * std::cos(angle), centre.y + radius * std::sin(angle)};
    }
    addOriented(r, points, n);
}

// The outline of a round pen dragged along a line: a rectangle per piece, a
// disc at each end and sharp corner, and a small wedge on the outside of each
// gentle bend. The pieces overlap freely; the rasterizer fills their union.
void strokePolyline(Rasterizer& r, const Polyline& line, double radius) {
    std::vector<Point> q;
    q.reserve(line.points.size());
    for (const Point& p : line.points) {
        if (q.empty() || distance(q.back(), p) > 1e-4) q.push_back(p);
    }
    bool closed = line.closed;
    if (closed && q.size() > 1 && distance(q.front(), q.back()) <= 1e-4) q.pop_back();
    const int n = static_cast<int>(q.size());
    if (n == 0) return;
    if (n == 1) {
        addDisc(r, q[0], radius);
        return;
    }
    if (n < 3) closed = false;

    const int segments = closed ? n : n - 1;
    std::vector<Point> dir(static_cast<size_t>(segments));
    for (int i = 0; i < segments; ++i) {
        const Point a = q[i], b = q[(i + 1) % n];
        const double length = distance(a, b);
        dir[i] = {(b.x - a.x) / length, (b.y - a.y) / length};
        const Point normal{-dir[i].y * radius, dir[i].x * radius};
        Point quad[4] = {{a.x + normal.x, a.y + normal.y},
                         {b.x + normal.x, b.y + normal.y},
                         {b.x - normal.x, b.y - normal.y},
                         {a.x - normal.x, a.y - normal.y}};
        addOriented(r, quad, 4);
    }

    for (int i = 0; i < n; ++i) {
        if (!closed && (i == 0 || i == n - 1)) {
            addDisc(r, q[i], radius);
            continue;
        }
        const Point before = dir[(i - 1 + segments) % segments];
        const Point after = dir[i % segments];
        const double dot = before.x * after.x + before.y * after.y;
        const double cross = before.x * after.y - before.y * after.x;
        if (dot < 0.85) {
            addDisc(r, q[i], radius);
            continue;
        }
        if (std::fabs(cross) < 1e-9) continue;
        const double side = (cross > 0 ? -1.0 : 1.0) * radius;  // the outside of the bend
        Point wedge[3] = {q[i],
                          {q[i].x - before.y * side, q[i].y + before.x * side},
                          {q[i].x - after.y * side, q[i].y + after.x * side}};
        addOriented(r, wedge, 3);
    }
}

double penRadius(Style style) {
    if (style.mono) return style.bold ? 50 : 28;
    return style.bold ? 62 : 38;
}

}  // namespace

bool builtinHasGlyph(char32_t unicode) { return table().find(unicode) != nullptr; }

void addBuiltinGlyph(Rasterizer& r, char32_t unicode, double advance, Style style, const Matrix& m) {
    const Glyph* glyph = table().find(unicode);
    if (!glyph || glyph->ops.empty()) return;
    const double scale = std::sqrt(std::fabs(m.a * m.d - m.b * m.c));
    if (!(scale > 0) || !std::isfinite(scale)) return;

    // Fit the shape to the width the PDF font gives this character, within
    // limits so that an odd width does not squash it beyond recognition.
    const double fit = std::clamp(advance / glyph->advance, 0.5, 1.5);
    const double centre = glyph->advance / 2.0;
    const double slant = style.italic ? 0.2 : 0.0;
    auto place = [&](double x, double y) {
        return m.apply({advance / 2 + (x - centre) * fit + slant * y, y});
    };

    std::vector<Polyline> lines;
    double curX = 0, curY = 0;  // in glyph units
    auto current = [&]() -> Polyline& {
        if (lines.empty() || lines.back().closed) lines.emplace_back();
        return lines.back();
    };
    auto arcSteps = [&](double rx, double ry, double degrees) {
        const double radiusPx = std::max(rx, ry) * scale;
        const int whole = std::clamp(static_cast<int>(std::ceil(std::sqrt(radiusPx) * 10)), 12, 240);
        return std::max(2, static_cast<int>(std::ceil(whole * std::fabs(degrees) / 360)));
    };

    for (const Op& op : glyph->ops) {
        const double* v = op.v;
        switch (op.kind) {
            case 'M':
                lines.emplace_back();
                lines.back().points.push_back(place(v[0], v[1]));
                curX = v[0];
                curY = v[1];
                break;
            case 'L':
                current().points.push_back(place(v[0], v[1]));
                curX = v[0];
                curY = v[1];
                break;
            case 'A': {
                Polyline& line = current();
                const int steps = arcSteps(v[2], v[3], v[5] - v[4]);
                for (int i = 0; i <= steps; ++i) {
                    const double angle = (v[4] + (v[5] - v[4]) * i / steps) * kPi / 180;
                    curX = v[0] + v[2] * std::cos(angle);
                    curY = v[1] + v[3] * std::sin(angle);
                    line.points.push_back(place(curX, curY));
                }
                break;
            }
            case 'E': {
                lines.emplace_back();
                Polyline& line = lines.back();
                line.closed = true;
                const int steps = arcSteps(v[2], v[3], 360);
                for (int i = 0; i < steps; ++i) {
                    const double angle = 2 * kPi * i / steps;
                    line.points.push_back(place(v[0] + v[2] * std::cos(angle), v[1] + v[3] * std::sin(angle)));
                }
                break;
            }
            case 'C': {
                Polyline& line = current();
                const double chord = std::hypot(v[4] - curX, v[5] - curY) * scale;
                const int steps = std::clamp(static_cast<int>(std::ceil(std::sqrt(chord) * 3)), 6, 96);
                const double x0 = curX, y0 = curY;
                for (int i = 1; i <= steps; ++i) {
                    const double t = static_cast<double>(i) / steps, u = 1 - t;
                    curX = u * u * u * x0 + 3 * u * u * t * v[0] + 3 * u * t * t * v[2] + t * t * t * v[4];
                    curY = u * u * u * y0 + 3 * u * u * t * v[1] + 3 * u * t * t * v[3] + t * t * t * v[5];
                    line.points.push_back(place(curX, curY));
                }
                break;
            }
            default:
                break;
        }
    }

    // Below about 0.8 px a line turns into a faint smear, so small text gets
    // a slightly heavier pen, up to a share of its own size.
    const double radius = std::max(penRadius(style) * scale, std::min(0.4, 60 * scale));
    for (const Polyline& line : lines) strokePolyline(r, line, radius);
}

void addMissingGlyph(Rasterizer& r, double advance, const Matrix& m) {
    if (!(advance > 0)) advance = 500;
    const double x0 = advance * 0.15, x1 = advance * 0.85, y0 = 0, y1 = 700;
    const double t = std::min(50.0, (x1 - x0) / 4);
    const Point outer[4] = {m.apply({x0, y0}), m.apply({x1, y0}), m.apply({x1, y1}), m.apply({x0, y1})};
    // The inner rectangle runs the other way round, which makes it a hole.
    const Point inner[4] = {m.apply({x0 + t, y1 - t}), m.apply({x1 - t, y1 - t}), m.apply({x1 - t, y0 + t}),
                            m.apply({x0 + t, y0 + t})};
    r.addPolygon(outer, 4);
    r.addPolygon(inner, 4);
}

}  // namespace minipdf::font
