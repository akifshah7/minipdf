#include "app/report.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "base/utf8.h"
#include "pdf/object.h"
#include "pdf/search.h"
#include "pdf/text.h"

namespace minipdf {

namespace {

using pdf::formatNumber;

std::string rectText(const Rect& r) {
    return formatNumber(r.x0, 2) + " " + formatNumber(r.y0, 2) + " " + formatNumber(r.x1, 2) + " " +
           formatNumber(r.y1, 2);
}

std::string sizeText(const pdf::Document::Page& page) {
    std::string s = formatNumber(page.shownWidth(), 2) + " x " + formatNumber(page.shownHeight(), 2) + " pt";
    if (page.rotate != 0) s += ", rotated " + std::to_string(page.rotate);
    return s;
}

std::string plural(size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

// Text for a quoted line of output: control characters would break the layout.
std::string quoted(const std::string& utf8) {
    std::string out = "\"";
    for (char c : utf8) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 32) {
            out += '?';
        } else {
            out += c;
        }
    }
    return out + "\"";
}

void printWarnings(const std::vector<std::string>& warnings, const char* label, const char* indent,
                   std::ostream& out) {
    out << label;
    if (warnings.empty()) {
        out << "none\n";
        return;
    }
    bool first = true;
    for (const std::string& w : warnings) {
        out << (first ? "" : indent) << w << "\n";
        first = false;
    }
}

double millisecondsSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

}  // namespace

void printDocumentInfo(Viewer& viewer, std::ostream& out) {
    pdf::Document& doc = viewer.document();
    out << "file      " << viewer.path() << "\n";
    out << "size      " << doc.fileSize() << " bytes\n";
    out << "version   PDF " << (doc.version().empty() ? "(not stated)" : doc.version()) << "\n";
    out << "objects   " << doc.objectsInUse() << " in use of " << plural(static_cast<size_t>(doc.objectSlots()), "slot", "slots")
        << ", ";
    if (doc.packedObjects() > 0) out << doc.packedObjects() << " of them packed in object streams, ";
    if (doc.rebuilt()) out << "found by reading through the file\n";
    else out << plural(static_cast<size_t>(doc.xrefSections()), "cross-reference section", "cross-reference sections") << "\n";
    out << "trailer   " << pdf::Object::dict(doc.trailer()).repr(1) << "\n";
    if (!doc.encryption().empty()) out << "encrypted " << doc.encryption() << "\n";
    for (const char* key : {"Title", "Author", "Subject", "Creator", "Producer"}) {
        const std::string value = doc.info(key);
        if (value.empty()) continue;
        std::string label = key;
        for (char& c : label) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        label.resize(10, ' ');
        out << label << value << "\n";
    }

    out << "pages     " << doc.pageCount() << "\n";
    // Pages of the same size are listed as one range.
    for (int i = 0; i < doc.pageCount();) {
        const std::string size = sizeText(doc.page(i));
        int j = i + 1;
        while (j < doc.pageCount() && sizeText(doc.page(j)) == size) ++j;
        out << "          " << (i + 1);
        if (j > i + 1) out << "-" << j;
        out << ": " << size << "\n";
        i = j;
    }
    printWarnings(doc.warnings(), "warnings  ", "          ", out);
}

