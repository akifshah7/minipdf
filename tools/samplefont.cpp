#include "samplefont.h"

#include <cmath>
#include <cstdlib>
#include <map>

#include "font/glyphnames.h"
#include "pdf/encoding.h"

namespace samplefont {

namespace {

using ttfwriter::Component;
using ttfwriter::Contour;
using ttfwriter::Glyph;
using ttfwriter::Pt;

// The letters are drawn on a grid four steps wide and six high, with a pen
// of 90 units, in an em of 1000: capitals stand 700 high on the baseline
// and take 600 across.
const double kPen = 90;
const int kAdvance = 600;
const double kSmall = 0.75;   // the small letters are the capitals at this size

double gridX(double gx) { return 105 + gx * 97.5; }
double gridY(double gy) { return 45 + gy * 101.5; }

Pt point(double x, double y, bool on = true) {
    return {static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y)), on};
}

// Outer contours run clockwise, as TrueType has them.
void makeClockwise(Contour& c) {
    double area = 0;
    for (size_t i = 0; i < c.size(); ++i) {
        const Pt& a = c[i];
        const Pt& b = c[(i + 1) % c.size()];
        area += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
    }
    if (area > 0) c = Contour(c.rbegin(), c.rend());
}

// A straight bar from one grid point to another, with square ends that
// reach half a pen past them, so that bars meeting at a point join.
Contour bar(double x0, double y0, double x1, double y1, double pen = kPen) {
    const double ax = gridX(x0), ay = gridY(y0), bx = gridX(x1), by = gridY(y1);
    const double length = std::hypot(bx - ax, by - ay), h = pen / 2;
    const double dx = (bx - ax) / length * h, dy = (by - ay) / length * h;
    Contour c = {point(ax - dx - dy, ay - dy + dx), point(bx + dx - dy, by + dy + dx), point(bx + dx + dy, by + dy - dx),
                 point(ax - dx + dy, ay - dy - dx)};
    makeClockwise(c);
    return c;
}

// Bars along lines through grid points: "0,0 2,6 4,0; 1,2 3,2".
std::vector<Contour> bars(const char* lines) {
    std::vector<Contour> out;
    const char* p = lines;
    bool have = false;
    double px = 0, py = 0;
    while (*p) {
        if (*p == ' ') {
            ++p;
        } else if (*p == ';') {
            have = false;
            ++p;
        } else {
            char* end = nullptr;
            const double x = std::strtod(p, &end);
            const double y = std::strtod(end + 1, &end);
            p = end;
            if (have) out.push_back(bar(px, py, x, y));
            px = x;
            py = y;
            have = true;
        }
    }
    return out;
}

// An ellipse out of eight curves. A curve of 45 degrees has its control
// point where the tangents at its ends cross, further out than the ellipse
// by 1 / cos(22.5 degrees).
//   EveryPoint  the ends of the curves and their control points in turn
//   ControlOnly the control points alone: the ends lie half way between
//               them, and a reader has to put them there
//   ControlFirst as EveryPoint, but starting with a control point
enum class Points { EveryPoint, ControlOnly, ControlFirst };

Contour ellipse(double cx, double cy, double rx, double ry, bool clockwise, Points points) {
    const double kPi = 3.14159265358979323846, out = 1 / std::cos(kPi / 8);
    Contour c;
    for (int k = 0; k < 8; ++k) {
        const double direction = clockwise ? -1 : 1;
        const double on = direction * k * kPi / 4, off = direction * (k + 0.5) * kPi / 4;
        const Pt end = point(cx + rx * std::cos(on), cy + ry * std::sin(on));
        const Pt control = point(cx + rx * out * std::cos(off), cy + ry * out * std::sin(off), false);
        if (points == Points::EveryPoint) c.push_back(end);
        c.push_back(control);
        if (points == Points::ControlFirst) {
            const double next = direction * (k + 1) * kPi / 4;
            c.push_back(point(cx + rx * std::cos(next), cy + ry * std::sin(next)));
        }
    }
    return c;
}

