#include "app/report.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "pdf/object.h"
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

    out << "  not drawn  ";
    std::vector<std::string> gaps;
    if (c->glyphsWithoutShape > 0) {
        gaps.push_back(plural(c->glyphsWithoutShape, "glyph", "glyphs") +
                       " with no shape in the built-in font (shown as boxes)");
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

    if (c->list.runs.empty()) return;
    // Where each run starts on the page (points from the bottom-left), the
    // height of its type, the direction of its baseline (degrees,
    // counter-clockwise from left-to-right), and its characters.
    char line[160];
    std::snprintf(line, sizeof line, "  runs   %10s %9s %7s %6s  %-5s  %-7s  %s\n", "x", "y", "size", "angle", "font",
                  "colour", "text");
    out << line;
    for (const pdf::TextRun& run : c->list.runs) {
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

}  // namespace minipdf