namespace {

// Where each run starts on the page (points from the bottom-left), the
// height of its type, the direction of its baseline (degrees,
// counter-clockwise from left-to-right), and its characters.
void printRuns(const pdf::PageContent& content, std::ostream& out) {
    char line[160];
    std::snprintf(line, sizeof line, "  runs   %10s %9s %7s %6s  %-5s  %-7s  %s\n", "x", "y", "size", "angle", "font",
                  "colour", "text");
    out << line;
    for (const pdf::TextRun& run : content.list.runs) {
        const pdf::Glyph& g = run.glyphs.front();
        // Where the text position was, as in `glyphs`.
        const double x = g.x + (g.vx * run.a + g.vy * run.c) / 1000.0, y = g.y + (g.vx * run.b + g.vy * run.d) / 1000.0;
        double angle = std::atan2(run.b, run.a) * 180 / 3.14159265358979323846;
        if (angle < -0.05) angle += 360;
        if (angle < 0.05 || angle > 359.95) angle = 0;
        std::snprintf(line, sizeof line, "         %10.2f %9.2f %7.2f %6.1f  %-5s  #%06X  ", x, y,
                      std::hypot(run.c, run.d), angle, ("/" + run.fontName).c_str(),
                      static_cast<unsigned>(run.color.rgb()));
        out << line << quoted(pdf::runText(run));
        if (run.vertical) out << "  (top to bottom)";
        if (run.renderMode == 3) out << "  (invisible)";
        out << "\n";
    }
}

// The box the path of each shape lies in (points from the bottom-left; the
// control points of its curves count, so a round shape's box can be too
// large, and the width of a line does not), its colour, and what its path
// is made of. A fill closes a subpath with a line when it does not end
// where it started, and that line counts; a line along the path has it only
// where the file closes the subpath. A shape filled by the even-odd rule
// says so, and a line says how wide it is on the page: two widths where the
// matrix makes it wider one way than the other.
void printShapes(const pdf::PageContent& content, std::ostream& out) {
    char line[160];
    std::snprintf(line, sizeof line, "  shapes %10s %9s %9s %9s  %-7s  %s\n", "x0", "y0", "x1", "y1", "colour", "path");
    out << line;
    for (const pdf::Shape& shape : content.list.shapes) {
        using Op = font::Outline::Op;
        Rect box;
        size_t subpaths = 0, lines = 0, curves = 0, next = 0;
        Point start, at;
        bool open = false;
        auto close = [&](bool byTheFile) {
            if (open && (byTheFile || !shape.stroked) && (at.x != start.x || at.y != start.y)) ++lines;
            open = false;
        };
        for (const Op o : shape.path.ops) {
            const size_t points = o == Op::Cubic ? 3 : o == Op::Quad ? 2 : o == Op::Close ? 0 : 1;
            if (shape.path.points.size() - next < points) break;
            for (size_t i = 0; i < points; ++i) {
                const Point p = shape.path.points[next + i];
                if (next + i == 0) box = {p.x, p.y, p.x, p.y};
                box = {std::min(box.x0, p.x), std::min(box.y0, p.y), std::max(box.x1, p.x), std::max(box.y1, p.y)};
            }
            if (o == Op::Move) {
                close(false);
                start = shape.path.points[next];
            } else if (o == Op::Close) {
                close(true);
            } else {
                // A subpath counts from its first piece on.
                if (!open) ++subpaths;
                open = true;
                ++(o == Op::Line ? lines : curves);
            }
            if (points > 0) at = shape.path.points[next + points - 1];
            next += points;
        }
        close(false);
        std::snprintf(line, sizeof line, "         %10.2f %9.2f %9.2f %9.2f  #%06X  ", box.x0, box.y0, box.x1, box.y1,
                      static_cast<unsigned>(shape.color.rgb()));
        out << line << plural(subpaths, "subpath", "subpaths") << ": ";
        if (lines > 0 || curves == 0) out << plural(lines, "line", "lines");
        if (curves > 0) out << (lines > 0 ? ", " : "") << plural(curves, "curve", "curves");
        if (shape.evenOdd) out << "  (even-odd)";
        if (shape.stroked) {
            // The widest and the narrowest the pen is on the page: the
            // line width times how far the matrix stretches each way.
            const double sum = shape.a * shape.a + shape.b * shape.b + shape.c * shape.c + shape.d * shape.d;
            const double det = std::fabs(shape.a * shape.d - shape.b * shape.c);
            const double spread = std::sqrt(std::max(sum * sum - 4 * det * det, 0.0));
            const double widest = shape.lineWidth * std::sqrt((sum + spread) / 2);
            const double narrowest = shape.lineWidth * std::sqrt(std::max(sum - spread, 0.0) / 2);
            out << "  (line ";
            if (shape.lineWidth == 0) out << "as thin as can be";
            else if (widest - narrowest > 0.005 * widest) out << formatNumber(narrowest, 2) << " to " << formatNumber(widest, 2) << " wide";
            else out << formatNumber(widest, 2) << " wide";
            if (shape.join == pdf::LineJoin::Round) out << ", round corners";
            if (shape.join == pdf::LineJoin::Bevel) out << ", corners cut off";
            out << ")";
        }
        out << "\n";
    }
}

// The images of a page: where each lies (the box around its four corners),
// what it is, and what is wrong with its data, which is unpacked to know.
void printImages(Viewer& viewer, const pdf::PageContent& content, std::ostream& out) {
    char line[160];
    std::snprintf(line, sizeof line, "  images %10s %9s %9s %9s  %s\n", "x0", "y0", "x1", "y1", "picture");
    out << line;
    for (const pdf::PlacedImage& placed : content.list.images) {
        const pdf::Image& image = *placed.image;
        const Point corners[4] = {placed.matrix.apply({0, 0}), placed.matrix.apply({1, 0}), placed.matrix.apply({0, 1}),
                                  placed.matrix.apply({1, 1})};
        Rect box{corners[0].x, corners[0].y, corners[0].x, corners[0].y};
        for (const Point& p : corners) box = {std::min(box.x0, p.x), std::min(box.y0, p.y), std::max(box.x1, p.x), std::max(box.y1, p.y)};
        std::snprintf(line, sizeof line, "         %10.2f %9.2f %9.2f %9.2f  ", box.x0, box.y0, box.x1, box.y1);
        out << line << image.width << " x " << image.height << " pixels, " << image.colorSpace << ", "
            << plural(static_cast<size_t>(image.bits), "bit", "bits") << " a sample";
        if (image.inlined) out << ", written into the content";
        for (size_t i = 0; i < image.filters.size(); ++i) out << (i ? ", " : ", packed with ") << image.filters[i];
        if (image.masked) out << "  (its mask is not applied)";
        const std::shared_ptr<const pdf::ImagePixels> pixels = viewer.imageCache().get(image);
        if (!pixels->problem.empty()) {
            out << "  (damaged: " << pixels->problem << "; " << pixels->rows << " of its " << image.height
                << (image.height == 1 ? " row is" : " rows are") << " drawn)";
        }
        out << "\n";
    }
}

}  // namespace

