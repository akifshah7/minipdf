#include "pdf/highlight.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "base/rc4.h"
#include "pdf/error.h"
#include "pdf/write.h"

namespace minipdf::pdf {

namespace {

// How far a highlight reaches above the baseline and below it, in ems: the
// height of the tall letters and the depth of the tails, which add up to
// the line, so that the highlights of two lines set solid do not overlap.
const double kAbove = 0.78, kBelow = 0.22;

// The marker's colour, which is multiplied into the page: white turns into
// it and black stays black.
const char* const kColor = "1 0.9 0";

// Coordinates are written with three decimals, and kept as they are written.
double rounded(double v) {
    return std::round(v * 1000.0) / 1000.0;
}

std::string number(double v) {
    return formatNumber(v, 3);
}

std::string referenceText(const Object& ref) {
    return std::to_string(ref.asRef().num) + " " + std::to_string(ref.asRef().gen) + " R";
}

// The value with its strings encrypted for the object they go into.
Object locked(const Object& o, std::string_view key) {
    if (key.empty()) return o;
    if (o.isString()) return Object::string(rc4(key, o.asString()));
    if (o.isArray()) {
        Array out;
        out.reserve(o.asArray().size());
        for (const Object& item : o.asArray()) out.push_back(locked(item, key));
        return Object::array(std::move(out));
    }
    if (o.isDict()) {
        Dict out;
        for (const auto& [name, value] : o.asDict().items()) out.set(name, locked(value, key));
        return Object::dict(std::move(out));
    }
    return o;
}

// What a viewer draws for the highlight: its quads filled in one go, so
// that where two of them overlap the colour is not laid on twice.
std::string appearance(const Highlight& h) {
    std::string out = std::string("/H gs ") + kColor + " rg\n";
    for (const Highlight::Quad& q : h.quads) {
        // Around the quad, always the same way round.
        int corners[4] = {0, 1, 3, 2};
        double area = 0;
        for (int i = 0; i < 4; ++i) {
            const int a = corners[i], b = corners[(i + 1) % 4];
            area += q.x[a] * q.y[b] - q.x[b] * q.y[a];
        }
        if (area < 0) std::reverse(corners, corners + 4);
        for (int i = 0; i < 4; ++i) {
            out += number(q.x[corners[i]]) + " " + number(q.y[corners[i]]) + (i == 0 ? " m\n" : " l\n");
        }
        out += "h\n";
    }
    return out + "f\n";
}

}  // namespace

Highlight highlightOf(int page, const DisplayList& list, const PageText& text, const TextHit& hit) {
    Highlight h;
    h.page = page;
    // The line being gathered: where it starts, the way it runs (one em
    // along it) and the way across it (one em up, or in vertical writing
    // to the right), and how far its glyphs reach each way, in ems.
    bool onLine = false;
    double ox = 0, oy = 0, tx = 0, ty = 0, ux = 0, uy = 0;
    double along0 = 0, along1 = 0, across0 = 0, across1 = 0;
    auto endLine = [&] {
        if (onLine && along1 - along0 > 1e-9 && across1 - across0 > 1e-9) {
            Highlight::Quad q;
            for (int i = 0; i < 4; ++i) {
                const double along = i % 2 ? along1 : along0, across = i < 2 ? across1 : across0;
                q.x[i] = rounded(ox + along * tx + across * ux);
                q.y[i] = rounded(oy + along * ty + across * uy);
            }
            h.quads.push_back(q);
        }
        onLine = false;
    };
    for (size_t i = hit.begin; i < hit.end && i < text.source.size(); ++i) {
        const PageText::Source source = text.source[i];
        if (source.run < 0 || static_cast<size_t>(source.run) >= list.runs.size()) {
            if (text.text[i] == '\n') endLine();
            continue;
        }
        const TextRun& run = list.runs[static_cast<size_t>(source.run)];
        if (source.glyph < 0 || static_cast<size_t>(source.glyph) >= run.glyphs.size()) continue;
        const Glyph& g = run.glyphs[static_cast<size_t>(source.glyph)];
        // As a hit has it: from the glyph's text position to where its own
        // advance ends, which in vertical writing is down the column.
        const double startX = g.x + (g.vx * run.a + g.vy * run.c) / 1000.0;
        const double startY = g.y + (g.vx * run.b + g.vy * run.d) / 1000.0;
        const double endX = startX + (run.vertical ? g.advance * run.c : g.width * run.a) / 1000.0;
        const double endY = startY + (run.vertical ? g.advance * run.d : g.width * run.b) / 1000.0;
        // One em across the glyph's line, and how much of it is marked.
        const double gx = run.vertical ? run.a : run.c, gy = run.vertical ? run.b : run.d;
        const double above = run.vertical ? 0.5 : kAbove, below = run.vertical ? 0.5 : kBelow;
        if (!onLine) {
            ox = startX;
            oy = startY;
            tx = run.vertical ? -run.c : run.a;
            ty = run.vertical ? -run.d : run.b;
            ux = gx;
            uy = gy;
            // A line whose type has no size, or is flat, has nothing to mark.
            if (!(std::fabs(tx * uy - ty * ux) > 1e-12)) continue;
            onLine = true;
            along0 = along1 = across0 = across1 = 0;
        }
        const double cross = tx * uy - ty * ux;
        for (int corner = 0; corner < 4; ++corner) {
            const double px = (corner % 2 ? endX : startX) + (corner < 2 ? above : -below) * gx - ox;
            const double py = (corner % 2 ? endY : startY) + (corner < 2 ? above : -below) * gy - oy;
            const double along = (px * uy - py * ux) / cross, across = (tx * py - ty * px) / cross;
            along0 = std::min(along0, along);
            along1 = std::max(along1, along);
            across0 = std::min(across0, across);
            across1 = std::max(across1, across);
        }
    }
    endLine();
    return h;
}

bool sameHighlight(const Highlight& a, const Highlight& b) {
    if (a.page != b.page || a.quads.size() != b.quads.size()) return false;
    for (size_t i = 0; i < a.quads.size(); ++i) {
        for (int k = 0; k < 4; ++k) {
            if (std::fabs(a.quads[i].x[k] - b.quads[i].x[k]) > 0.0015 || std::fabs(a.quads[i].y[k] - b.quads[i].y[k]) > 0.0015) {
                return false;
            }
        }
    }
    return true;
}

bool hasHighlight(Document& doc, const Highlight& highlight) {
    if (highlight.page < 0 || highlight.page >= doc.pageCount() || highlight.quads.empty()) return false;
    const Object annotations = doc.get(doc.page(highlight.page).dict.asDict(), "Annots");
    for (const Object& item : annotations.asArray()) {
        const Object annotation = doc.resolve(item);
        if (!doc.get(annotation.asDict(), "Subtype").isName("Highlight")) continue;
        const Object points = doc.get(annotation.asDict(), "QuadPoints");
        if (points.asArray().size() != highlight.quads.size() * 8) continue;
        Highlight there;
        there.page = highlight.page;
        there.quads.resize(highlight.quads.size());
        for (size_t i = 0; i < points.asArray().size(); ++i) {
            const double v = doc.resolve(points.asArray()[i]).asNumber(NAN);
            (i % 2 == 0 ? there.quads[i / 8].x : there.quads[i / 8].y)[(i % 8) / 2] = v;
        }
        if (sameHighlight(there, highlight)) return true;
    }
    return false;
}

Update highlightUpdate(Document& doc, const std::vector<Highlight>& highlights, std::string_view date) {
    Update update;
    if (highlights.empty()) return update;

    if (!doc.xrefAsWritten()) {
        throw PdfError("the file is damaged, and what is added to a file rests on its cross-reference data, which here "
                       "had to be put right to read it");
    }
    // A locked file says what may be done with it; the sixth bit of /P is
    // for adding notes, which a highlight is one of.
    const Object encrypt = doc.get(doc.trailer(), "Encrypt");
    if (encrypt.isDict() && (doc.get(encrypt.asDict(), "P").asInt(0) & 32) == 0) {
        throw PdfError("the file is locked against notes and highlights being added to it");
    }

    // The highlights of each page, in the order they were made.
    std::map<int, std::vector<const Highlight*>> byPage;
    for (const Highlight& h : highlights) {
        if (h.quads.empty()) continue;
        const std::string label = "page " + std::to_string(h.page + 1);
        if (h.page < 0 || h.page >= doc.pageCount()) throw PdfError("there is no " + label);
        const Document::Page& page = doc.page(h.page);
        if (!page.error.empty() || !page.dict.isDict()) {
            throw PdfError(label + " cannot be added to: " +
                           (page.error.empty() ? std::string("it has no page object") : page.error));
        }
        if (page.ref.num <= 0) {
            throw PdfError(label + " cannot be added to: it is not an object of its own in the file");
        }
        byPage[h.page].push_back(&h);
    }
    if (byPage.empty()) return update;

    struct Entry {
        int num = 0, gen = 0;
        size_t offset = 0;
    };
    std::vector<Entry> entries;
    const std::string_view file = doc.bytes();
    std::string& out = update.bytes;
    // Offsets count from the file's header, like the file's own.
    const size_t before = file.size() - doc.headerOffset();
    if (!file.empty() && file.back() != '\n' && file.back() != '\r') out += '\n';
    auto begin = [&](int num, int gen) {
        entries.push_back({num, gen, before + out.size()});
        out += std::to_string(num) + " " + std::to_string(gen) + " obj\n";
    };
    int next = std::max<int>(doc.objectSlots(), static_cast<int>(doc.trailer().get("Size").asInt(0)));
    next = std::max(next, 1);

    for (const auto& [index, marks] : byPage) {
        const Document::Page& page = doc.page(index);
        Array annotations = doc.get(page.dict.asDict(), "Annots").asArray();
        for (const Highlight* h : marks) {
            const int annotation = next++, picture = next++;
            annotations.push_back(Object::ref({annotation, 0}));

            double x0 = h->quads[0].x[0], y0 = h->quads[0].y[0], x1 = x0, y1 = y0;
            std::string points;
            for (const Highlight::Quad& q : h->quads) {
                for (int i = 0; i < 4; ++i) {
                    x0 = std::min(x0, q.x[i]);
                    x1 = std::max(x1, q.x[i]);
                    y0 = std::min(y0, q.y[i]);
                    y1 = std::max(y1, q.y[i]);
                    points += (points.empty() ? "" : " ") + number(q.x[i]) + " " + number(q.y[i]);
                }
            }
            const std::string box = "[" + number(x0) + " " + number(y0) + " " + number(x1) + " " + number(y1) + "]";

            begin(annotation, 0);
            out += "<< /Type /Annot /Subtype /Highlight /Rect " + box + " /QuadPoints [" + points + "] /C [" + kColor +
                   "] /F 4 /P " + std::to_string(page.ref.num) + " " + std::to_string(page.ref.gen) + " R";
            if (!date.empty()) out += " /M " + stringText(rc4(doc.keyFor(annotation, 0), date));
            out += " /AP << /N " + std::to_string(picture) + " 0 R >> >>\nendobj\n";

            // The picture is the highlight's own box of the page, so it
            // needs no matrix to be put in its place.
            const std::string data = rc4(doc.keyFor(picture, 0), appearance(*h));
            begin(picture, 0);
            out += "<< /Type /XObject /Subtype /Form /BBox " + box +
                   " /Resources << /ExtGState << /H << /Type /ExtGState /BM /Multiply >> >> >> /Length " +
                   std::to_string(data.size()) + " >>\nstream\n";
            out += data;
            out += "\nendstream\nendobj\n";
        }

        // The page as it is, with its list of annotations written into it
        // and the new ones at its end. A list that was an object of its own
        // is left behind, since nothing says that it is this page's alone.
        Dict dict;
        for (const auto& [key, value] : page.dict.asDict().items()) {
            if (key != "Annots") dict.set(key, value);
        }
        dict.set("Annots", Object::array(std::move(annotations)));
        begin(page.ref.num, page.ref.gen);
        out += valueText(locked(Object::dict(std::move(dict)), doc.keyFor(page.ref.num, page.ref.gen)), referenceText);
        out += "\nendobj\n";
    }

    // What the file's trailer says goes on into the new one, which names
    // the old cross-reference section as the one before it.
    std::string trailer;
    for (const auto& [key, value] : doc.trailer().items()) {
        if (key != "Size" && key != "Prev" && key != "XRefStm") trailer += " " + nameText(key) + " " + valueText(value, referenceText);
    }
    trailer += " /Prev " + std::to_string(doc.xrefOffset());

    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.num < b.num; });
    const size_t xref = before + out.size();
    if (doc.xrefIsStream()) {
        // A file whose cross-reference data is a stream is added to with
        // another: a row for each object, of its kind (1: at an offset),
        // the offset and the generation.
        const int self = next++;
        entries.push_back({self, 0, xref});
        const int width = xref > 0xFFFFFFFFull ? 8 : 4;
        std::string rows, index;
        for (size_t i = 0; i < entries.size(); ++i) {
            rows += '\x01';
            for (int byte = width - 1; byte >= 0; --byte) rows += static_cast<char>((static_cast<uint64_t>(entries[i].offset) >> (8 * byte)) & 0xFF);
            rows += static_cast<char>((entries[i].gen >> 8) & 0xFF);
            rows += static_cast<char>(entries[i].gen & 0xFF);
            if (i == 0 || entries[i].num != entries[i - 1].num + 1) {
                size_t run = 1;
                while (i + run < entries.size() && entries[i + run].num == entries[i].num + static_cast<int>(run)) ++run;
                index += (index.empty() ? "" : " ") + std::to_string(entries[i].num) + " " + std::to_string(run);
            }
        }
        out += std::to_string(self) + " 0 obj\n<< /Type /XRef /Size " + std::to_string(next) + " /W [1 " +
               std::to_string(width) + " 2] /Index [" + index + "]" + trailer + " /Length " + std::to_string(rows.size()) +
               " >>\nstream\n";
        out += rows;
        out += "\nendstream\nendobj\n";
    } else {
        if (xref > 9999999999ull) throw PdfError("the file is too large for its kind of cross-reference table to be added to");
        out += "xref\n";
        for (size_t i = 0; i < entries.size(); ++i) {
            if (i == 0 || entries[i].num != entries[i - 1].num + 1) {
                size_t run = 1;
                while (i + run < entries.size() && entries[i + run].num == entries[i].num + static_cast<int>(run)) ++run;
                out += std::to_string(entries[i].num) + " " + std::to_string(run) + "\n";
            }
            char row[32];
            std::snprintf(row, sizeof row, "%010zu %05d n \n", entries[i].offset, entries[i].gen & 0xFFFF);
            out += row;
        }
        out += "trailer\n<< /Size " + std::to_string(next) + trailer + " >>\n";
    }
    out += "startxref\n" + std::to_string(xref) + "\n%%EOF\n";
    update.objects = static_cast<int>(entries.size());
    return update;
}

}  // namespace minipdf::pdf
