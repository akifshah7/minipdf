#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "app/script.h"
#include "base/utf8.h"
#include "check.h"
#include "helpers.h"
#include "pdf/error.h"
#include "pdf/highlight.h"
#include "pdf/search.h"
#include "pdf/text.h"
#include "render/glyphcache.h"
#include "render/renderer.h"

using namespace minipdf;
using namespace minipdf::pdf;
using pdfwriter::RawPdf;
using pdfwriter::Writer;

namespace {

const char* const kDate = "D:20240229120000Z";

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

std::string warningsOf(const Document& doc) {
    std::string all;
    for (const std::string& w : doc.warnings()) all += w + "\n";
    return all;
}

std::string textOf(Document& doc, int index) {
    PageContent c = interpretPage(doc, index);
    return c.error.empty() ? extractText(c.list) : "error: " + c.error;
}

Pixmap pictureOf(Document& doc, int index) {
    PageContent content = interpretPage(doc, index);
    int w = 0, h = 0;
    const Matrix m = pageToDevice(doc.page(index), 0.5, &w, &h);
    Pixmap page(w, h, 0xFFFFFFFF);
    GlyphCache cache;
    drawDisplayList(content.list, m, page, cache);
    return page;
}

// Six pages, each with a heading and a paragraph of two lines; the fourth
// is turned and the fifth has a crop box.
std::string book(void (*adjust)(Writer&) = nullptr) {
    Writer w;
    w.setInfo("A book to mark", "test");
    for (int i = 1; i <= 6; ++i) {
        pdfwriter::Page& p = w.addPage(612, 792);
        p.font("Helvetica-Bold", 20).text(72, 500, "Leaf " + std::to_string(i));
        p.font("Times-Roman", 11)
            .paragraph(72, 470, 200, 14,
                       "Running text of leaf " + std::to_string(i) + ", long enough to wrap onto a second line.");
        if (i == 4) p.rotate(90);
        if (i == 5) p.cropBox(50, 250, 450, 550);
    }
    if (adjust) adjust(w);
    return w.build();
}

// The highlights over every place where a page has the text.
std::vector<Highlight> highlightsOn(Document& doc, int index, const std::string& needle) {
    const PageContent content = interpretPage(doc, index);
    const PageText text = pageText(content.list);
    std::vector<Highlight> all;
    for (const TextHit& hit : findText(content.list, text, decodeUtf8(needle))) all.push_back(highlightOf(index, content.list, text, hit));
    return all;
}

// The file with the highlights added to it.
std::string marked(const std::string& bytes, const std::vector<Highlight>& highlights, int* objects = nullptr) {
    auto doc = Document::fromBytes(bytes);
    const Update update = highlightUpdate(*doc, highlights, kDate);
    if (objects) *objects = update.objects;
    return bytes + update.bytes;
}

// The annotations of a page, each as its dictionary.
std::vector<Object> annotationsOf(Document& doc, int index) {
    std::vector<Object> all;
    const Object list = doc.get(doc.page(index).dict.asDict(), "Annots");
    for (const Object& item : list.asArray()) all.push_back(doc.resolve(item));
    return all;
}

std::vector<double> numbersOf(Document& doc, const Object& array) {
    std::vector<double> all;
    const Object resolved = doc.resolve(array);
    for (const Object& item : resolved.asArray()) all.push_back(doc.resolve(item).asNumber(NAN));
    return all;
}

// True when the annotation is the highlight, whole: its corners, a box
// around them, the page it is on, and a picture that fills those corners
// with the colour multiplied into the page.
bool isHighlight(Document& doc, const Object& annotation, const Highlight& h) {
    const Dict& d = annotation.asDict();
    if (!doc.get(d, "Type").isName("Annot") || !doc.get(d, "Subtype").isName("Highlight")) return false;
    const std::vector<double> points = numbersOf(doc, d.get("QuadPoints"));
    if (points.size() != h.quads.size() * 8) return false;
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    for (size_t i = 0; i < points.size(); ++i) {
        const Highlight::Quad& q = h.quads[i / 8];
        const double want = i % 2 == 0 ? q.x[(i % 8) / 2] : q.y[(i % 8) / 2];
        if (std::fabs(points[i] - want) > 0.001) return false;
        (i % 2 == 0 ? x0 : y0) = std::min(i % 2 == 0 ? x0 : y0, points[i]);
        (i % 2 == 0 ? x1 : y1) = std::max(i % 2 == 0 ? x1 : y1, points[i]);
    }
    const std::vector<double> rect = numbersOf(doc, d.get("Rect"));
    if (rect != std::vector<double>{x0, y0, x1, y1}) return false;
    if (d.get("P").asRef().num != doc.page(h.page).ref.num) return false;
    if (doc.get(d, "M").asString() != kDate) return false;
    if (numbersOf(doc, d.get("C")).size() != 3 || doc.get(d, "F").asInt() != 4) return false;

    const Object picture = doc.get(doc.get(d, "AP").asDict(), "N");
    if (!picture.isStream() || !doc.get(picture.asDict(), "Subtype").isName("Form")) return false;
    if (numbersOf(doc, picture.asDict().get("BBox")) != rect) return false;
    const Object states = doc.get(doc.get(picture.asDict(), "Resources").asDict(), "ExtGState");
    if (!doc.get(doc.get(states.asDict(), "H").asDict(), "BM").isName("Multiply")) return false;
    std::string storage;
    const std::string content(doc.streamData(picture, storage));
    if (content.find("/H gs ") != 0 || content.size() != static_cast<size_t>(doc.get(picture.asDict(), "Length").asInt())) {
        return false;
    }
    // One closed path for each line, and one fill for all of them.
    size_t paths = 0, fills = 0;
    for (size_t at = content.find("\nh\n"); at != std::string::npos; at = content.find("\nh\n", at + 1)) ++paths;
    for (size_t at = content.find("\nf\n"); at != std::string::npos; at = content.find("\nf\n", at + 1)) ++fills;
    return paths == h.quads.size() && fills == 1;
}

// Reads every object, so that anything wrong with the file shows.
void readAll(Document& doc) {
    for (int num = 1; num < doc.objectSlots(); ++num) doc.resolve(Object::ref({num, 0}));
}

struct TempFile {
    std::string path;
    TempFile(const std::string& name, const std::string& bytes) : path(tempPath(name)) {
        std::ofstream(path, std::ios::binary) << bytes;
    }
    ~TempFile() { std::remove(path.c_str()); }
};

std::string fileBytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream all;
    all << in.rdbuf();
    return all.str();
}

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