void printPageDump(Viewer& viewer, int pageIndex, std::ostream& out) {
    pdf::Document& doc = viewer.document();
    const pdf::Document::Page& page = doc.page(pageIndex);
    std::shared_ptr<const pdf::PageContent> c = viewer.content(pageIndex);

    out << "page " << (pageIndex + 1) << " of " << doc.pageCount();
    if (page.ref.num != 0) out << " (object " << page.ref.num << ")";
    out << "\n";
    if (!page.error.empty()) {
        // The page's object could not be read, so there is no size to report.
        out << "  page       cannot be shown: " << page.error << "\n";
        return;
    }
    out << "  media box  " << rectText(page.mediaBox) << "\n";
    out << "  crop box   " << rectText(page.cropBox) << "\n";
    out << "  rotate     " << page.rotate << "\n";
    if (page.userUnit != 1) out << "  user unit  " << formatNumber(page.userUnit) << "\n";
    out << "  shown at   " << sizeText(page) << "\n";
    if (!c->error.empty()) {
        out << "  content    cannot be shown: " << c->error << "\n";
        return;
    }
    out << "  content    " << plural(static_cast<size_t>(c->streams), "stream", "streams") << ", " << c->bytes << " bytes";
    if (!c->filters.empty()) {
        out << " (" << c->storedBytes << " in the file, packed with ";
        for (size_t i = 0; i < c->filters.size(); ++i) out << (i ? ", " : "") << c->filters[i];
        out << ")";
    }
    out << ", " << plural(c->operators, "operator", "operators") << "\n";

    out << "  fonts      ";
    if (c->fonts.empty()) out << "none\n";
    bool first = true;
    for (const auto& [name, font] : c->fonts) {
        out << (first ? "" : "             ") << "/" << name << "  "
            << (font ? font->describe() : std::string("missing from the page's resources")) << "\n";
        first = false;
    }

    out << "  text       " << plural(c->list.runs.size(), "run", "runs") << ", " << plural(c->glyphs, "glyph", "glyphs")
        << "\n";
    size_t lines = 0;
    for (const pdf::Shape& shape : c->list.shapes) lines += shape.stroked;
    const size_t fills = c->list.shapes.size() - lines;
    out << "  shapes     ";
    if (fills > 0) out << fills << " filled";
    if (lines > 0) out << (fills > 0 ? ", " : "") << plural(lines, "line", "lines");
    if (c->list.shapes.empty()) out << "none";
    out << "\n";
    out << "  images     " << (c->list.images.empty() ? std::string("none") : std::to_string(c->list.images.size())) << "\n";

    out << "  not drawn  ";
    std::vector<std::string> gaps;
    if (c->glyphsWithoutShape > 0) {
        gaps.push_back(plural(c->glyphsWithoutShape, "glyph", "glyphs") +
                       " with no shape in the built-in font (shown as boxes)");
    }
    if (c->glyphsStoodInFor > 0) {
        gaps.push_back(plural(c->glyphsStoodInFor, "glyph", "glyphs") +
                       " that cannot be read from the font's program (shown in the built-in font)");
    }
    if (c->glyphsLeftOut > 0) {
        gaps.push_back(plural(c->glyphsLeftOut, "character code", "character codes") + " in fonts that cannot be placed yet");
    }
    for (const auto& [what, count] : c->notDrawn) gaps.push_back(what + ": " + std::to_string(count));
    if (gaps.empty()) {
        out << (!c->damage.empty() ? "nothing of the part of the page that could be read\n"
                              : "nothing: everything on the page was drawn\n");
    }
    for (size_t i = 0; i < gaps.size(); ++i) out << (i ? "             " : "") << gaps[i] << "\n";

    printWarnings(c->warnings, "  warnings   ", "             ", out);

    if (!c->list.runs.empty()) printRuns(*c, out);
    if (!c->list.shapes.empty()) printShapes(*c, out);
    if (!c->list.images.empty()) printImages(viewer, *c, out);
}

