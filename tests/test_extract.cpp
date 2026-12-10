#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "app/script.h"
#include "check.h"
#include "helpers.h"
#include "pdf/error.h"
#include "pdf/extract.h"
#include "pdf/text.h"
#include "render/glyphcache.h"
#include "render/renderer.h"

using namespace minipdf;
using namespace minipdf::pdf;
using pdfwriter::RawPdf;
using pdfwriter::Writer;

namespace {

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

size_t countOf(const std::string& haystack, const std::string& needle) {
    size_t n = 0;
    for (size_t at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + 1)) ++n;
    return n;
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

// Ten pages that differ in everything a page has of its own: text, size,
// which fonts they use, and on two of them a turn and a crop box.
std::string book(void (*adjust)(Writer&) = nullptr) {
    Writer w;
    w.setInfo("A book to take pages from", "test");
    for (int i = 1; i <= 10; ++i) {
        pdfwriter::Page& p = w.addPage(i == 4 ? 420 : 612, i == 4 ? 595 : 792);
        p.font("Helvetica-Bold", 20).text(72, 500, "Leaf " + std::to_string(i));
        p.font(i % 2 ? "Times-Roman" : "Courier", 11)
            .paragraph(72, 470, 300, 14,
                       "Running text of leaf " + std::to_string(i) + ", long enough to wrap onto a second line.");
        p.raw("0.2 0.4 0.8 rg 72 300 " + std::to_string(20 * i) + " 30 re f");
        if (i == 6) p.rotate(90);
        if (i == 7) p.cropBox(50, 250, 450, 550);
    }
    if (adjust) adjust(w);
    return w.build();
}

// The pages of `source` (counted from 0) as a document of their own, with
// what the copy left out in `counts`.
std::unique_ptr<Document> extracted(Document& source, const std::vector<int>& pages, Extract* counts = nullptr,
                                    std::string* bytes = nullptr) {
    Extract extract = extractPages(source, pages);
    if (bytes) *bytes = extract.bytes;
    auto copy = Document::fromBytes(extract.bytes);
    if (counts) {
        extract.bytes.clear();
        *counts = extract;
    }
    return copy;
}

// True when page `to` of the copy shows what page `from` of the source shows.
bool samePage(Document& source, int from, Document& copy, int to) {
    const Document::Page& a = source.page(from);
    const Document::Page& b = copy.page(to);
    if (a.mediaBox.x0 != b.mediaBox.x0 || a.mediaBox.y0 != b.mediaBox.y0 || a.mediaBox.x1 != b.mediaBox.x1 ||
        a.mediaBox.y1 != b.mediaBox.y1) {
        return false;
    }
    if (a.cropBox.x0 != b.cropBox.x0 || a.cropBox.y0 != b.cropBox.y0 || a.cropBox.x1 != b.cropBox.x1 ||
        a.cropBox.y1 != b.cropBox.y1) {
        return false;
    }
    if (a.rotate != b.rotate || a.userUnit != b.userUnit) return false;
    if (textOf(source, from) != textOf(copy, to)) return false;
    const Pixmap x = pictureOf(source, from), y = pictureOf(copy, to);
    return x.w == y.w && x.h == y.h && x.px == y.px;
}

// True when two values are the same all the way down, each read through its
// own document: references are followed, and a stream is its dictionary
// (but for /Length, which the copy works out anew) and its stored data.
bool sameValue(Document& da, const Object& a, Document& db, const Object& b, std::set<std::pair<int, int>>& seen) {
    if (a.isRef() && b.isRef() && !seen.insert({a.asRef().num, b.asRef().num}).second) return true;
    const Object x = da.resolve(a), y = db.resolve(b);
    if (x.type() != y.type()) return false;
    switch (x.type()) {
        case Object::Type::Null: return true;
        case Object::Type::Bool: return x.asBool() == y.asBool();
        case Object::Type::Int: return x.asInt() == y.asInt();
        // Reading a number from its digits is off by a bit or two, so one
        // that has been written out and read again need not be the same bits.
        case Object::Type::Real: return std::fabs(x.asNumber() - y.asNumber()) <= 1e-13 * std::fabs(x.asNumber());
        case Object::Type::String: return x.asString() == y.asString();
        case Object::Type::Name: return x.asName() == y.asName();
        case Object::Type::Array: {
            if (x.asArray().size() != y.asArray().size()) return false;
            for (size_t i = 0; i < x.asArray().size(); ++i) {
                if (!sameValue(da, x.asArray()[i], db, y.asArray()[i], seen)) return false;
            }
            return true;
        }
        case Object::Type::Dict:
        case Object::Type::Stream: {
            size_t entries = 0;
            for (const auto& [key, value] : x.asDict().items()) {
                if (x.isStream() && key == "Length") continue;
                ++entries;
                if (!y.asDict().has(key) || !sameValue(da, value, db, y.asDict().get(key), seen)) return false;
            }
            for (const auto& [key, value] : y.asDict().items()) entries -= (y.isStream() && key == "Length") ? 0 : 1;
            if (entries != 0) return false;
            if (!x.isStream()) return true;
            std::string sx, sy;
            return da.storedData(x, sx) == db.storedData(y, sy);
        }
        case Object::Type::Ref: return false;
    }
    return false;
}

bool sameValue(Document& da, const Object& a, Document& db, const Object& b) {
    std::set<std::pair<int, int>> seen;
    return sameValue(da, a, db, b, seen);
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

// A file of three pages built object by object: the first page has
// `firstPageEntries` in its dictionary. Returns the bytes; the pages'
// content says "first", "second" and "third".
struct ThreePages {
    RawPdf pdf;
    int catalog = 0, tree = 0, page[3] = {0, 0, 0}, font = 0;

    ThreePages() {
        catalog = pdf.reserve();
        tree = pdf.reserve();
        for (int& p : page) p = pdf.reserve();
        font = pdf.add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    }
    std::string ref(int number) const { return std::to_string(number) + " 0 R"; }
    std::string build(const std::string& firstPageEntries, const std::string& treeEntries = "/MediaBox [0 0 300 400]") {
        const char* words[3] = {"first", "second", "third"};
        pdf.define(catalog, "<< /Type /Catalog /Pages " + ref(tree) + " >>");
        pdf.define(tree, "<< /Type /Pages /Kids [" + ref(page[0]) + " " + ref(page[1]) + " " + ref(page[2]) +
                             "] /Count 3 /Resources << /Font << /F1 " + ref(font) + " >> >> " + treeEntries + " >>");
        for (int i = 0; i < 3; ++i) {
            const int content = pdf.addStream("", std::string("BT /F1 12 Tf 40 300 Td (") + words[i] + ") Tj ET");
            pdf.define(page[i], "<< /Type /Page /Parent " + ref(tree) + " /Contents " + ref(content) + " " +
                                    (i == 0 ? firstPageEntries : std::string()) + " >>");
        }
        return pdf.build(catalog);
    }
};

}  // namespace

TEST(extract_reads_a_list_of_pages) {
    std::vector<int> pages;
    std::string why;
    CHECK(parsePageList("10-14", 20, pages, &why));
    CHECK(pages == (std::vector<int>{9, 10, 11, 12, 13}));
    CHECK(parsePageList("12", 20, pages, &why));
    CHECK(pages == (std::vector<int>{11}));
    CHECK(parsePageList("1-3,7", 20, pages, &why));
    CHECK(pages == (std::vector<int>{0, 1, 2, 6}));
    // In the order they are written in.
    CHECK(parsePageList("20,1-2,5-5", 20, pages, &why));
    CHECK(pages == (std::vector<int>{19, 0, 1, 4}));

    for (const char* bad : {"", "x", "10-", "-14", "10-14,", ",3", "3,,4", "1 2", "1-2-3", "1.5", "+3", "12345678901"}) {
        why.clear();
        CHECK(!parsePageList(bad, 20, pages, &why));
        CHECK(contains(why, "\"10-14\""));
        CHECK(pages.empty());
    }
    CHECK(!parsePageList("21", 20, pages, &why));
    CHECK_EQ(why, std::string("there is no page 21; the file has 20"));
    CHECK(!parsePageList("0-3", 20, pages, &why));
    CHECK_EQ(why, std::string("there is no page 0; the file has 20"));
    CHECK(!parsePageList("18-999999999", 20, pages, &why));
    CHECK_EQ(why, std::string("there is no page 999999999; the file has 20"));
    CHECK(!parsePageList("14-10", 20, pages, &why));
    CHECK_EQ(why, std::string("the pages 14-10 run backwards"));
    CHECK(!parsePageList("1-5,5-8", 20, pages, &why));
    CHECK_EQ(why, std::string("page 5 is in the list twice"));
    CHECK(!parsePageList("1", 0, pages, &why));
}

TEST(extract_gives_the_pages_asked_for) {
    auto source = Document::fromBytes(book());
    Extract counts;
    std::string bytes;
    auto copy = extracted(*source, {2, 3, 4, 5, 6}, &counts, &bytes);

    CHECK_EQ(copy->pageCount(), 5);
    for (int i = 0; i < 5; ++i) CHECK(samePage(*source, 2 + i, *copy, i));
    CHECK(contains(textOf(*copy, 0), "Leaf 3"));
    CHECK(contains(textOf(*copy, 4), "Leaf 7"));
    CHECK_EQ(copy->page(3).rotate, 90);
    CHECK_NEAR(copy->page(4).cropBox.width(), 400, 1e-9);
    CHECK_NEAR(copy->page(1).mediaBox.width(), 420, 1e-9);

    // A sound file: read by its table, with nothing to work around.
    CHECK_EQ(warningsOf(*copy), std::string());
    CHECK(!copy->rebuilt());
    CHECK_EQ(copy->xrefSections(), 1);
    CHECK_EQ(copy->objectsInUse(), counts.objects);
    CHECK_EQ(copy->version(), source->version());
    CHECK_EQ(copy->info("Title"), std::string("A book to take pages from"));
    CHECK_EQ(counts.otherPages, 0);
    CHECK_EQ(counts.missing, 0);
    CHECK_EQ(counts.cutOff, 0);
    CHECK(bytes.compare(0, 5, "%PDF-") == 0);
    CHECK(bytes.size() > 6 && bytes.compare(bytes.size() - 6, 6, "%%EOF\n") == 0);

    // One page, the last page, and pages in another order than the book's.
    auto one = extracted(*source, {9});
    CHECK_EQ(one->pageCount(), 1);
    CHECK(samePage(*source, 9, *one, 0));
    auto shuffled = extracted(*source, {7, 0, 3});
    CHECK_EQ(shuffled->pageCount(), 3);
    CHECK(samePage(*source, 7, *shuffled, 0));
    CHECK(samePage(*source, 0, *shuffled, 1));
    CHECK(samePage(*source, 3, *shuffled, 2));
    // All of them: the book again.
    auto all = extracted(*source, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
    for (int i = 0; i < 10; ++i) CHECK(samePage(*source, i, *all, i));

    // A copy can be copied from in turn.
    auto again = extracted(*copy, {4, 0});
    CHECK(samePage(*source, 6, *again, 0));
    CHECK(samePage(*source, 2, *again, 1));

    CHECK_THROWS(extractPages(*source, {}), PdfError);
    CHECK_THROWS(extractPages(*source, {10}), PdfError);
    CHECK_THROWS(extractPages(*source, {-1}), PdfError);
    CHECK_THROWS(extractPages(*source, {1, 2, 1}), PdfError);
}

TEST(extract_takes_only_what_the_pages_need) {
    const std::string whole = book();
    auto source = Document::fromBytes(whole);
    std::string bytes;
    Extract counts;
    auto copy = extracted(*source, {2, 4}, &counts, &bytes);

    // Nothing of the other pages: their content is not in the file.
    CHECK(contains(whole, "Leaf 2") && contains(whole, "Leaf 4") && contains(whole, "Leaf 9"));
    CHECK(contains(bytes, "Leaf 3") && contains(bytes, "Leaf 5"));
    for (int other : {1, 2, 4, 6, 7, 8, 9, 10}) CHECK(!contains(bytes, "Leaf " + std::to_string(other) + ")"));
    CHECK(bytes.size() < whole.size() / 3);
    // A font that both pages name is in the copy once. (This writer names
    // all three fonts of the book in the resources of every page.)
    CHECK_EQ(countOf(bytes, "/BaseFont /Helvetica-Bold"), size_t(1));
    CHECK_EQ(countOf(bytes, "/BaseFont /Times-Roman"), size_t(1));
    CHECK_EQ(countOf(bytes, "/BaseFont /Courier"), size_t(1));
    // The catalog, the page tree, two pages, their content, three fonts and
    // the document information.
    CHECK_EQ(counts.objects, 10);
    CHECK_EQ(countOf(bytes, " 0 obj\n"), size_t(10));
}

TEST(extract_from_files_written_every_way) {
    auto plain = Document::fromBytes(book());
    struct Kind {
        const char* name;
        void (*adjust)(Writer&);
    };
    const Kind kinds[] = {
        {"compressed content", [](Writer& w) { w.flate = true; }},
        {"objects in object streams", [](Writer& w) {
             w.flate = true;
             w.layout.objectStreams = true;
             w.layout.objectsPerStream = 4;
         }},
        {"content in LZW and ASCII85", [](Writer& w) {
             std::string error;
             CHECK(pdfwriter::parseFilters("a85,lzw", w.filters, &error));
         }},
        {"a nested page tree", [](Writer& w) { w.pagesPerNode = 3; }},
        {"lengths in objects of their own", [](Writer& w) {
             w.indirectLength = true;
             w.pageObjectFirst = true;
         }},
        {"locked, 40 bits", [](Writer& w) { w.layout.lock.revision = 2; }},
        {"locked, 128 bits, compressed", [](Writer& w) {
             w.flate = true;
             w.layout.lock.revision = 3;
             w.layout.lock.keyBits = 128;
         }},
        {"locked and packed", [](Writer& w) {
             w.flate = true;
             w.layout.objectStreams = true;
             w.layout.lock.revision = 3;
             w.layout.lock.keyBits = 128;
             w.layout.lock.direct = true;
         }},
    };
    for (const Kind& kind : kinds) {
        const std::string whole = book(kind.adjust);
        auto source = Document::fromBytes(whole);
        CHECK_EQ(source->pageCount(), 10);
        Extract counts;
        std::string bytes;
        auto copy = extracted(*source, {3, 4, 5, 6}, &counts, &bytes);
        bool same = copy->pageCount() == 4;
        for (int i = 0; same && i < 4; ++i) same = samePage(*plain, 3 + i, *copy, i);
        if (!same || !copy->warnings().empty() || copy->rebuilt() || counts.missing || counts.otherPages) {
            testing::fail(__FILE__, __LINE__, std::string("pages taken from a file with ") + kind.name +
                                                  " are not the pages of the book\n" + warningsOf(*copy));
        }
        // The copy is an open file with a table whatever the source is, and
        // carries the title, which in a locked file is encrypted.
        CHECK_EQ(copy->encryption(), std::string());
        CHECK_EQ(copy->packedObjects(), 0);
        CHECK(!contains(bytes, "/Encrypt"));
        CHECK_EQ(copy->info("Title"), std::string("A book to take pages from"));

        // The content is copied as the file has it, still packed: byte for
        // byte what the source stores, once its lock is off.
        for (int i = 0; i < 4; ++i) {
            const Object from = source->get(source->page(3 + i).dict.asDict(), "Contents");
            const Object to = copy->get(copy->page(i).dict.asDict(), "Contents");
            std::string a, b;
            CHECK(from.isStream() && to.isStream());
            CHECK(source->storedData(from, a) == copy->storedData(to, b));
            CHECK(source->streamFilters(from) == copy->streamFilters(to));
            CHECK(copy->get(to.asDict(), "Length").isInt());
        }
    }
}

TEST(extract_writes_what_a_page_inherits_into_the_page) {
    // Two levels of page tree: the top gives the size and a turn, the node
    // under it the fonts (as an object of its own) and a crop box. The first
    // page has nothing of its own, the second its own size and turn.
    RawPdf pdf;
    const int catalog = pdf.reserve(), top = pdf.reserve(), node = pdf.reserve();
    const int first = pdf.reserve(), second = pdf.reserve(), third = pdf.reserve();
    const int resources = pdf.add(std::string("<< /Font << ") + standardFonts() + ">> >>");
    auto ref = [](int n) { return std::to_string(n) + " 0 R"; };
    const int c1 = pdf.addStream("", "BT /F1 12 Tf 60 200 Td (inherits everything) Tj ET");
    const int c2 = pdf.addStream("", "BT /F2 12 Tf 60 200 Td (has its own box) Tj ET");
    const int c3 = pdf.addStream("", "BT /F3 12 Tf 60 200 Td (hangs from the top) Tj ET");
    pdf.define(catalog, "<< /Type /Catalog /Pages " + ref(top) + " >>");
    pdf.define(top, "<< /Type /Pages /Kids [" + ref(node) + " " + ref(third) + "] /Count 3 /MediaBox [0 0 500 300] /Rotate 90 "
                        "/Resources << /Font << " + std::string(standardFonts()) + ">> >> >>");
    pdf.define(node, "<< /Type /Pages /Parent " + ref(top) + " /Kids [" + ref(first) + " " + ref(second) +
                         "] /Count 2 /Resources " + ref(resources) + " /CropBox [20 30 420 280] >>");
    pdf.define(first, "<< /Type /Page /Parent " + ref(node) + " /Contents " + ref(c1) + " >>");
    pdf.define(second, "<< /Type /Page /Parent " + ref(node) + " /Contents " + ref(c2) +
                           " /MediaBox [0 0 250 350] /Rotate 0 /CropBox [0 0 250 350] >>");
    pdf.define(third, "<< /Type /Page /Parent " + ref(top) + " /Contents " + ref(c3) + " >>");
    auto source = Document::fromBytes(pdf.build(catalog));
    CHECK_EQ(source->pageCount(), 3);
    CHECK_EQ(source->page(0).rotate, 90);

    std::string bytes;
    auto copy = extracted(*source, {0, 1, 2}, nullptr, &bytes);
    CHECK_EQ(warningsOf(*copy), std::string());
    for (int i = 0; i < 3; ++i) CHECK(samePage(*source, i, *copy, i));
    CHECK_EQ(copy->page(0).rotate, 90);
    CHECK_NEAR(copy->page(0).cropBox.x0, 20, 1e-9);
    CHECK_NEAR(copy->page(0).cropBox.height(), 250, 1e-9);
    CHECK_EQ(copy->page(1).rotate, 0);
    CHECK_NEAR(copy->page(1).cropBox.width(), 250, 1e-9);
    CHECK_NEAR(copy->page(2).cropBox.width(), 500, 1e-9);

    // Each page has them itself; the one node of the new tree gives nothing.
    const Object root = copy->get(copy->trailer(), "Root");
    const Object pages = copy->get(root.asDict(), "Pages");
    CHECK_EQ(pages.asDict().items().size(), size_t(3));  // /Type, /Kids, /Count
    for (int i = 0; i < 3; ++i) {
        const Dict& page = copy->page(i).dict.asDict();
        CHECK(page.has("MediaBox") && page.has("Resources") && page.has("Rotate"));
        CHECK_EQ(page.has("CropBox"), i < 2);
        CHECK_EQ(page.get("Parent").asRef().num, copy->trailer().get("Root").asRef().num + 1);
    }
    // Resources that two pages inherit together are one object for both.
    const Object r0 = copy->page(0).dict.asDict().get("Resources"), r1 = copy->page(1).dict.asDict().get("Resources");
    const Object r2 = copy->page(2).dict.asDict().get("Resources");
    CHECK(r0.isRef() && r1.isRef() && r0.asRef().num == r1.asRef().num);
    CHECK(r2.isRef() && r2.asRef().num != r0.asRef().num);
    CHECK_EQ(countOf(bytes, "/BaseFont /Courier"), size_t(2));

    // A page with no size anywhere is shown on US Letter, and the copy says so.
    ThreePages loose;
    auto unsized = Document::fromBytes(loose.build("", ""));
    CHECK_NEAR(unsized->page(1).mediaBox.height(), 792, 1e-9);
    auto sized = extracted(*unsized, {1});
    CHECK_EQ(warningsOf(*sized), std::string());
    CHECK(samePage(*unsized, 1, *sized, 0));
    CHECK_EQ(sized->page(0).dict.asDict().get("MediaBox").repr(), std::string("[0 0 612 792]"));
}

TEST(extract_leaves_the_other_pages_where_they_are) {
    // The first page has a link to the third, a link to itself, a note that
    // names its own page, and an entry that leads back up into the old tree.
    ThreePages file;
    const int toThird = file.pdf.add("<< /Type /Annot /Subtype /Link /Rect [10 10 90 30] /Dest [" + file.ref(file.page[2]) +
                                     " /XYZ 0 400 null] >>");
    const int toItself = file.pdf.add("<< /Type /Annot /Subtype /Link /Rect [10 40 90 60] /A << /S /GoTo /D [" +
                                      file.ref(file.page[0]) + " /Fit] >> >>");
    const int note = file.pdf.add("<< /Type /Annot /Subtype /Text /Rect [10 70 30 90] /Contents (a note) /P " +
                                  file.ref(file.page[0]) + " >>");
    const std::string whole = file.build("/Annots [" + file.ref(toThird) + " " + file.ref(toItself) + " " + file.ref(note) +
                                         "] /Up " + file.ref(file.tree) + " /Top " + file.ref(file.catalog));
    auto source = Document::fromBytes(whole);
    CHECK_EQ(source->pageCount(), 3);

    Extract counts;
    std::string bytes;
    auto copy = extracted(*source, {0}, &counts, &bytes);
    CHECK_EQ(copy->pageCount(), 1);
    CHECK_EQ(warningsOf(*copy), std::string());
    CHECK(samePage(*source, 0, *copy, 0));
    // The third page, the old tree and the old catalog did not come along.
    CHECK(!contains(bytes, "(third)") && !contains(bytes, "(second)"));
    CHECK_EQ(countOf(bytes, "/Type /Page "), size_t(1));
    CHECK_EQ(countOf(bytes, "/Type /Pages"), size_t(1));
    CHECK_EQ(countOf(bytes, "/Type /Catalog"), size_t(1));
    CHECK_EQ(counts.otherPages, 3);
    CHECK_EQ(counts.missing, 0);
    // catalog, tree, page, content, three annotations, the resources the
    // page inherited, and the font they name
    CHECK_EQ(counts.objects, 9);

    const Dict& page = copy->page(0).dict.asDict();
    const int pageNumber = copy->page(0).ref.num;
    const Object annots = copy->get(page, "Annots");
    CHECK_EQ(annots.asArray().size(), size_t(3));
    // The link out of the copy leads nowhere; the rest of it is as it was.
    const Object out = copy->resolve(annots.asArray()[0]);
    CHECK(out.asDict().get("Dest").asArray().size() == 5 && out.asDict().get("Dest").asArray()[0].isNull());
    CHECK(out.asDict().get("Dest").asArray()[1].isName("XYZ"));
    CHECK_EQ(out.asDict().get("Rect").asArray()[2].asInt(), int64_t(90));
    // What names the page itself names the page of the copy.
    const Object in = copy->resolve(annots.asArray()[1]);
    CHECK_EQ(copy->get(in.asDict(), "A").asDict().get("D").asArray()[0].asRef().num, pageNumber);
    CHECK_EQ(copy->resolve(annots.asArray()[2]).asDict().get("P").asRef().num, pageNumber);
    CHECK(page.get("Up").isNull() && page.get("Top").isNull());

    // With the third page taken as well, the link leads to it.
    auto both = extracted(*source, {2, 0}, &counts);
    CHECK_EQ(counts.otherPages, 2);
    const Object link = both->resolve(both->get(both->page(1).dict.asDict(), "Annots").asArray()[0]);
    CHECK_EQ(link.asDict().get("Dest").asArray()[0].asRef().num, both->page(0).ref.num);
    CHECK(contains(textOf(*both, 0), "third"));
}

TEST(extract_writes_every_kind_of_value_as_it_was) {
    ThreePages file;
    const int shared = file.pdf.add("[1 2 << /Deep [(x) /y] >>]");
    std::string binary = "(";
    for (int c = 0; c < 256; ++c) {
        if (c == '(' || c == ')' || c == '\\') binary += '\\';
        binary += static_cast<char>(c);
    }
    binary += ")";
    const std::string odd =
        "/Odd << /Numbers [0 -7 2147483648 -9007199254740993 0.5 -.25 4. 0.000001234 123456.789 -0.0 3.14159265358979 72.27 100.0] "
        "/Flags [true false null] "
        "/Names [/A#20B /Hash#23 /Paren#28#29 /Sl#2Fash /#C3#A9 /] "
        "/A#20key (with a space in its key) "
        "/Text [(plain) (par(en)s \\( \\) and a back\\\\slash) (line\\nbreak\\rreturn\\ttab) () <> <48656C6C6F> " +
        binary + "] /Shared " + file.ref(shared) + " /Twice " + file.ref(shared) + " /Empty << >> /None [] >>";
    // A picture packed with a filter that minipdf cannot undo, its data any
    // bytes at all, among them the word that ends a stream.
    const std::string pixels = noise(700, 7) + "\nendstream\nendobj\n" + noise(300, 8);
    const int picture = file.pdf.addStream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ColorSpace /DeviceRGB "
                                           "/BitsPerComponent 8 /Filter /DCTDecode",
                                           pixels);
    auto source = Document::fromBytes(file.build(odd + " /Picture " + file.ref(picture)));
    const Object before = source->get(source->page(0).dict.asDict(), "Odd");
    CHECK_EQ(before.asDict().get("Names").asArray()[0].asName(), std::string("A B"));
    CHECK_EQ(before.asDict().get("Text").asArray()[6].asString().size(), size_t(256));

    std::string bytes;
    auto copy = extracted(*source, {0}, nullptr, &bytes);
    CHECK_EQ(warningsOf(*copy), std::string());
    const Object after = copy->get(copy->page(0).dict.asDict(), "Odd");
    CHECK(sameValue(*source, before, *copy, after));
    CHECK(after.asDict().has("A key"));
    // An object that is named twice is written once.
    CHECK(after.asDict().get("Shared").isRef());
    CHECK_EQ(after.asDict().get("Shared").asRef().num, after.asDict().get("Twice").asRef().num);
    // Numbers are written with the digits they had: whole ones whole, the
    // others with a point, none with an exponent, which PDF does not have.
    CHECK(contains(bytes, "/Numbers [0 -7 2147483648 -9007199254740993 0.5 -0.25 4.0 0.000001234 123456.789 0.0 "
                          "3.1415926535898 72.27 100.0]"));
    CHECK(contains(bytes, "/Names [/A#20B /Hash#23 /Paren#28#29 /Sl#2Fash /#C3#A9 /]"));
    CHECK(contains(bytes, "(par\\(en\\)s \\( \\) and a back\\\\slash) <6C696E650A627265616B0D72657475726E09746162> () () (Hello)"));

    const Object copied = copy->get(copy->page(0).dict.asDict(), "Picture");
    std::string storage;
    CHECK(copied.isStream() && copy->storedData(copied, storage) == pixels);
    CHECK(copied.asDict().get("Filter").isName("DCTDecode"));

    // And the whole page, with everything it leads to, is the same but for
    // the tree it hangs from.
    for (const auto& [key, value] : source->page(0).dict.asDict().items()) {
        if (key != "Parent") CHECK(sameValue(*source, value, *copy, copy->page(0).dict.asDict().get(key)));
    }
}

TEST(extract_from_damaged_files) {
    const std::string good = book([](Writer& w) { w.pageObjectFirst = true; });
    auto sound = Document::fromBytes(good);
    auto contentOf = [&](int pageIndex) { return sound->page(pageIndex).dict.asDict().get("Contents").asRef().num; };

    // A page whose object is gone cannot be copied, and nothing is given:
    // the copy would have an empty page where the source says why it has none.
    {
        auto doc = Document::fromBytes(pdfwriter::blankOut(good, sound->page(4).ref.num));
        CHECK_EQ(doc->pageCount(), 10);
        CHECK(!doc->page(4).error.empty());
        std::string why;
        try {
            extractPages(*doc, {3, 4, 5});
        } catch (const PdfError& e) {
            why = e.what();
        }
        CHECK(why.find("page 5 cannot be copied: ") == 0);
        CHECK(contains(why, doc->page(4).error));
        // Its neighbours can.
        auto copy = extracted(*doc, {3, 5});
        CHECK(samePage(*sound, 3, *copy, 0));
        CHECK(samePage(*sound, 5, *copy, 1));
    }

    // A page whose content is gone is copied as it is, and is in the copy
    // what it is in the source: a page that says its content is missing.
    {
        auto doc = Document::fromBytes(pdfwriter::blankOut(good, contentOf(4)));
        Extract counts;
        auto copy = extracted(*doc, {3, 4}, &counts);
        CHECK_EQ(counts.missing, 1);
        CHECK_EQ(copy->pageCount(), 2);
        CHECK(samePage(*sound, 3, *copy, 0));
        CHECK(!interpretPage(*doc, 4).error.empty());
        CHECK(copy->page(1).dict.asDict().has("Contents"));
        CHECK(copy->page(1).dict.asDict().get("Contents").isNull());
    }

    // A file that has lost its table gives a file that has one.
    {
        auto doc = Document::fromBytes(pdfwriter::withoutTrailer(good));
        CHECK(doc->rebuilt());
        auto copy = extracted(*doc, {8, 9});
        CHECK(!copy->rebuilt());
        CHECK_EQ(warningsOf(*copy), std::string());
        CHECK(samePage(*sound, 8, *copy, 0));
        CHECK(samePage(*sound, 9, *copy, 1));
    }

    // A file cut off inside the content of its last page: the copy has what
    // is left of that content, says how much, and shows what the source shows.
    {
        auto doc = Document::fromBytes(pdfwriter::cutOffInside(good, contentOf(9)));
        CHECK_EQ(doc->pageCount(), 10);
        const std::string left = textOf(*doc, 9);
        CHECK(contains(left, "Leaf 10"));
        Extract counts;
        auto copy = extracted(*doc, {8, 9}, &counts);
        CHECK_EQ(counts.cutOff, 1);
        CHECK(!copy->rebuilt());
        CHECK(samePage(*sound, 8, *copy, 0));
        CHECK_EQ(textOf(*copy, 1), left);
        const Object content = copy->get(copy->page(1).dict.asDict(), "Contents");
        CHECK(content.isStream() && !content.asStream()->cutOff);
    }

    // Stream lengths that are wrong in the source are right in the copy.
    {
        ThreePages file;
        std::string bytes = file.build("");
        const std::string length = "/Length 3";
        CHECK_EQ(countOf(bytes, length), size_t(3));
        for (size_t at = bytes.find(length); at != std::string::npos; at = bytes.find(length, at + 1)) bytes[at + 8] = '1';
        auto doc = Document::fromBytes(bytes);
        auto copy = extracted(*doc, {0, 2});
        CHECK(contains(textOf(*copy, 0), "first") && contains(textOf(*copy, 1), "third"));
        CHECK(!doc->warnings().empty());
        CHECK_EQ(warningsOf(*copy), std::string());
    }

    // A reference that leads nowhere is counted and left empty.
    {
        ThreePages file;
        auto doc = Document::fromBytes(file.build("/Gone 99 0 R /AlsoGone [99 0 R 0 0 R]"));
        Extract counts;
        auto copy = extracted(*doc, {0}, &counts);
        CHECK_EQ(counts.missing, 3);
        CHECK(copy->page(0).dict.asDict().has("Gone") && copy->page(0).dict.asDict().get("Gone").isNull());
        CHECK_EQ(warningsOf(*copy), std::string());
    }
}

TEST(extract_from_randomly_damaged_files) {
    // Whatever the source is, taking pages from it may only finish or say
    // why not, and what it gives is a file with a table and those pages.
    const std::string good = book([](Writer& w) {
        w.pagesPerNode = 3;
        w.indirectLength = true;
    });
    uint64_t state = 20261210;
    auto next = [&] {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(state >> 33);
    };
    int opened = 0, copied = 0;
    for (int round = 0; round < 4000; ++round) {
        std::string bytes = good;
        const int edits = 1 + static_cast<int>(next() % 4);
        for (int e = 0; e < edits; ++e) {
            const size_t at = next() % bytes.size();
            switch (next() % (round % 4 == 0 ? 5 : 3)) {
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
        std::vector<int> pages;
        for (int i = 0; i < doc->pageCount() && i < 12; ++i) {
            if (doc->page(i).error.empty() && next() % 2) pages.push_back(i);
        }
        if (pages.empty()) continue;
        try {
            const Extract extract = extractPages(*doc, pages);
            auto copy = Document::fromBytes(extract.bytes);
            if (copy->rebuilt() || copy->pageCount() != static_cast<int>(pages.size()) ||
                copy->objectsInUse() != extract.objects) {
                testing::fail(__FILE__, __LINE__, "round " + std::to_string(round) + ": the copy is not a sound file\n" +
                                                      warningsOf(*copy));
                break;
            }
            for (int i = 0; i < copy->pageCount(); ++i) {
                if (!copy->page(i).error.empty()) {
                    testing::fail(__FILE__, __LINE__, "round " + std::to_string(round) + ": " + copy->page(i).error);
                }
                // A page that the source shows is shown the same by the copy.
                const std::string before = textOf(*doc, pages[static_cast<size_t>(i)]);
                if (before.compare(0, 6, "error:") != 0 && textOf(*copy, i) != before) {
                    testing::fail(__FILE__, __LINE__, "round " + std::to_string(round) + ": page " + std::to_string(i + 1) +
                                                          " of the copy reads differently");
                }
            }
            ++copied;
        } catch (const PdfError& e) {
            testing::fail(__FILE__, __LINE__, "round " + std::to_string(round) + ": " + e.what());
        }
    }
    CHECK(opened > 2000);
    CHECK(copied > 1500);
}

TEST(extract_in_a_script) {
    TempFile file("extract_book.pdf", book());
    const std::string part = tempPath("extract_part.pdf");
    std::remove(part.c_str());
    const std::string open = "open " + file.path + "; ";

    ScriptResult r = script(open + "extract 3-7 " + part);
    CHECK(r.ok);
    const std::string bytes = fileBytes(part);
    CHECK_EQ(r.out, "wrote " + part + ": 5 pages (3-7 of 10), 16 objects, " + std::to_string(bytes.size()) + " bytes\n");
    {
        auto source = Document::fromBytes(book());
        auto copy = Document::open(part);
        CHECK_EQ(copy->pageCount(), 5);
        for (int i = 0; i < 5; ++i) CHECK(samePage(*source, 2 + i, *copy, i));
    }
    // The copy opens in the viewer like any file, and the open file is still
    // the book afterwards.
    r = script(open + "extract 10,1 " + part + "; page 10; text; open " + part + "; info; text; last; text");
    CHECK(r.ok);
    CHECK(contains(r.out, "pages     2\n") && contains(r.out, "warnings  none"));
    CHECK_EQ(countOf(r.out, "Leaf 10\n"), size_t(2));
    CHECK_EQ(countOf(r.out, "Leaf 1\n"), size_t(1));

    // What it left out is said.
    {
        ThreePages linked;
        const int link = linked.pdf.add("<< /Type /Annot /Subtype /Link /Rect [0 0 9 9] /Dest [" + linked.ref(linked.page[1]) +
                                        " /Fit] >>");
        TempFile source("extract_linked.pdf", linked.build("/Annots [" + linked.ref(link) + "] /Gone 77 0 R"));
        r = script("open " + source.path + "; extract 1 " + part);
        CHECK(r.ok);
        CHECK(contains(r.out, "1 page (1 of 3), 7 objects"));
        CHECK(contains(r.out, "\n  left empty: 1 reference to a page that was not taken\n"));
        CHECK(contains(r.out, "\n  left empty: 1 reference to an object that is not in the file or cannot be read\n"));
    }

    // The file that is open is not written over, by whatever name.
    const std::string before = fileBytes(file.path);
    r = script(open + "extract 1-2 " + file.path);
    CHECK(!r.ok && contains(r.error, "is the file that is open"));
    const std::string alias = tempPath("extract_alias.pdf");
    std::remove(alias.c_str());
    std::error_code ignored;
    std::filesystem::create_symlink(file.path, alias, ignored);
    r = script(open + "extract 1-2 " + alias);
    CHECK(!r.ok && contains(r.error, "is the file that is open"));
    std::remove(alias.c_str());
    CHECK(fileBytes(file.path) == before);

    // Mistakes say what is wrong and write nothing.
    std::remove(part.c_str());
    r = script(open + "extract 3-7");
    CHECK(!r.ok && r.error == "extract: expected \"extract PAGES FILE\"");
    r = script(open + "extract " + part + " 3-7");
    CHECK(!r.ok && contains(r.error, "extract: the pages are given as in"));
    r = script(open + "extract 8-11 " + part);
    CHECK(!r.ok && r.error == "extract: there is no page 11; the file has 10");
    r = script("extract 1 " + part);
    CHECK(!r.ok && contains(r.error, "no file is open"));
    r = script(open + "extract 1 " + tempPath("no_such_folder/part.pdf"));
    CHECK(!r.ok && r.error.find("extract: cannot write " + tempPath("no_such_folder/part.pdf") + ": ") == 0);
    {
        auto sound = Document::fromBytes(book());
        TempFile damaged("extract_damaged.pdf", pdfwriter::blankOut(book(), sound->page(4).ref.num));
        r = script("open " + damaged.path + "; extract 4-6 " + part);
        CHECK(!r.ok && r.error.find("extract: page 5 cannot be copied: ") == 0);
    }
    CHECK(!std::filesystem::exists(part));
}

TEST(script_text_of_a_list_of_pages) {
    TempFile file("text_pages_book.pdf", book());
    const std::string open = "open " + file.path + "; ";

    // A list prints what going to each page and asking for its text prints.
    const std::string three = script(open + "page 3; text; next; text; next; text").out;
    CHECK(contains(three, "Leaf 3\n") && contains(three, "Leaf 5\n"));
    CHECK_EQ(script(open + "text 3-5").out, three);
    CHECK_EQ(script(open + "text 3,4-5").out, three);
    CHECK_EQ(script(open + "text 7").out, script(open + "page 7; text").out);
    // In the order of the list.
    CHECK_EQ(script(open + "text 7,1").out, script(open + "page 7; text; page 1; text").out);
    // All of it, in one command.
    ScriptResult r = script(open + "text 1-10");
    CHECK(r.ok);
    for (int i = 1; i <= 10; ++i) CHECK_EQ(countOf(r.out, "Leaf " + std::to_string(i) + "\n"), size_t(1));

    // The current page is not moved by it, and without a list it is still
    // the one whose text is printed.
    CHECK_EQ(script(open + "page 2; text 5-6; text").out, script(open + "text 5-6; page 2; text").out);
    CHECK_EQ(script(open + "text").out, script(open + "text 1").out);

    r = script(open + "text 9-12");
    CHECK(!r.ok && r.error == "text: there is no page 12; the file has 10" && r.out.empty());
    r = script(open + "text 1 2");
    CHECK(!r.ok && r.error == "text: expected \"text [PAGES]\"");
    r = script(open + "text all");
    CHECK(!r.ok && contains(r.error, "text: the pages are given as in"));

    // A page that cannot be shown ends it there, with the pages before it
    // printed, as it ends the commands one by one.
    auto sound = Document::fromBytes(book());
    const int content = sound->page(4).dict.asDict().get("Contents").asRef().num;
    TempFile damaged("text_pages_damaged.pdf", pdfwriter::blankOut(book(), content));
    r = script("open " + damaged.path + "; text 4-6");
    CHECK(!r.ok && r.error.find("text: page 5 cannot be shown: ") == 0);
    CHECK(contains(r.out, "Leaf 4\n") && !contains(r.out, "Leaf 6\n"));
    const ScriptResult chain = script("open " + damaged.path + "; page 4; text; next; text; next; text");
    CHECK_EQ(r.out, chain.out);
    CHECK_EQ(r.error, chain.error);
}

TEST(script_save_of_a_list_of_pages) {
    TempFile file("save_pages_book.pdf", book());
    const std::string open = "open " + file.path + "; resize 300 400; ";
    const std::string pics = tempPath("save_pages.ppm"), single = tempPath("save_pages_single.ppm");
    auto numbered = [](int n) { return tempPath(std::string("save_pages-") + (n < 10 ? "0" : "") + std::to_string(n) + ".ppm"); };
    auto removeAll = [&] {
        for (int n = 1; n <= 10; ++n) std::remove(numbered(n).c_str());
        std::remove(single.c_str());
        std::remove(pics.c_str());
    };
    removeAll();

    // One file for each page, named by the page, each the picture that going
    // to the page and saving it gives: here at a DPI.
    ScriptResult r = script(open + "save 3-5 " + pics + " 40");
    CHECK(r.ok);
    CHECK_EQ(r.out, "wrote " + numbered(3) + ": page 3, 340 x 440 pixels\n" +
                        "wrote " + numbered(4) + ": page 4, 233 x 331 pixels\n" +
                        "wrote " + numbered(5) + ": page 5, 340 x 440 pixels\n");
    CHECK(!std::filesystem::exists(pics) && !std::filesystem::exists(numbered(2)) && !std::filesystem::exists(numbered(6)));
    for (int n = 3; n <= 5; ++n) {
        CHECK(script(open + "page " + std::to_string(n) + "; save " + single + " 40").ok);
        CHECK(!fileBytes(single).empty() && fileBytes(numbered(n)) == fileBytes(single));
    }
    removeAll();

    // At the size the window shows each page, with the pages fitted to the
    // width (one scale for all) and each fitted whole (a scale of its own):
    // the narrow page, the turned one and the cropped one among them.
    for (const char* zoom : {"zoom width; ", "zoom page; "}) {
        r = script(open + zoom + "save 7,4,6 " + pics);
        CHECK(r.ok);
        CHECK(r.out.find("wrote " + numbered(7) + ": page 7, ") == 0);
        for (int n : {4, 6, 7}) {
            CHECK(script(open + zoom + "page " + std::to_string(n) + "; save " + single).ok);
            CHECK(!fileBytes(single).empty() && fileBytes(numbered(n)) == fileBytes(single));
        }
        removeAll();
    }

    // The current page is where it was, and is still what save without a
    // list saves; a number after the file is still the DPI.
    r = script(open + "page 2; save 9 " + pics + " 20; text; save " + single + " 20");
    CHECK(r.ok && contains(r.out, "Leaf 2\n") && !contains(r.out, "Leaf 9\n"));
    const std::string second = fileBytes(single);
    CHECK(script(open + "page 2; save " + single + " 20").ok);
    CHECK(!second.empty() && fileBytes(single) == second);
    CHECK(fileBytes(numbered(9)) != second);
    removeAll();

    // The number goes before the ending of the name, with as many digits as
    // the last page has; a name without an ending gets it at its end, and is
    // a PNG like any name that does not end in .ppm.
    const std::string plain = tempPath("save_pages.d/pic"), dotted = tempPath("save_pages.d/pic.v2.png");
    std::filesystem::create_directory(tempPath("save_pages.d"));
    r = script(open + "save 10,1 " + plain + " 20; save 8 " + dotted + " 20");
    CHECK(r.ok);
    CHECK(fileBytes(plain + "-10").compare(1, 3, "PNG") == 0 && fileBytes(plain + "-01").compare(1, 3, "PNG") == 0);
    CHECK(fileBytes(tempPath("save_pages.d/pic.v2-08.png")).compare(1, 3, "PNG") == 0);
    std::filesystem::remove_all(tempPath("save_pages.d"));

    // Mistakes say what is wrong and write nothing.
    r = script(open + "save 9-12 " + pics);
    CHECK(!r.ok && r.error == "save: there is no page 12; the file has 10" && r.out.empty());
    r = script(open + "save 2-1 " + pics);
    CHECK(!r.ok && r.error == "save: the pages 2-1 run backwards");
    for (const char* bad : {"save", "save 1 2 3 4", "save a.ppm b.ppm", "save 1-2 a.ppm x", "save 1-2 a.ppm 5", "save 1-2 a.ppm 0",
                            "save a.ppm 0", "save a.ppm 5000"}) {
        r = script(open + bad);
        CHECK(!r.ok && r.error == "save: expected \"save [PAGES] FILE [DPI]\"");
    }
    r = script(open + "save 1-2 " + tempPath("no_such_folder/x.ppm") + " 20");
    CHECK(!r.ok && r.error.find("save: cannot write " + tempPath("no_such_folder/x-01.ppm") + ": ") == 0);
    for (int n = 1; n <= 10; ++n) CHECK(!std::filesystem::exists(numbered(n)));

    // A page that cannot be shown ends it there, with the pictures of the
    // pages before it written.
    auto sound = Document::fromBytes(book());
    const int content = sound->page(4).dict.asDict().get("Contents").asRef().num;
    TempFile damaged("save_pages_damaged.pdf", pdfwriter::blankOut(book(), content));
    r = script("open " + damaged.path + "; save 4-6 " + pics + " 20");
    CHECK(!r.ok && r.error.find("save: page 5 cannot be shown: ") == 0);
    CHECK_EQ(countOf(r.out, "wrote "), size_t(1));
    CHECK(std::filesystem::exists(numbered(4)) && !std::filesystem::exists(numbered(5)) && !std::filesystem::exists(numbered(6)));
    removeAll();
}