// How many highlights a page of a file has.
size_t highlightCount(const std::string& bytes, int index) {
    auto doc = Document::fromBytes(bytes);
    size_t n = 0;
    for (const Object& a : annotationsOf(*doc, index)) n += doc->get(a.asDict(), "Subtype").isName("Highlight") ? 1 : 0;
    return n;
}

}  // namespace

TEST(highlight_lies_over_the_text) {
    // Helvetica: "Hello " is 2556 thousandths wide and "World" 2611.
    {
        auto doc = Document::fromBytes(onePagePdf("BT /F1 20 Tf 100 500 Td (Hello World) Tj ET"));
        const std::vector<Highlight> found = highlightsOn(*doc, 0, "world");
        CHECK_EQ(found.size(), size_t(1));
        CHECK_EQ(found[0].page, 0);
        CHECK_EQ(found[0].quads.size(), size_t(1));
        const Highlight::Quad& q = found[0].quads[0];
        // Start and end of the top, then of the foot: from 0.22 of the
        // size under the baseline to 0.78 above it.
        const double x[4] = {151.12, 203.34, 151.12, 203.34}, y[4] = {515.6, 515.6, 495.6, 495.6};
        for (int i = 0; i < 4; ++i) {
            CHECK_NEAR(q.x[i], x[i], 0.0011);
            CHECK_NEAR(q.y[i], y[i], 0.0011);
        }
    }
    // Text that runs up the page: its top is to the left.
    {
        auto doc = Document::fromBytes(onePagePdf("BT /F1 10 Tf 0 1 -1 0 300 200 Tm (Up) Tj ET"));
        const std::vector<Highlight> found = highlightsOn(*doc, 0, "Up");
        CHECK_EQ(found.size(), size_t(1));
        CHECK_EQ(found[0].quads.size(), size_t(1));
        const Highlight::Quad& q = found[0].quads[0];
        const double x[4] = {292.2, 292.2, 302.2, 302.2}, y[4] = {200, 212.78, 200, 212.78};
        for (int i = 0; i < 4; ++i) {
            CHECK_NEAR(q.x[i], x[i], 0.0011);
            CHECK_NEAR(q.y[i], y[i], 0.0011);
        }
    }
    // Text over two lines is one highlight with a quad for each, and
    // every place the page has the text gets its own.
    {
        auto doc = Document::fromBytes(
            onePagePdf("BT /F1 10 Tf 14 TL 100 500 Td (one two) Tj T* (three one) Tj T* (two) Tj ET"));
        const std::vector<Highlight> found = highlightsOn(*doc, 0, "two three");
        CHECK_EQ(found.size(), size_t(1));
        CHECK_EQ(found[0].quads.size(), size_t(2));
        CHECK_NEAR(found[0].quads[0].y[2], 497.8, 0.0011);
        CHECK_NEAR(found[0].quads[1].y[2], 483.8, 0.0011);
        CHECK_NEAR(found[0].quads[1].x[0], 100, 0.0011);
        CHECK_EQ(highlightsOn(*doc, 0, "ONE").size(), size_t(2));
        CHECK_EQ(highlightsOn(*doc, 0, "one two").size(), size_t(2));
        CHECK_EQ(highlightsOn(*doc, 0, "four").size(), size_t(0));
    }
    // A raised figure in smaller type: the highlight runs straight along
    // the line and is as high as takes in both.
    {
        auto doc = Document::fromBytes(onePagePdf("BT /F1 10 Tf 100 500 Td (m) Tj 4 Ts /F1 6 Tf (2) Tj ET"));
        const std::vector<Highlight> found = highlightsOn(*doc, 0, "m2");
        CHECK_EQ(found.size(), size_t(1));
        CHECK_EQ(found[0].quads.size(), size_t(1));
        const Highlight::Quad& q = found[0].quads[0];
        const double x[4] = {100, 111.666, 100, 111.666}, y[4] = {508.68, 508.68, 497.8, 497.8};
        for (int i = 0; i < 4; ++i) {
            CHECK_NEAR(q.x[i], x[i], 0.0011);
            CHECK_NEAR(q.y[i], y[i], 0.0011);
        }
    }
    // Vertical writing: the text position is at the top of a glyph, in its
    // middle, and the highlight lies half an em to either side of it. Its
    // top, which is where the letters of a line set across have theirs, is
    // the right-hand side of the column.
    {
        DisplayList list;
        TextRun run;
        run.vertical = true;
        run.a = run.d = 12;
        for (int i = 0; i < 3; ++i) {
            Glyph g;
            g.x = 194;
            g.y = 600 - 12 * i - 10.56;
            g.width = 1000;
            g.advance = -1000;
            g.vx = 500;
            g.vy = 880;
            run.glyphs.push_back(g);
        }
        list.runs.push_back(run);
        PageText text;
        text.text = U"abc";
        for (int i = 0; i < 3; ++i) text.source.push_back({0, i});
        TextHit hit;
        hit.begin = 0;
        hit.end = 3;
        const Highlight h = highlightOf(3, list, text, hit);
        CHECK_EQ(h.page, 3);
        CHECK_EQ(h.quads.size(), size_t(1));
        const double x[4] = {206, 206, 194, 194}, y[4] = {600, 564, 600, 564};
        for (int i = 0; i < 4 && !h.quads.empty(); ++i) {
            CHECK_NEAR(h.quads[0].x[i], x[i], 1e-9);
            CHECK_NEAR(h.quads[0].y[i], y[i], 1e-9);
        }
        // Characters that have no glyph have no place to mark, and type
        // without a size has no height.
        text.source.assign(3, PageText::Source());
        CHECK(highlightOf(0, list, text, hit).quads.empty());
        for (int i = 0; i < 3; ++i) text.source[static_cast<size_t>(i)] = {0, i};
        list.runs[0].a = 0;
        CHECK(highlightOf(0, list, text, hit).quads.empty());
        CHECK(highlightOf(0, list, text, TextHit()).quads.empty());
    }
}