void printPageGlyphs(Viewer& viewer, int pageIndex, std::ostream& out) {
    std::shared_ptr<const pdf::PageContent> c = viewer.content(pageIndex);
    char line[160];
    std::snprintf(line, sizeof line, "%10s %9s %8s %7s  %-5s %4s  %s\n", "x", "y", "advance", "size", "font", "code", "text");
    out << line;
    // x and y are where the text position was for the glyph: its origin,
    // or in vertical writing the point at its top that the font names. The
    // advance is how far the next glyph starts along the line, which in
    // vertical writing is down the page; those glyphs are marked "down".
    for (const pdf::TextRun& run : c->list.runs) {
        const double across = std::hypot(run.a, run.b), em = std::hypot(run.c, run.d);
        for (const pdf::Glyph& g : run.glyphs) {
            pdf::TextRun one;
            one.font = run.font;
            one.glyphs.push_back(g);
            const double x = g.x + (g.vx * run.a + g.vy * run.c) / 1000.0, y = g.y + (g.vx * run.b + g.vy * run.d) / 1000.0;
            const double advance = run.vertical ? -(g.advance + g.spacing) / 1000.0 * em : (g.width + g.spacing) / 1000.0 * across;
            std::snprintf(line, sizeof line, "%10.3f %9.3f %8.3f %7.2f  %-5s %4u  ", x, y, advance, em,
                          ("/" + run.fontName).c_str(), static_cast<unsigned>(g.code));
            out << line << quoted(pdf::runText(one)) << (run.vertical ? "  down" : "") << "\n";
        }
    }
}