// A ring around a grid point, its pen centred on the given radii.
std::vector<Contour> ring(double gx, double gy, double rx, double ry, double pen = kPen) {
    const double cx = std::round(gridX(gx)), cy = std::round(gridY(gy)), w = rx * 97.5, h = ry * 101.5;
    return {ellipse(cx, cy, w + pen / 2, h + pen / 2, true, Points::EveryPoint),
            ellipse(cx, cy, w - pen / 2, h - pen / 2, false, Points::ControlOnly)};
}

Contour dot(double gx, double gy, Points points = Points::ControlOnly) {
    return ellipse(std::round(gridX(gx)), std::round(gridY(gy)), 62, 62, true, points);
}

void append(std::vector<Contour>& to, const std::vector<Contour>& more) { to.insert(to.end(), more.begin(), more.end()); }

struct Shape {
    const char* name;
    const char* lines;
};

// The glyphs that are bars and nothing else.
const Shape kBars[] = {
    {"quotedbl", "1.3,6 1.3,4.6; 2.7,6 2.7,4.6"},
    {"quotesingle", "2,6 2,4.6"},
    {"parenleft", "3,6 1.8,4.5 1.8,1.5 3,0"},
    {"plus", "2,1 2,5; 0,3 4,3"},
    {"comma", "2.2,0.3 1.5,-1"},
    {"hyphen", "1,3 3,3"},
    {"slash", "0.5,0 3.5,6"},
    {"one", "1,5 2,6 2,0; 1,0 3,0"},
    {"two", "0,5 1,6 3,6 4,5 4,4 0,0 4,0"},
    {"three", "0,5 1,6 3,6 4,5 4,4 3,3 1,3; 3,3 4,2 4,1 3,0 1,0 0,1"},
    {"four", "3,0 3,6 0,2 4,2"},
    {"five", "4,6 0,6 0,3 3,3 4,2 4,1 3,0 1,0 0,1"},
    {"six", "4,5 3,6 1,6 0,5 0,1 1,0 3,0 4,1 4,2 3,3 0,3"},
    {"seven", "0,6 4,6 1,0"},
    {"eight", "1,3 0,4 0,5 1,6 3,6 4,5 4,4 3,3 1,3 0,2 0,1 1,0 3,0 4,1 4,2 3,3"},
    {"nine", "0,1 1,0 3,0 4,1 4,5 3,6 1,6 0,5 0,4 1,3 4,3"},
    {"less", "3.5,5 0.5,3 3.5,1"},
    {"equal", "0,2 4,2; 0,4 4,4"},
    {"A", "0,0 2,6 4,0; 1,2 3,2"},
    {"B", "0,0 0,6 3,6 4,5 4,4 3,3 0,3; 3,3 4,2 4,1 3,0 0,0"},
    {"C", "4,5 3,6 1,6 0,5 0,1 1,0 3,0 4,1"},
    {"D", "0,0 0,6 2,6 4,4 4,2 2,0 0,0"},
    {"E", "4,0 0,0 0,6 4,6; 0,3 3,3"},
    {"F", "0,0 0,6 4,6; 0,3 3,3"},
    {"G", "4,5 3,6 1,6 0,5 0,1 1,0 3,0 4,1 4,3 2,3"},
    {"H", "0,0 0,6; 4,0 4,6; 0,3 4,3"},
    {"I", "2,0 2,6; 1,0 3,0; 1,6 3,6"},
    {"J", "0,1 1,0 3,0 4,1 4,6"},
    {"K", "0,0 0,6; 4,6 0,3 4,0"},
    {"L", "0,6 0,0 4,0"},
    {"M", "0,0 0,6 2,3 4,6 4,0"},
    {"N", "0,0 0,6 4,0 4,6"},
    {"P", "0,0 0,6 3,6 4,5 4,4 3,3 0,3"},
    {"R", "0,0 0,6 3,6 4,5 4,4 3,3 0,3; 2,3 4,0"},
    {"S", "4,5 3,6 1,6 0,5 0,4 1,3 3,3 4,2 4,1 3,0 1,0 0,1"},
    {"T", "0,6 4,6; 2,6 2,0"},
    {"U", "0,6 0,1 1,0 3,0 4,1 4,6"},
    {"V", "0,6 2,0 4,6"},
    {"W", "0,6 1,0 2,4 3,0 4,6"},
    {"X", "0,0 4,6; 0,6 4,0"},
    {"Y", "0,6 2,3 4,6; 2,3 2,0"},
    {"Z", "0,6 4,6 0,0 4,0"},
    {"acute", "1.6,6.9 2.8,7.9"},
};