TEST(highlight_is_added_to_files_written_every_way) {
    struct Kind {
        const char* name;
        void (*adjust)(Writer&);
        bool stream;
    };
    const Kind kinds[] = {
        {"nothing special", nullptr, false},
        {"compressed content", [](Writer& w) { w.flate = true; }, false},
        {"objects in object streams", [](Writer& w) {
             w.flate = true;
             w.layout.objectStreams = true;
             w.layout.objectsPerStream = 4;
         }, true},
        {"a nested page tree", [](Writer& w) { w.pagesPerNode = 2; }, false},
        {"locked, 40 bits", [](Writer& w) { w.layout.lock.revision = 2; }, false},
        {"locked, 128 bits, compressed", [](Writer& w) {
             w.flate = true;
             w.layout.lock.revision = 3;
             w.layout.lock.keyBits = 128;
         }, false},
        {"locked and packed", [](Writer& w) {
             w.flate = true;
             w.layout.objectStreams = true;
             w.layout.lock.revision = 3;
             w.layout.lock.keyBits = 128;
             w.layout.lock.direct = true;
         }, true},
    };
    for (const Kind& kind : kinds) {
        const std::string whole = book(kind.adjust);
        auto source = Document::fromBytes(whole);
        CHECK_EQ(source->pageCount(), 6);
        // A heading, a place over two lines, and the turned and the cropped page.
        std::vector<Highlight> wanted;
        for (const auto& [index, needle] : std::vector<std::pair<int, std::string>>{
                 {1, "leaf 2"}, {1, "wrap onto a second"}, {3, "leaf"}, {4, "running text"}}) {
            for (const Highlight& h : highlightsOn(*source, index, needle)) wanted.push_back(h);
        }
        CHECK_EQ(wanted.size(), size_t(6));
        CHECK_EQ(wanted[2].quads.size(), size_t(2));

        int objects = 0;
        const std::string result = marked(whole, wanted, &objects);
        const std::string what = std::string("a file with ") + kind.name;
        // The file is all there, and the update comes after it.
        CHECK(result.size() > whole.size() && result.compare(0, whole.size(), whole) == 0);
        auto doc = Document::fromBytes(result);
        readAll(*doc);
        if (!doc->warnings().empty() || doc->rebuilt() || !doc->xrefAsWritten()) {
            testing::fail(__FILE__, __LINE__, what + " does not read cleanly with highlights added\n" + warningsOf(*doc));
        }
        CHECK_EQ(doc->xrefSections(), source->xrefSections() + 1);
        CHECK_EQ(doc->xrefIsStream(), kind.stream);
        CHECK_EQ(source->xrefIsStream(), kind.stream);
        CHECK_EQ(doc->encryption(), source->encryption());
        CHECK_EQ(doc->info("Title"), std::string("A book to mark"));
        // Three pages and two objects for each highlight, and the
        // cross-reference stream where there is one.
        CHECK_EQ(objects, 3 + 2 * 6 + (kind.stream ? 1 : 0));
        CHECK_EQ(doc->objectsInUse(), source->objectsInUse() + 2 * 6 + (kind.stream ? 1 : 0));

        // Every page shows what it showed.
        CHECK_EQ(doc->pageCount(), 6);
        for (int i = 0; i < 6; ++i) {
            const Document::Page& a = source->page(i);
            const Document::Page& b = doc->page(i);
            CHECK_EQ(a.ref.num, b.ref.num);
            CHECK_EQ(a.rotate, b.rotate);
            CHECK(a.cropBox.x0 == b.cropBox.x0 && a.cropBox.y1 == b.cropBox.y1 && a.mediaBox.x1 == b.mediaBox.x1);
            CHECK_EQ(textOf(*doc, i), textOf(*source, i));
            CHECK(pictureOf(*doc, i).px == pictureOf(*source, i).px);
        }

        // The highlights are on their pages, in the order they were made.
        const size_t perPage[6] = {0, 3, 0, 2, 1, 0};
        size_t next = 0;
        for (int i = 0; i < 6; ++i) {
            const std::vector<Object> annotations = annotationsOf(*doc, i);
            CHECK_EQ(annotations.size(), perPage[i]);
            for (const Object& annotation : annotations) {
                if (next >= wanted.size() || !isHighlight(*doc, annotation, wanted[next])) {
                    testing::fail(__FILE__, __LINE__, what + ": highlight " + std::to_string(next) + " is not as it was made");
                }
                ++next;
            }
        }
        for (const Highlight& h : wanted) {
            CHECK(hasHighlight(*doc, h));
            CHECK(!hasHighlight(*source, h));
        }

        // In a locked file the new strings and streams are locked with it.
        const size_t date = result.find(kDate, whole.size());
        CHECK_EQ(date == std::string::npos, !source->encryption().empty());
        CHECK_EQ(result.find("/H gs", whole.size()) == std::string::npos, !source->encryption().empty());
    }
}