namespace {

// The font a page's resources have under a name, with its program; null,
// with the reason, when there is none to print.
std::shared_ptr<const pdf::Font> fontWithProgram(Viewer& viewer, int pageIndex, std::string name, std::string* error) {
    if (!name.empty() && name[0] == '/') name.erase(0, 1);
    std::shared_ptr<const pdf::PageContent> c = viewer.content(pageIndex);
    const auto found = c->fonts.find(name);
    if (found == c->fonts.end() || !found->second) {
        std::string have;
        for (const auto& [resource, font] : c->fonts) have += (have.empty() ? "/" : ", /") + resource;
        *error = "page " + std::to_string(pageIndex + 1) + " uses no font /" + name +
                 (have.empty() ? " (it uses none)" : " (it uses " + have + ")");
        return nullptr;
    }
    const std::shared_ptr<const pdf::Font>& font = found->second;
    if (!font->program) {
        *error = "font /" + name + " has no font program that can be read: " +
                 (!font->embedded ? "the file does not embed one"
                  : !font->programTrouble.empty() ? font->programTrouble.front()
                                                  : "the one the file embeds is not TrueType");
        return nullptr;
    }
    return font;
}

std::string codeMapName(const font::TrueType::CodeMap& map) {
    std::string name;
    if (map.platform == 0) name = "Unicode";
    else if (map.platform == 1 && map.encoding == 0) name = "Macintosh Roman";
    else if (map.platform == 3 && map.encoding == 0) name = "Windows symbol";
    else if (map.platform == 3 && map.encoding == 1) name = "Windows Unicode";
    else if (map.platform == 3 && map.encoding == 10) name = "Windows Unicode beyond U+FFFF";
    else name = "other";
    name += " (platform " + std::to_string(map.platform) + ", encoding " + std::to_string(map.encoding) + "), format " +
            std::to_string(map.format);
    if (!map.readable) name += ", not read";
    return name;
}

std::string pointText(Point p) { return formatNumber(p.x, 4) + " " + formatNumber(p.y, 4); }

// One glyph of a program: a line about it, then its contours.
bool printGlyph(const font::TrueType& program, int index, std::ostream& out, std::string* why) {
    font::TrueType::Glyph glyph;
    std::string reason;
    out << "glyph " << index;
    const std::string_view name = program.glyphName(index);
    if (!name.empty()) out << " " << quoted(std::string(name));
    if (!program.glyph(index, glyph, &reason)) {
        out << ": cannot be read: " << reason << "\n";
        if (why) *why = reason;
        return false;
    }
    out << ": advance " << program.advance(index);
    if (glyph.outline.empty()) {
        out << ", no outline\n";
        return true;
    }
    out << ", " << plural(static_cast<size_t>(glyph.contours), "contour", "contours") << ", "
        << plural(static_cast<size_t>(glyph.points), "point", "points");
    if (!glyph.components.empty()) {
        out << ", made of " << (glyph.components.size() == 1 ? "glyph" : "glyphs");
        for (size_t i = 0; i < glyph.components.size(); ++i) out << (i ? ", " : " ") << glyph.components[i];
    }
    out << ", box " << rectText(glyph.box) << "\n";
    size_t point = 0;
    for (font::Outline::Op op : glyph.outline.ops) {
        const Point* p = glyph.outline.points.data() + point;
        switch (op) {
            case font::Outline::Op::Move:
                out << "  M " << pointText(p[0]);
                point += 1;
                break;
            case font::Outline::Op::Line:
                out << " L " << pointText(p[0]);
                point += 1;
                break;
            case font::Outline::Op::Quad:
                out << " Q " << pointText(p[0]) << " " << pointText(p[1]);
                point += 2;
                break;
            case font::Outline::Op::Cubic:
                out << " C " << pointText(p[0]) << " " << pointText(p[1]) << " " << pointText(p[2]);
                point += 3;
                break;
            case font::Outline::Op::Close:
                out << " Z\n";
                break;
        }
    }
    return true;
}

}  // namespace