const char* const kOrder[] = {
    "exclam", "quotedbl", "quotesingle", "parenleft", "parenright", "plus", "comma", "hyphen", "period", "slash",
    "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "colon", "semicolon", "less",
    "equal", "greater", "question", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P",
    "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z", "acute", "dieresis", "ring",
};

}  // namespace

ttfwriter::Font make() {
    ttfwriter::Font font;
    font.family = "Sample Block";
    font.unitsPerEm = 1000;
    font.ascent = 900;
    font.descent = -150;

    std::map<std::string, int> index;
    auto add = [&](const std::string& name, int advance, std::vector<Contour> contours, std::vector<Component> parts = {}) {
        Glyph g;
        g.name = name;
        g.advance = advance;
        g.contours = std::move(contours);
        g.components = std::move(parts);
        index[name] = static_cast<int>(font.glyphs.size());
        font.glyphs.push_back(std::move(g));
    };
    auto part = [&](const std::string& name, int dx = 0, int dy = 0) {
        Component c;
        c.glyph = index.at(name);
        c.dx = dx;
        c.dy = dy;
        return c;
    };

    // What every font starts with: the glyph for what it lacks (a box, the
    // inner contour running the other way to leave it hollow) and three
    // glyphs without a shape.
    add(".notdef", kAdvance, {{{60, 0}, {60, 700}, {540, 700}, {540, 0}}, {{130, 70}, {470, 70}, {470, 630}, {130, 630}}});
    add(".null", 0, {});
    add("nonmarkingreturn", 300, {});
    add("space", 300, {});

    std::map<std::string, std::vector<Contour>> shapes;
    for (const Shape& s : kBars) shapes[s.name] = bars(s.lines);
    shapes["exclam"] = bars("2,6 2,2");
    shapes["exclam"].push_back(dot(2, 0));
    shapes["period"] = {dot(2, 0)};
    shapes["colon"] = {dot(2, 0), dot(2, 3.5, Points::ControlFirst)};
    shapes["question"] = bars("0,5 1,6 3,6 4,5 4,4 2,2.6 2,2");
    shapes["question"].push_back(dot(2, 0));
    shapes["zero"] = ring(2, 3, 1.6, 3);
    shapes["O"] = ring(2, 3, 2, 3);
    shapes["Q"] = ring(2, 3, 2, 3);
    append(shapes["Q"], bars("2.4,1.6 4,0"));
    shapes["dieresis"] = {dot(1.2, 7), dot(2.8, 7)};
    shapes["ring"] = ring(2, 7.6, 0.75, 0.72, 60);

    for (const char* name : kOrder) {
        const std::string n = name;
        if (n == "parenright" || n == "greater") {
            // The glyph facing the other way, turned over: x' = 600 - x.
            Component c = part(n == "greater" ? "less" : "parenleft", kAdvance, 0);
            c.transform = Component::Transform::TwoScales;
            c.xx = -1;
            add(n, kAdvance, {}, {c});
        } else if (n == "semicolon") {
            add(n, kAdvance, {}, {part("comma"), part("period", 0, 355)});
        } else {
            add(n, kAdvance, shapes.at(n));
        }
    }

    // Small letters: the capitals, smaller.
    for (char letter = 'a'; letter <= 'z'; ++letter) {
        Component c = part(std::string(1, static_cast<char>(letter - 'a' + 'A')));
        c.transform = Component::Transform::Scale;
        c.xx = kSmall;
        add(std::string(1, letter), static_cast<int>(kAdvance * kSmall), {}, {c});
    }

    // Accented capitals: the letter and, above it, the accent. The ring is
    // not moved by an offset but fitted: its lowest point is put on the
    // highest point of the A.
    for (const char* name : {"Aacute", "Eacute", "Adieresis", "Odieresis", "Udieresis"}) {
        const std::string n = name;
        const std::string accent = n.substr(1);
        add(n, kAdvance, {}, {part(n.substr(0, 1)), part(accent, 0, accent == "dieresis" ? 30 : 0)});
    }
    {
        const Glyph& a = font.glyphs[static_cast<size_t>(index.at("A"))];
        int highest = 0, top = 0, number = 0;
        for (const Contour& contour : a.contours) {
            for (const Pt& p : contour) {
                if (number == 0 || p.y > top) {
                    top = p.y;
                    highest = number;
                }
                ++number;
            }
        }
        Component fitted;
        fitted.glyph = index.at("ring");
        fitted.match = true;
        fitted.dx = highest;   // a point of the A
        fitted.dy = 4;         // the lowest point of the ring's outer contour, a quarter of the way round
        add("Aring", kAdvance, {}, {part("A"), fitted});
    }
    // Accented small letters: the accented capital, smaller, which makes
    // them parts of parts.
    for (const char* name : {"aacute", "eacute", "adieresis", "odieresis", "udieresis", "aring"}) {
        std::string capital = name;
        capital[0] = static_cast<char>(capital[0] - 'a' + 'A');
        Component c = part(capital);
        c.transform = Component::Transform::Scale;
        c.xx = kSmall;
        add(name, static_cast<int>(kAdvance * kSmall), {}, {c});
    }
    // Turned upside down: x' = 600 - x, y' = 610 - y, written as a full
    // matrix.
    for (const char* name : {"exclamdown", "questiondown"}) {
        Component c = part(std::string(name) == "exclamdown" ? "exclam" : "question", kAdvance, 610);
        c.transform = Component::Transform::Matrix;
        c.xx = -1;
        c.yy = -1;
        add(name, kAdvance, {}, {c});
    }
    // Raised small letters at half size, their offsets written to be
    // scaled with the part, as fonts from Apple's tools have them: one
    // leaning, by a matrix with a shear in it, and one plainly scaled.
    {
        Component c = part("A", 195, 660);
        c.transform = Component::Transform::Matrix;
        c.xx = 0.5;
        c.xy = 0.12;
        c.yy = 0.5;
        c.scaledOffset = true;
        add("ordfeminine", 400, {}, {c});
        Component o = part("O", 100, 660);
        o.transform = Component::Transform::Scale;
        o.xx = 0.5;
        o.scaledOffset = true;
        add("ordmasculine", 400, {}, {o});
    }

    // The code maps: Unicode for Windows, from what the glyph names stand
    // for, and Mac OS Roman, from the codes the encoding gives the names.
    ttfwriter::CodeMap unicode, mac;
    unicode.platform = 3;
    unicode.encoding = 1;
    unicode.format = 4;
    mac.platform = 1;
    mac.encoding = 0;
    mac.format = 0;
    for (size_t g = 1; g < font.glyphs.size(); ++g) {
        const char32_t character = minipdf::font::glyphUnicode(font.glyphs[g].name);
        if (character != 0) unicode.glyphs[character] = static_cast<int>(g);
    }
    const char* const* macRoman = minipdf::pdf::baseEncoding("MacRomanEncoding");
    for (uint32_t code = 0; code < 256; ++code) {
        if (!macRoman[code]) continue;
        const auto found = index.find(macRoman[code]);
        if (found != index.end()) mac.glyphs[code] = found->second;
    }
    font.codeMaps = {mac, unicode};
    return font;
}

int glyphOf(const ttfwriter::Font& font, char32_t character) {
    for (const ttfwriter::CodeMap& map : font.codeMaps) {
        if (map.platform != 3 || map.encoding != 1) continue;
        const auto found = map.glyphs.find(character);
        return found != map.glyphs.end() ? found->second : 0;
    }
    return 0;
}

std::vector<std::string> glyphNames(const ttfwriter::Font& font) {
    std::vector<std::string> names;
    for (const ttfwriter::Glyph& g : font.glyphs) names.push_back(g.name);
    return names;
}

}  // namespace samplefont