TEST(highlight_keeps_the_annotations_a_page_has) {
    for (int lock : {0, 3}) {
        RawPdf pdf;
        const int catalog = pdf.reserve(), tree = pdf.reserve();
        int page[3] = {pdf.reserve(), pdf.reserve(), pdf.reserve()};
        const int font = pdf.add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
        const int note = pdf.add("<< /Type /Annot /Subtype /Text /Rect [10 10 30 30] /Contents (a note \\(of its own\\)) >>");
        const int list = pdf.add("[" + std::to_string(note) + " 0 R]");
        auto ref = [](int n) { return std::to_string(n) + " 0 R"; };
        pdf.define(catalog, "<< /Type /Catalog /Pages " + ref(tree) + " >>");
        pdf.define(tree, "<< /Type /Pages /Kids [" + ref(page[0]) + " " + ref(page[1]) + " " + ref(page[2]) +
                             "] /Count 3 /Resources << /Font << /F1 " + ref(font) + " >> >> /MediaBox [0 0 300 400] >>");
        // The first page lists a link written into the list and the note;
        // the second names a list that is an object of its own; the third
        // has a name that needs escaping and a string that is not text.
        const std::string entries[3] = {
            "/Annots [<< /Type /Annot /Subtype /Link /Rect [0 0 9 9] /Contents (in the list) >> " + ref(note) + "]",
            "/Annots " + ref(list),
            "/Odd#20Name <00FF28> /Scale 1.25",
        };
        for (int i = 0; i < 3; ++i) {
            const int content = pdf.addStream("", "BT /F1 12 Tf 40 300 Td (mark this) Tj ET");
            pdf.define(page[i], "<< /Type /Page /Parent " + ref(tree) + " /Contents " + ref(content) + " " + entries[i] + " >>");
        }
        pdfwriter::Layout layout;
        layout.lock.revision = lock;
        layout.lock.keyBits = 128;
        const std::string whole = pdf.build(catalog, "", layout);

        auto source = Document::fromBytes(whole);
        std::vector<Highlight> wanted;
        for (int i = 0; i < 3; ++i) wanted.push_back(highlightsOn(*source, i, "mark this").at(0));
        auto doc = Document::fromBytes(marked(whole, wanted));
        readAll(*doc);
        CHECK_EQ(warningsOf(*doc), std::string());

        std::vector<Object> first = annotationsOf(*doc, 0);
        CHECK_EQ(first.size(), size_t(3));
        CHECK(doc->get(first.at(0).asDict(), "Subtype").isName("Link"));
        CHECK_EQ(first.at(0).asDict().get("Contents").asString(), std::string("in the list"));
        CHECK_EQ(first.at(1).asDict().get("Contents").asString(), std::string("a note (of its own)"));
        CHECK(isHighlight(*doc, first.at(2), wanted[0]));

        // The list that was an object of its own is still what it was, and
        // the page has a list of its own with the same note in it.
        std::vector<Object> second = annotationsOf(*doc, 1);
        CHECK_EQ(second.size(), size_t(2));
        CHECK_EQ(second.at(0).asDict().get("Contents").asString(), std::string("a note (of its own)"));
        CHECK(isHighlight(*doc, second.at(1), wanted[1]));
        CHECK(doc->page(1).dict.asDict().get("Annots").isArray());
        CHECK_EQ(doc->resolve(Object::ref({list, 0})).asArray().size(), size_t(1));

        // What else a page has in its dictionary is written as it was.
        const Dict& third = doc->page(2).dict.asDict();
        CHECK_EQ(third.get("Odd Name").asString(), std::string("\x00\xFF(", 3));
        CHECK_EQ(third.get("Scale").asNumber(), 1.25);
        CHECK_EQ(third.get("Parent").asRef().num, tree);
        CHECK_EQ(third.items().size(), source->page(2).dict.asDict().items().size() + 1);
        CHECK(isHighlight(*doc, annotationsOf(*doc, 2).at(0), wanted[2]));
    }
}