bool printFontProgram(Viewer& viewer, int pageIndex, const std::string& name, std::ostream& out, std::string* error) {
    const std::shared_ptr<const pdf::Font> font = fontWithProgram(viewer, pageIndex, name, error);
    if (!font) return false;
    const font::TrueType& program = *font->program;
    out << "font /" << (name[0] == '/' ? name.substr(1) : name) << "  " << font->describe() << "\n";
    out << "  program    TrueType, " << program.size() << " bytes, " << plural(static_cast<size_t>(program.glyphCount()), "glyph", "glyphs")
        << ", " << program.unitsPerEm() << " units to the em\n";
    out << "  box        " << rectText(program.box()) << ", ascent " << program.ascent() << ", descent " << program.descent()
        << "\n";
    out << "  tables     ";
    for (size_t i = 0; i < program.tables().size(); ++i) {
        const font::TrueType::Table& t = program.tables()[i];
        std::string tag = t.tag;
        for (char& c : tag) {
            if (c < 32 || c > 126) c = '?';
        }
        out << (i ? ", " : "") << "'" << tag << "' " << t.length;
        if (t.present < t.length) out << " (" << t.present << " there)";
    }
    out << " (bytes)\n";
    out << "  code maps  ";
    if (program.codeMaps().empty()) out << "none\n";
    for (size_t i = 0; i < program.codeMaps().size(); ++i) {
        out << (i ? "             " : "") << codeMapName(program.codeMaps()[i]) << "\n";
    }
    size_t named = 0;
    for (int g = 0; g < program.glyphCount(); ++g) named += !program.glyphName(g).empty();
    out << "  names      " << (named == 0 ? std::string("none") : plural(named, "glyph has", "glyphs have") + " a name") << "\n";
    printWarnings(font->programTrouble, "  problems   ", "             ", out);
    out << "  glyphs by  " << font->glyphSource << "\n";
    if (font->composite) return true;

    size_t used = 0;
    for (int code = 0; code < 256; ++code) used += font->glyph[code] != 0;
    out << "  codes      " << plural(used, "code has", "codes have") << " a glyph\n";
    if (used == 0) return true;
    char line[160];
    std::snprintf(line, sizeof line, "    %4s %6s %8s  %s\n", "code", "glyph", "advance", "name");
    out << line;
    for (int code = 0; code < 256; ++code) {
        const int glyph = font->glyph[code];
        if (glyph == 0) continue;
        std::snprintf(line, sizeof line, "    %4d %6d %8d  ", code, glyph, program.advance(glyph));
        out << line << std::string(program.glyphName(glyph)) << "\n";
    }
    return true;
}

bool printOutlines(Viewer& viewer, int pageIndex, const std::string& name, int glyph, std::ostream& out,
                   std::string* error) {
    const std::shared_ptr<const pdf::Font> font = fontWithProgram(viewer, pageIndex, name, error);
    if (!font) return false;
    const font::TrueType& program = *font->program;
    if (glyph >= 0) {
        std::string why;
        if (glyph >= program.glyphCount()) {
            *error = "the program of font /" + (name[0] == '/' ? name.substr(1) : name) + " has no glyph " +
                     std::to_string(glyph) + "; it has " + std::to_string(program.glyphCount());
            return false;
        }
        if (!printGlyph(program, glyph, out, &why)) {
            *error = "glyph " + std::to_string(glyph) + " cannot be read: " + why;
            return false;
        }
        return true;
    }
    size_t unreadable = 0;
    for (int g = 0; g < program.glyphCount(); ++g) unreadable += !printGlyph(program, g, out, nullptr);
    out << plural(static_cast<size_t>(program.glyphCount()), "glyph", "glyphs") << ", " << unreadable << " of them cannot be read\n";
    return true;
}

void printTiming(Viewer& viewer, int pageIndex, std::ostream& out) {
    pdf::Document& doc = viewer.document();
    auto start = std::chrono::steady_clock::now();
    pdf::PageContent content = pdf::interpretPage(doc, pageIndex);
    const double readMs = millisecondsSince(start);

    const double scale = viewer.scale();
    start = std::chrono::steady_clock::now();
    Pixmap first = viewer.renderPage(pageIndex, scale);
    const double drawMs = millisecondsSince(start);
    start = std::chrono::steady_clock::now();
    Pixmap second = viewer.renderPage(pageIndex, scale);
    const double againMs = millisecondsSince(start);

    char line[200];
    std::snprintf(line, sizeof line, "file: opened in %.2f ms (%d pages, %d objects)\n", viewer.openMilliseconds(),
                  doc.pageCount(), doc.objectsInUse());
    out << line;
    std::snprintf(line, sizeof line,
                  "page %d: read content %.2f ms, draw %d x %d px %.2f ms, draw again %.2f ms, glyph cache %zu shapes\n",
                  pageIndex + 1, readMs, first.w, first.h, drawMs, againMs, viewer.glyphCache().entries());
    out << line;
    (void)content;
    (void)second;
}