TEST(highlight_is_added_to_a_file_that_has_been_added_to) {
    for (bool packed : {false, true}) {
        const std::string whole = book(packed ? +[](Writer& w) { w.layout.objectStreams = true; } : nullptr);
        auto source = Document::fromBytes(whole);
        const Highlight one = highlightsOn(*source, 0, "leaf 1").at(0);
        const Highlight two = highlightsOn(*source, 0, "wrap onto").at(0);
        CHECK_EQ(two.quads.size(), size_t(2));
        const Highlight three = highlightsOn(*source, 5, "leaf 6").at(0);

        const std::string once = marked(whole, {one});
        const std::string twice = marked(once, {two, three});
        CHECK(twice.compare(0, once.size(), once) == 0);
        auto doc = Document::fromBytes(twice);
        readAll(*doc);
        CHECK_EQ(warningsOf(*doc), std::string());
        CHECK_EQ(doc->xrefSections(), source->xrefSections() + 2);
        const std::vector<Object> first = annotationsOf(*doc, 0);
        CHECK_EQ(first.size(), size_t(2));
        CHECK(isHighlight(*doc, first.at(0), one));
        CHECK(isHighlight(*doc, first.at(1), two));
        CHECK(isHighlight(*doc, annotationsOf(*doc, 5).at(0), three));
        CHECK_EQ(doc->objectsInUse(), source->objectsInUse() + 6 + (packed ? 2 : 0));
        CHECK(hasHighlight(*doc, one) && hasHighlight(*doc, two) && hasHighlight(*doc, three));
        CHECK(!hasHighlight(*doc, highlightsOn(*source, 1, "leaf 2").at(0)));

        // The same again in one go is the same highlights.
        auto both = Document::fromBytes(marked(whole, {one, two, three}));
        CHECK_EQ(annotationsOf(*both, 0).size(), size_t(2));
        CHECK(isHighlight(*both, annotationsOf(*both, 0).at(1), two));
    }
}

TEST(highlight_counts_from_where_the_file_starts) {
    const std::string whole = book();
    // Bytes before the header, which every offset in the file then leaves
    // out, and a file whose last line has no end.
    for (const std::string& file : {"junk before the file\n" + whole, whole.substr(0, whole.size() - 1)}) {
        auto source = Document::fromBytes(file);
        CHECK_EQ(warningsOf(*source), std::string());
        const Highlight h = highlightsOn(*source, 2, "leaf 3").at(0);
        const std::string result = marked(file, {h});
        CHECK(result.compare(0, file.size(), file) == 0);
        CHECK(contains(result.substr(file.size() - 6), "%%EOF\n"));
        auto doc = Document::fromBytes(result);
        readAll(*doc);
        CHECK_EQ(warningsOf(*doc), std::string());
        CHECK(doc->xrefAsWritten());
        CHECK(isHighlight(*doc, annotationsOf(*doc, 2).at(0), h));
    }
}

TEST(highlight_is_refused_where_a_file_cannot_take_it) {
    const std::string whole = book();
    auto sound = Document::fromBytes(whole);
    const Highlight h = highlightsOn(*sound, 0, "leaf 1").at(0);
    auto refused = [&](Document& doc, const std::vector<Highlight>& highlights) {
        try {
            highlightUpdate(doc, highlights, kDate);
        } catch (const PdfError& e) {
            return std::string(e.what());
        }
        return std::string("not refused");
    };

    // Nothing to add is nothing written.
    CHECK_EQ(highlightUpdate(*sound, {}, kDate).bytes, std::string());
    CHECK_EQ(highlightUpdate(*sound, {Highlight()}, kDate).bytes, std::string());
    CHECK_EQ(highlightUpdate(*sound, {Highlight()}, kDate).objects, 0);
    Highlight nowhere = h;
    nowhere.page = 6;
    CHECK_EQ(refused(*sound, {nowhere}), std::string("there is no page 7"));

    // A file whose cross-reference data is lost or wrong has nothing for
    // an update to carry on from.
    auto lost = Document::fromBytes(pdfwriter::withoutTrailer(whole));
    CHECK(lost->rebuilt());
    CHECK(contains(refused(*lost, {h}), "the file is damaged"));
    auto shifted = Document::fromBytes(pdfwriter::shiftOffsets(whole, 3));
    CHECK(!shifted->rebuilt() && !shifted->xrefAsWritten());
    CHECK(contains(refused(*shifted, {h}), "the file is damaged"));

    // A locked file says whether notes may be added to it.
    for (int permissions : {-4, -4 & ~32, -3904}) {
        static int wanted;  // the writer is adjusted by a plain function
        wanted = permissions;
        const std::string locked = book([](Writer& w) {
            w.layout.lock.revision = 3;
            w.layout.lock.keyBits = 128;
            w.layout.lock.permissions = wanted;
        });
        auto doc = Document::fromBytes(locked);
        const std::string answer = refused(*doc, {h});
        if (permissions & 32) CHECK_EQ(answer, std::string("not refused"));
        else CHECK_EQ(answer, std::string("the file is locked against notes and highlights being added to it"));
    }

    // A page that is written into the page tree has no object to replace.
    RawPdf pdf;
    const int catalog = pdf.reserve(), tree = pdf.reserve();
    const int content = pdf.addStream("", "BT /F1 12 Tf 40 300 Td (inside) Tj ET");
    pdf.define(catalog, "<< /Type /Catalog /Pages " + std::to_string(tree) + " 0 R >>");
    pdf.define(tree, "<< /Type /Pages /Count 1 /MediaBox [0 0 300 400] /Resources << /Font << " + std::string(standardFonts()) +
                         ">> >> /Kids [<< /Type /Page /Parent " + std::to_string(tree) + " 0 R /Contents " +
                         std::to_string(content) + " 0 R >>] >>");
    auto direct = Document::fromBytes(pdf.build(catalog));
    CHECK_EQ(direct->pageCount(), 1);
    const std::vector<Highlight> found = highlightsOn(*direct, 0, "inside");
    CHECK_EQ(found.size(), size_t(1));
    CHECK_EQ(refused(*direct, found), std::string("page 1 cannot be added to: it is not an object of its own in the file"));
}