std::string hitHeading() {
    char line[160];
    std::snprintf(line, sizeof line, "%6s %10s %9s %8s %7s  %s", "page", "x", "y", "width", "size", "text");
    return line;
}

std::string hitLine(int pageIndex, const pdf::DisplayList& list, const pdf::PageText& text, const pdf::TextHit& hit) {
    // Where the hit starts, as `glyphs` has it, and how far it runs along
    // its line: the first of them when it is on several.
    const pdf::TextHit::Stretch first = hit.lines.empty() ? pdf::TextHit::Stretch() : hit.lines.front();
    char line[160];
    std::snprintf(line, sizeof line, "%6d %10.3f %9.3f %8.3f %7.2f  ", pageIndex + 1, first.x, first.y,
                  std::hypot(first.dx, first.dy), first.size);
    std::string found;
    for (size_t i = hit.begin; i < hit.end; ++i) appendUtf8(found, text.text[i] == '\n' ? U' ' : text.text[i]);
    const std::string& shown = found;
    std::string out = line + quoted(shown);
    const pdf::PageText::Source from = text.source[hit.begin];
    if (from.run >= 0 && list.runs[static_cast<size_t>(from.run)].vertical) out += "  down";
    if (hit.lines.size() > 1) out += "  (over " + std::to_string(hit.lines.size()) + " lines)";
    return out;
}

bool printHits(Viewer& viewer, const std::string& word, std::ostream& out, std::string* error) {
    const std::u32string needle = decodeUtf8(word);
    size_t hitCount = 0, pagesWithHits = 0, pagesSearched = 0;
    // Text that says nothing of what its characters are: where a font
    // cannot name them, and in fonts that are left out.
    size_t unreadable = 0, pagesUnreadable = 0;
    int firstUnreadable = -1;
    std::vector<std::string> notSearched;
    std::string firstFailure;

    for (int index = 0; index < viewer.pageCount(); ++index) {
        std::shared_ptr<const pdf::PageContent> c = viewer.content(index);
        if (!c->error.empty()) {
            const std::string page = "page " + std::to_string(index + 1);
            if (notSearched.empty()) firstFailure = page + " cannot be shown: " + c->error;
            notSearched.push_back(page + " was not searched: it cannot be shown: " + c->error);
            continue;
        }
        ++pagesSearched;
        const pdf::PageText text = pdf::pageText(c->list);
        size_t unreadableHere = c->glyphsLeftOut;
        for (size_t i = 0; i < text.text.size(); ++i) {
            if (text.text[i] == 0xFFFD && text.source[i].run >= 0) ++unreadableHere;
        }
        if (unreadableHere > 0) {
            unreadable += unreadableHere;
            if (pagesUnreadable++ == 0) firstUnreadable = index;
        }

        const std::vector<pdf::TextHit> hits = pdf::findText(c->list, text, needle);
        if (hits.empty()) continue;
        if (hitCount == 0) out << hitHeading() << "\n";
        hitCount += hits.size();
        ++pagesWithHits;
        for (const pdf::TextHit& hit : hits) out << hitLine(index, c->list, text, hit) << "\n";
    }

    out << (hitCount ? plural(hitCount, "hit", "hits") + " on " + plural(pagesWithHits, "page", "pages") : "no hits")
        << " (" << plural(pagesSearched, "page", "pages") << " searched";
    if (!notSearched.empty()) out << ", " << plural(notSearched.size(), "page", "pages") << " could not be";
    out << ")\n";
    if (unreadable > 0) {
        out << plural(unreadable, "character", "characters") << " on ";
        if (pagesUnreadable == 1) out << "page " << firstUnreadable + 1;
        else out << pagesUnreadable << " pages (the first is page " << firstUnreadable + 1 << ")";
        out << (unreadable == 1 ? " is" : " are") << " in a font that does not say what they are, and were not searched\n";
    }
    for (const std::string& page : notSearched) out << page << "\n";

    if (notSearched.empty()) return true;
    *error = notSearched.size() == 1
                 ? firstFailure
                 : std::to_string(notSearched.size()) + " pages cannot be shown and were not searched; the first: " + firstFailure;
    return false;
}

}  // namespace minipdf