TEST(highlight_on_randomly_damaged_files) {
    // Whatever the file is, adding to it may only finish or say why not,
    // and what it gives is the file with the highlights: the same pages
    // with the same text, read without anything having to be rebuilt.
    const std::string plain = book([](Writer& w) { w.pagesPerNode = 2; });
    const std::string packed = book([](Writer& w) {
        w.layout.objectStreams = true;
        w.layout.objectsPerStream = 5;
        w.layout.compressStructure = false;
    });
    uint64_t state = 20261211;
    auto next = [&] {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(state >> 33);
    };
    int opened = 0, added = 0, refused = 0;
    for (int round = 0; round < 3000; ++round) {
        std::string bytes = round % 2 ? packed : plain;
        const int edits = 1 + static_cast<int>(next() % 3);
        for (int e = 0; e < edits; ++e) {
            const size_t at = next() % bytes.size();
            switch (next() % (round % 4 < 2 ? 5 : 3)) {
                case 0: bytes[at] = static_cast<char>(next()); break;
                case 1: bytes[at] = "<>[]()/% \n0123456789R-."[next() % 24]; break;
                case 2: {
                    size_t digit = bytes.find_first_of("0123456789", at);
                    for (int i = 0; i < 9 && digit != std::string::npos && digit < bytes.size(); ++i) {
                        const char c = bytes[digit];
                        if (c < '0' || c > '9') break;
                        bytes[digit++] = '9';
                    }
                    break;
                }
                case 3: bytes.resize(at > 200 ? at : 200); break;
                case 4: bytes.erase(at, next() % 40); break;
            }
        }
        std::unique_ptr<Document> doc;
        try {
            doc = Document::fromBytes(bytes);
        } catch (const PdfError&) {
            continue;
        }
        ++opened;
        std::vector<Highlight> wanted;
        std::vector<std::string> texts;
        for (int i = 0; i < doc->pageCount() && i < 8; ++i) {
            texts.push_back(textOf(*doc, i));
            if (next() % 2) continue;
            for (const Highlight& h : highlightsOn(*doc, i, "leaf")) {
                if (!hasHighlight(*doc, h)) wanted.push_back(h);
            }
        }
        if (wanted.empty()) continue;
        const std::string label = "round " + std::to_string(round) + ": ";
        std::string result;
        try {
            result = bytes + highlightUpdate(*doc, wanted, kDate).bytes;
        } catch (const PdfError&) {
            ++refused;
            continue;
        }
        try {
            auto after = Document::fromBytes(result);
            bool same = after->pageCount() == doc->pageCount() && !after->rebuilt();
            for (size_t i = 0; same && i < texts.size(); ++i) same = textOf(*after, static_cast<int>(i)) == texts[i];
            for (const Highlight& h : wanted) same = same && hasHighlight(*after, h);
            if (!same) {
                testing::fail(__FILE__, __LINE__, label + "the file with highlights is not the file it was\n" + warningsOf(*after));
                break;
            }
            ++added;
        } catch (const PdfError& e) {
            testing::fail(__FILE__, __LINE__, label + e.what());
            break;
        }
    }
    CHECK(opened > 1500);
    CHECK(added > 300);
    CHECK(refused > 300);
}

TEST(script_highlight) {
    const std::string whole = book();
    TempFile file("highlight_book.pdf", whole);
    const std::string out = tempPath("highlight_out.pdf"), other = tempPath("highlight_other.pdf");
    const std::string open = "open " + file.path + "; ";
    const std::string heading = "  page          x         y    width    size  text\n";

    // One command: the places it marked, as find lists them, and the file.
    ScriptResult r = script(open + "highlight 3 \"leaf 3\" " + out);
    CHECK(r.ok);
    std::string bytes = fileBytes(out);
    CHECK_EQ(r.out, heading + "     3     72.000   500.000   57.800   20.00  \"Leaf 3\"\n" +
                        "     3    143.808   470.000   24.739   11.00  \"leaf 3\"\nwrote " + out +
                        ": 2 highlights on page 3, " + std::to_string(bytes.size()) + " bytes (" +
                        std::to_string(bytes.size() - whole.size()) + " added)\n");
    CHECK(bytes.compare(0, whole.size(), whole) == 0);
    CHECK_EQ(highlightCount(bytes, 2), size_t(2));
    CHECK_EQ(fileBytes(file.path), whole);
    {
        auto doc = Document::fromBytes(bytes);
        const std::string date = annotationsOf(*doc, 2).at(0).asDict().get("M").asString();
        CHECK(date.size() == 17 && date.compare(0, 4, "D:20") == 0 && date.back() == 'Z');
    }

    // Two commands that write the same file leave it with both, and the
    // pages of a list are each searched.
    r = script(open + "highlight 3 \"leaf 3\" " + out + "; highlight 1-6 \"second line\" " + out);
    CHECK(r.ok);
    bytes = fileBytes(out);
    CHECK(contains(r.out, "wrote " + out + ": 2 highlights on page 3, "));
    CHECK(contains(r.out, "wrote " + out + ": 6 highlights on 6 pages and the 2 made before, " + std::to_string(bytes.size()) + " bytes ("));
    for (int i = 0; i < 6; ++i) CHECK_EQ(highlightCount(bytes, i), size_t(i == 2 ? 3 : 1));
    {
        auto doc = Document::fromBytes(bytes);
        CHECK_EQ(doc->xrefSections(), 2);
        CHECK_EQ(warningsOf(*doc), std::string());
    }
    // Opening a file again starts afresh.
    r = script(open + "highlight 3 \"second line\" " + out + "; " + open + "highlight 4 \"leaf 4\" " + other);
    CHECK(r.ok);
    CHECK_EQ(highlightCount(fileBytes(other), 2), size_t(0));
    CHECK_EQ(highlightCount(fileBytes(other), 3), size_t(2));

    // The file that is open can be the file written: what is there stays,
    // and what is highlighted already is not highlighted again.
    const std::string before = fileBytes(out);
    r = script("open " + out + "; highlight 3 \"SECOND  line\" " + out);
    CHECK(r.ok);
    CHECK(r.out.find(heading + "     3 ") == 0);
    CHECK(contains(r.out, "  \"second line\"  (highlighted already)\n" + out + " is left as it is: no new highlight\n"));
    CHECK_EQ(fileBytes(out), before);
    r = script("open " + out + "; highlight 2-3 \"second line\" " + out + "; highlight 3 \"second line\" " + other);
    CHECK(r.ok);
    CHECK(contains(r.out, "\"second line\"\n     3 "));
    CHECK(contains(r.out, "wrote " + out + ": 1 highlight on page 2, "));
    CHECK(contains(r.out, "wrote " + other + ": no new highlight and the 1 made before, "));
    bytes = fileBytes(out);
    CHECK(bytes.size() > before.size() && bytes.compare(0, before.size(), before) == 0);
    for (const std::string& written : {bytes, fileBytes(other)}) {
        CHECK_EQ(written.size(), bytes.size());
        CHECK_EQ(highlightCount(written, 0), size_t(0));
        CHECK_EQ(highlightCount(written, 1), size_t(1));
        CHECK_EQ(highlightCount(written, 2), size_t(1));
    }
    CHECK(!std::filesystem::exists(out + ".part"));
    {
        auto doc = Document::fromBytes(bytes);
        readAll(*doc);
        CHECK_EQ(doc->xrefSections(), 3);
        CHECK_EQ(warningsOf(*doc), std::string());
    }
    // Highlights that went to another file first are still to go into the
    // open one, and only once.
    {
        TempFile mine("highlight_mine.pdf", whole);
        r = script("open " + mine.path + "; highlight 3 \"leaf 3\" " + other + "; highlight 3 \"leaf 3\" " + mine.path +
                   "; highlight 3 \"leaf 3\" " + mine.path);
        CHECK(r.ok);
        CHECK(contains(r.out, "wrote " + mine.path + ": no new highlight and the 2 made before, "));
        CHECK(contains(r.out, mine.path + " is left as it is: no new highlight\n"));
        CHECK_EQ(highlightCount(fileBytes(mine.path), 2), size_t(2));
        CHECK_EQ(fileBytes(mine.path).size(), fileBytes(other).size());
    }
    // A file beside it that is in the way is not written over.
    {
        TempFile inTheWay("highlight_out.pdf.part", "someone else's");
        r = script("open " + out + "; highlight 6 \"leaf 6\" " + out);
        CHECK(!r.ok && r.error.find("highlight: cannot write " + out + ".part: ") == 0);
        CHECK_EQ(fileBytes(out), bytes);
        CHECK_EQ(fileBytes(inTheWay.path), std::string("someone else's"));
    }
    std::remove(other.c_str());

    // Text that is not there, pages that are not there and commands that
    // are not whole: nothing is printed and nothing written.
    r = script(open + "highlight 2 zebra " + other);
    CHECK(!r.ok);
    CHECK_EQ(r.error, std::string("highlight: \"zebra\" is not in the text of page 2"));
    CHECK_EQ(r.out, std::string());
    r = script(open + "highlight 2-4 \"leaf 5\" " + other);
    CHECK_EQ(r.error, std::string("highlight: \"leaf 5\" is not in the text of the pages 2-4"));
    r = script(open + "highlight 5-7 leaf " + other);
    CHECK_EQ(r.error, std::string("highlight: there is no page 7; the file has 6"));
    for (const char* wrong : {"highlight", "highlight 2 leaf", "highlight leaf 2 x.pdf", "highlight 2 \" \" x.pdf", "highlight 2 a b c"}) {
        r = script(open + wrong);
        CHECK_EQ(r.error, std::string("highlight: expected \"highlight PAGES TEXT FILE\""));
    }
    r = script(open + "highlight 2 leaf " + tempPath("no_such_folder/x.pdf"));
    CHECK(!r.ok && r.error.find("highlight: cannot write " + tempPath("no_such_folder/x.pdf") + ": ") == 0);
    r = script("highlight 2 leaf " + other);
    CHECK_EQ(r.error, std::string("highlight: no file is open; use \"open FILE\" first"));
    CHECK(!std::filesystem::exists(other));

    // A file that cannot take it says why.
    TempFile damaged("highlight_damaged.pdf", pdfwriter::withoutTrailer(whole));
    r = script("open " + damaged.path + "; highlight 2 leaf " + other);
    CHECK(!r.ok && r.error.find("highlight: the file is damaged") == 0);
    CHECK(!std::filesystem::exists(other));
    std::remove(out.c_str());
}
