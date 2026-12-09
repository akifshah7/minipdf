#include <chrono>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "app/script.h"
#include "check.h"
#include "helpers.h"
#include "pdf/error.h"
#include "pdf/repair.h"
#include "pdf/text.h"
#include "render/renderer.h"
#include "view/viewer.h"

using namespace minipdf;
using namespace minipdf::pdf;
using pdfwriter::RawPdf;
using pdfwriter::Writer;

namespace {

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

bool anyWarning(const Document& doc, const std::string& needle) {
    for (const std::string& w : doc.warnings()) {
        if (contains(w, needle)) return true;
    }
    return false;
}

bool anyWarning(const PageContent& c, const std::string& needle) {
    for (const std::string& w : c.warnings) {
        if (contains(w, needle)) return true;
    }
    return false;
}

// Four pages with a title, each with a heading and a paragraph.
Writer& fill(Writer& w) {
    w.setInfo("Repair sample", "test");
    for (int i = 1; i <= 4; ++i) {
        pdfwriter::Page& p = w.addPage(i == 3 ? 500 : 612, 792);
        p.font("Helvetica-Bold", 20).text(72, 700, "Page " + std::to_string(i));
        p.font("Times-Roman", 11).paragraph(72, 670, 300, 14,
                                            "Some running text for page " + std::to_string(i) +
                                                ", long enough to wrap onto several lines of the page so that "
                                                "a cut through the middle of it leaves some lines and loses others.");
    }
    return w;
}

std::string sample() {
    Writer w;
    return fill(w).build();
}

std::vector<std::string> pageTexts(Document& doc) {
    std::vector<std::string> out;
    for (int i = 0; i < doc.pageCount(); ++i) {
        PageContent c = interpretPage(doc, i);
        out.push_back(c.error.empty() ? extractText(c.list) : "error: " + c.error);
    }
    return out;
}

std::string pageText(Document& doc, int index) { return pageTexts(doc)[static_cast<size_t>(index)]; }

// True when the damaged file reads exactly as the sound one does.
bool readsLike(Document& damaged, const std::string& good) {
    auto sound = Document::fromBytes(good);
    if (damaged.pageCount() != sound->pageCount()) return false;
    for (int i = 0; i < sound->pageCount(); ++i) {
        if (damaged.page(i).mediaBox.width() != sound->page(i).mediaBox.width()) return false;
    }
    return pageTexts(damaged) == pageTexts(*sound);
}

int contentObject(const std::string& pdf, int pageIndex) {
    auto doc = Document::fromBytes(pdf);
    return doc->page(pageIndex).dict.asDict().get("Contents").asRef().num;
}

std::string pageWithContents(const std::string& contentsEntry, const std::vector<std::string>& streams) {
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add(std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] ") + contentsEntry +
            " /Resources << /Font << " + standardFonts() + ">> >> >>");
    for (const std::string& s : streams) pdf.addStream("", s);
    return pdf.build(catalog);
}

struct TempFile {
    std::string path;
    TempFile(const std::string& name, const std::string& bytes) : path(tempPath(name)) {
        std::ofstream(path, std::ios::binary) << bytes;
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

// Pixels of a frame that are neither the window background nor paper.
long inkOnFrame(const Pixmap& frame) {
    long n = 0;
    for (uint32_t v : frame.px) n += (v != 0xFF50545A && v != 0xFFFFFFFF && v != 0xFF2B2D30) ? 1 : 0;
    return n;
}

}  // namespace

TEST(repair_table_offsets_that_are_off) {
    const std::string good = sample();
    for (int by : {7, -3, 1, 40}) {
        auto doc = Document::fromBytes(pdfwriter::shiftOffsets(good, by));
        CHECK(readsLike(*doc, good));
        CHECK_EQ(doc->info("Title"), std::string("Repair sample"));
        // The table was readable, so it was corrected rather than replaced.
        CHECK(!doc->rebuilt());
        CHECK_EQ(doc->xrefSections(), 1);
        CHECK(anyWarning(*doc, "objects are not where the cross-reference data says; found all of them"));
        CHECK_EQ(doc->warnings().size(), size_t(1));
    }
    // Offsets past the end of the file leave nothing to go on but the file.
    auto far = Document::fromBytes(pdfwriter::shiftOffsets(good, 5000000));
    CHECK(readsLike(*far, good));
    CHECK(far->rebuilt());
}

TEST(repair_one_offset_that_is_off) {
    const std::string good = sample();
    auto sound = Document::fromBytes(good);
    const int wanted = contentObject(good, 2);
    // Rewrite one table entry so that it points a few bytes early.
    std::string bytes = good;
    char entry[32];
    std::snprintf(entry, sizeof entry, "%010zu 00000 n \n", pdfwriter::objectStart(good, wanted));
    const size_t at = bytes.rfind(entry);
    CHECK(at != std::string::npos);
    std::snprintf(entry, sizeof entry, "%010zu", pdfwriter::objectStart(good, wanted) - 5);
    bytes.replace(at, 10, entry);

    auto doc = Document::fromBytes(bytes);
    CHECK(doc->warnings().empty());   // nothing has needed the object yet
    CHECK(readsLike(*doc, good));
    CHECK(anyWarning(*doc, "1 object is not where the cross-reference data says; found it by reading"));
    CHECK(!doc->rebuilt());
}

TEST(repair_bytes_added_or_lost_inside_the_file) {
    const std::string good = sample();
    const size_t afterHeader = good.find('\n') + 1;
    // A line added near the start moves everything, startxref's target included.
    std::string added = good;
    added.insert(afterHeader, "% a line added on the way here\n");
    auto doc = Document::fromBytes(added);
    CHECK(readsLike(*doc, good));
    CHECK(doc->rebuilt());
    CHECK(anyWarning(*doc, "the cross-reference data cannot be used ("));
    CHECK(anyWarning(*doc, "by reading through the file instead"));
    CHECK_EQ(doc->info("Title"), std::string("Repair sample"));   // from the trailer, which is still there

    // Line ends changed from LF to CR LF, as a text-mode transfer does.
    std::string crlf;
    for (char c : good) {
        if (c == '\n') crlf += '\r';
        crlf += c;
    }
    auto converted = Document::fromBytes(crlf);
    CHECK_EQ(converted->pageCount(), 4);
    CHECK(contains(pageText(*converted, 3), "Page 4"));
}

TEST(repair_missing_table_and_trailer) {
    const std::string good = sample();
    // Nothing after the last object.
    auto bare = Document::fromBytes(pdfwriter::withoutTrailer(good));
    CHECK(readsLike(*bare, good));
    CHECK(bare->rebuilt());
    CHECK(anyWarning(*bare, "no startxref marker"));
    // With no trailer to name them, the catalog and the document information
    // are known by what they hold.
    CHECK_EQ(bare->info("Title"), std::string("Repair sample"));
    CHECK(bare->trailer().get("Root").isRef());

    // The table gone but the trailer and startxref left behind.
    std::string noTable = good;
    const size_t table = noTable.rfind("\nxref\n") + 1, trailer = noTable.rfind("trailer");
    noTable.erase(table, trailer - table);
    auto doc = Document::fromBytes(noTable);
    CHECK(readsLike(*doc, good));
    CHECK(doc->rebuilt());

    // The table full of junk.
    std::string junk = good;
    for (size_t i = table + 12; i < trailer; i += 3) junk[i] = 'x';
    auto fromJunk = Document::fromBytes(junk);
    CHECK(readsLike(*fromJunk, good));
    CHECK(anyWarning(*fromJunk, "the cross-reference table is damaged"));

    // startxref pointing nowhere, and a trailer that names no catalog.
    std::string nowhere = good;
    nowhere.replace(nowhere.rfind("startxref"), std::string::npos, "startxref\n99999999\n%%EOF\n");
    CHECK(readsLike(*Document::fromBytes(nowhere), good));
    std::string noRoot = good;
    noRoot.replace(noRoot.rfind("/Root"), 5, "/Toor");
    auto rootless = Document::fromBytes(noRoot);
    CHECK(readsLike(*rootless, good));
    CHECK(anyWarning(*rootless, "it does not lead to the document catalog"));
}

TEST(repair_newest_copy_of_an_object_wins) {
    Writer w;
    w.addPage().font("Helvetica", 12).text(72, 700, "old text");
    std::string bytes = w.build();
    const int contents = contentObject(bytes, 0);
    // An update appended to the file, and then the end of the file lost.
    const std::string content = "BT /F1 12 Tf 72 700 Td (new text) Tj ET";
    bytes += std::to_string(contents) + " 0 obj\n<< /Length " + std::to_string(content.size()) + " >>\nstream\n" +
             content + "\nendstream\nendobj\n";
    auto doc = Document::fromBytes(bytes);
    CHECK(doc->rebuilt() == false);   // the first table still reads, and says the old object
    CHECK_EQ(pageText(*doc, 0), std::string("old text\n"));
    auto rebuilt = Document::fromBytes(pdfwriter::withoutTrailer(bytes) + bytes.substr(bytes.rfind("%%EOF\n") + 6));
    CHECK(rebuilt->rebuilt());
    CHECK_EQ(pageText(*rebuilt, 0), std::string("new text\n"));
}

TEST(repair_update_that_is_cut_off_goes_back_to_the_copy_before) {
    Writer w;
    w.addPage().font("Helvetica", 12).text(72, 700, "old text");
    w.addPage().font("Helvetica", 12).text(72, 700, "second page");
    const std::string good = w.build();
    const int page = Document::fromBytes(good)->page(0).ref.num, contents = contentObject(good, 0);
    const std::string base = pdfwriter::withoutTrailer(good);

    // The pieces of an update that changes the first page: its content
    // written again under the same number or under a new one, and its page
    // object written again to name the new one.
    auto stream = [](int num, const std::string& text) {
        const std::string content = "BT /F1 12 Tf 72 700 Td (" + text + ") Tj ET";
        return std::to_string(num) + " 0 obj\n<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content +
               "\nendstream\nendobj\n";
    };
    const int added = 90;
    std::string newPage = good.substr(pdfwriter::objectStart(good, page),
                                      pdfwriter::objectEnd(good, page) - pdfwriter::objectStart(good, page));
    const std::string oldEntry = "/Contents " + std::to_string(contents) + " 0 R";
    newPage.replace(newPage.find(oldEntry), oldEntry.size(), "/Contents " + std::to_string(added) + " 0 R");
    const std::string newContent = stream(added, "new text"), sameNumber = stream(contents, "new text");
    const std::string note = "the newest version of this page in the file cannot be read whole; this is the one before it";

    struct Case {
        std::string bytes;
        const char* text;
        std::string warning;   // of the document; empty when the newest copies are all whole
    };
    const std::string number = std::to_string(page), cutOff = " is cut off where the file ends; the copy before it is used";
    const std::vector<Case> cases = {
        // The whole update, without its table: the page is the new one.
        {base + newContent + newPage, "new text\n", ""},
        {base + sameNumber, "new text\n", ""},
        // Cut inside the new page object, and right after its header.
        {base + newContent + newPage.substr(0, newPage.size() / 2), "old text\n",
         "object " + number + ": its newest copy in the file" + cutOff},
        {base + newContent + newPage.substr(0, newPage.find("obj") + 3), "old text\n",
         "object " + number + ": its newest copy in the file" + cutOff},
        // Cut inside the new content, written under the old number.
        {base + sameNumber.substr(0, sameNumber.find("(new") + 3), "old text\n",
         "object " + std::to_string(contents) + ": its newest copy in the file" + cutOff},
        // The new page object is whole and the content it names is cut.
        {base + newPage + newContent.substr(0, newContent.find("(new") + 3), "old text\n",
         "object " + number + ": its newest copy in the file has content (object 90) that is cut off where the file "
                              "ends; the copy before it is used"},
        // With the first table still in the file, and enough after it to be out of its reach.
        {good + std::string(3000, '\n') + newContent + newPage.substr(0, newPage.size() / 2), "old text\n",
         "object " + number + ": its newest copy in the file" + cutOff},
    };
    for (const Case& c : cases) {
        auto doc = Document::fromBytes(c.bytes);
        CHECK(doc->rebuilt());
        CHECK_EQ(doc->pageCount(), 2);
        PageContent first = interpretPage(*doc, 0);
        CHECK(first.error.empty());
        CHECK(first.damage.empty());
        CHECK_EQ(extractText(first.list), std::string(c.text));
        CHECK_EQ(first.earlier, c.warning.empty() ? std::string() : note);
        CHECK_EQ(anyWarning(first, note), !c.warning.empty());
        CHECK_EQ(anyWarning(*doc, "the copy before it is used"), !c.warning.empty());
        if (!c.warning.empty()) CHECK(anyWarning(*doc, c.warning));
        CHECK_EQ(doc->earlierCopyUsed(page) || doc->earlierCopyUsed(contents), !c.warning.empty());
        // The other page is as it was and says nothing.
        PageContent second = interpretPage(*doc, 1);
        CHECK_EQ(extractText(second.list), std::string("second page\n"));
        CHECK(second.earlier.empty() && second.warnings.empty());
    }

    // A page that was blank before is blank again, and that is no failure.
    RawPdf blank;
    const int catalog = blank.add("<< /Type /Catalog /Pages 2 0 R >>");
    blank.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    blank.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 300] >>");
    auto wasBlank = Document::fromBytes(pdfwriter::withoutTrailer(blank.build(catalog)) +
                                        "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 300] /Conte");
    PageContent empty = interpretPage(*wasBlank, 0);
    CHECK(empty.error.empty());
    CHECK(empty.list.order.empty());
    CHECK_EQ(empty.earlier, note);

    // In the window the page has a strip that says so; it is not called damaged.
    TempFile file("viewer_earlier_copy.pdf", cases[2].bytes);
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(400, 500);
    CHECK_EQ(v.frame().at(0, 499), 0xFF9A2A2Au);
    CHECK_EQ(v.title(), std::string("viewer_earlier_copy.pdf - page 1 of 2 - minipdf"));
    v.goToPage(1);
    CHECK(v.frame().at(0, 499) != 0xFF9A2A2Au);
    ScriptResult r = script("open " + file.path + "; dump; text; find old");
    CHECK(r.ok);
    CHECK(contains(r.out, "  warnings   " + note + "\n"));
    CHECK(contains(r.out, "old text\n"));
}

TEST(repair_update_cut_off_inside_an_object_stream_goes_back_too) {
    const std::string fonts = std::string("/Resources << /Font << ") + standardFonts() + ">> >>";
    auto content = [](const std::string& text) { return "BT /F1 12 Tf 72 700 Td (" + text + ") Tj ET"; };
    RawPdf old;
    const int catalog = old.add("<< /Type /Catalog /Pages 2 0 R >>");
    old.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    old.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R " + fonts + " >>");
    old.addStream("", content("old text"));
    const std::string base = pdfwriter::withoutTrailer(old.build(catalog));

    // The update as a newer program writes it: the changed page object in an
    // object stream (number 6, with the catalog and the page tree as they
    // were), and the new content next to it.
    RawPdf update;
    update.add("<< /Type /Catalog /Pages 2 0 R >>");
    update.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    update.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 5 0 R " + fonts + " >>");
    update.addStream("", content("old text"));
    update.addStream("", content("new text"));
    for (bool compressed : {true, false}) {
        pdfwriter::Layout layout;
        layout.objectStreams = true;
        layout.compressStructure = compressed;
        const std::string packed = update.build(1, "", layout);
        auto piece = [&](int num) {
            return packed.substr(pdfwriter::objectStart(packed, num),
                                 pdfwriter::objectEnd(packed, num) - pdfwriter::objectStart(packed, num));
        };
        const std::string newContent = piece(5), objects = piece(6);

        auto whole = Document::fromBytes(base + newContent + objects);
        CHECK_EQ(pageText(*whole, 0), std::string("new text\n"));
        CHECK(!whole->earlierCopyUsed(3));

        // Cut inside the page object, which is the last in the stream.
        const size_t at = compressed ? objects.size() - 30 : objects.find("/Contents 5 0 R") + 8;
        auto cut = Document::fromBytes(base + newContent + objects.substr(0, at));
        CHECK(cut->rebuilt());
        PageContent page = interpretPage(*cut, 0);
        CHECK(page.error.empty());
        CHECK_EQ(extractText(page.list), std::string("old text\n"));
        CHECK(!page.earlier.empty());
        CHECK(cut->earlierCopyUsed(3));
        CHECK(!cut->earlierCopyUsed(2));
        CHECK(anyWarning(*cut, "object 3: its newest copy in the file is in the damaged part of object stream 6; "
                               "the copy before it is used"));
    }
}

TEST(repair_does_not_take_stream_data_for_objects) {
    // Page content that spells out objects, a trailer and a stream of its own.
    const std::string trap = "BT /F1 12 Tf 72 700 Td (real page) Tj ET\n"
                             "% 1 0 obj\n<< /Type /Catalog /Pages 77 0 R >>\nendobj\n"
                             "% 3 0 obj\n<< /Type /Page >>\nendobj\n"
                             "% trailer\n<< /Root 99 0 R /Encrypt 5 0 R >>\n";
    for (const char* length : {"", "/Length 3"}) {   // a right /Length, and a wrong one
        RawPdf pdf;
        const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
        pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
        pdf.add(std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << ") +
                standardFonts() + ">> >> >>");
        if (*length) pdf.add(std::string("<< ") + length + " >>\nstream\n" + trap + "\nendstream");
        else pdf.addStream("", trap);
        auto doc = Document::fromBytes(pdfwriter::withoutTrailer(pdf.build(catalog)));
        CHECK(doc->rebuilt());
        CHECK_EQ(doc->pageCount(), 1);
        CHECK_EQ(pageText(*doc, 0), std::string("real page\n"));
    }

    const std::string bytes = "%PDF-1.4\n12 0 obj\n<< /A (1 0 obj) >>\nendobj\nxx 3 0 obj\n4 0 object\n-5 0 obj\n"
                              "6 0 obj\n<< /Length 30 >>\nstream\n7 0 obj\nendstream\nendobj\n8 0 obj\n9\nendobj\n";
    const FileScan scan = scanFile(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), 0);
    std::string numbers;
    for (const FileScan::Found& f : scan.objects) numbers += std::to_string(f.num) + " ";
    CHECK_EQ(numbers, std::string("12 3 6 8 "));
    CHECK_EQ(bytes.substr(scan.objects[1].offset, 7), std::string("3 0 obj"));
}

TEST(repair_cut_off_file_keeps_what_is_there) {
    Writer w;
    w.pageObjectFirst = true;
    const std::string good = fill(w).build();
    auto sound = Document::fromBytes(good);
    const std::vector<std::string> texts = pageTexts(*sound);

    auto doc = Document::fromBytes(pdfwriter::cutOffInside(good, contentObject(good, 2)));
    CHECK(doc->rebuilt());
    CHECK_EQ(doc->pageCount(), 4);   // the page tree is at the start and still lists them
    CHECK_EQ(pageText(*doc, 0), texts[0]);
    CHECK_EQ(pageText(*doc, 1), texts[1]);

    // Page 3 has its first lines and says that the rest is missing.
    PageContent third = interpretPage(*doc, 2);
    CHECK(third.error.empty());
    CHECK(contains(third.damage, "cut off where the file ends"));
    CHECK(anyWarning(third, "cut off where the file ends"));
    const std::string partial = extractText(third.list);
    CHECK(partial.size() > 20 && partial.size() < texts[2].size());
    CHECK(texts[2].compare(0, 20, partial, 0, 20) == 0);
    CHECK_NEAR(doc->page(2).mediaBox.width(), 500, 0);

    // Page 4 is gone but keeps its place.
    CHECK(contains(doc->page(3).error, "is missing from the file or damaged"));
    CHECK(contains(interpretPage(*doc, 3).error, "is missing from the file or damaged"));
    CHECK(anyWarning(*doc, "page 4 cannot be shown"));

    // With no page left at all, the file does not open as a list of failures.
    std::string none;
    try {
        Document::fromBytes(good.substr(0, pdfwriter::objectEnd(good, 2)));
    } catch (const PdfError& e) {
        none = e.what();
    }
    CHECK(none.find("none of the 4 pages the file lists is in it; its cross-reference data cannot be used (") == 0);

    // A cut in the middle of a page's own object loses the page.
    const int pageObject = sound->page(1).ref.num;
    auto cutInPage = Document::fromBytes(good.substr(0, pdfwriter::objectStart(good, pageObject) + 20));
    CHECK_EQ(cutInPage->pageCount(), 4);
    CHECK_EQ(pageText(*cutInPage, 0), texts[0]);
    CHECK(!cutInPage->page(1).error.empty());
    CHECK(anyWarning(*cutInPage, "is cut off where the file ends"));
}

TEST(repair_finds_pages_when_the_page_tree_is_lost) {
    // Page objects first, the page tree and catalog last, as many programs
    // write them; a cut-off file then has pages but no list of them.
    RawPdf pdf;
    const int node = 20, tree = 21;
    const std::string font = std::string("/Resources << /Font << ") + standardFonts() + ">> >>";
    std::string cutAfter;
    for (int i = 0; i < 3; ++i) {
        const int content = pdf.addStream("", "BT /F1 12 Tf 72 700 Td (loose page " + std::to_string(i + 1) + ") Tj ET");
        // The second page leaves its size and fonts to the node above it.
        if (i == 1) {
            pdf.add("<< /Type /Page /Parent " + std::to_string(node) + " 0 R /Contents " + std::to_string(content) + " 0 R >>");
        } else {
            pdf.add("<< /Type /Page /Parent " + std::to_string(tree) + " 0 R /MediaBox [0 0 300 400] /Contents " +
                    std::to_string(content) + " 0 R " + font + " >>");
        }
    }
    while (pdf.count() < tree) pdf.add("null");
    pdf.define(node, "<< /Type /Pages /Parent " + std::to_string(tree) + " 0 R /Kids [4 0 R] /Count 1 /MediaBox [0 0 200 100] " + font + " >>");
    const int catalog = pdf.add("<< /Type /Catalog /Pages " + std::to_string(tree) + " 0 R >>");
    pdf.define(tree, "<< /Type /Pages /Kids [2 0 R " + std::to_string(node) + " 0 R 6 0 R] /Count 3 >>");
    const std::string good = pdf.build(catalog);
    CHECK_EQ(Document::fromBytes(good)->pageCount(), 3);

    // Cut after the node, so that the tree's root and the catalog are lost.
    auto doc = Document::fromBytes(good.substr(0, pdfwriter::objectEnd(good, node)));
    CHECK(doc->rebuilt());
    CHECK_EQ(doc->pageCount(), 3);
    CHECK(anyWarning(*doc, "the list of pages is lost; showing the 3 pages found in the file"));
    CHECK_EQ(pageText(*doc, 0), std::string("loose page 1\n"));
    CHECK_EQ(pageText(*doc, 1), std::string("loose page 2\n"));
    CHECK_EQ(pageText(*doc, 2), std::string("loose page 3\n"));
    CHECK_NEAR(doc->page(0).mediaBox.width(), 300, 0);
    CHECK_NEAR(doc->page(1).mediaBox.width(), 200, 0);   // from the node that is still there

    // Cut before the node as well: page 2 has nothing to go by but is still found.
    auto less = Document::fromBytes(good.substr(0, pdfwriter::objectEnd(good, 6)));
    CHECK_EQ(less->pageCount(), 3);
    CHECK(anyWarning(*less, "page 2 has no usable /MediaBox"));
}

TEST(page_content_that_is_missing_fails_the_page) {
    const std::string text = "BT /F1 12 Tf 72 700 Td (here) Tj ET";
    // No /Contents at all is a blank page, and so is an empty stream.
    PageContent blank = interpretPage(*Document::fromBytes(pageWithContents("", {})), 0);
    CHECK(blank.error.empty() && blank.warnings.empty() && blank.list.runs.empty());
    blank = interpretPage(*Document::fromBytes(pageWithContents("/Contents 4 0 R", {""})), 0);
    CHECK(blank.error.empty() && blank.list.runs.empty());

    PageContent gone = interpretPage(*Document::fromBytes(pageWithContents("/Contents 9 0 R", {text})), 0);
    CHECK_EQ(gone.error, std::string("its content (object 9) is missing from the file or damaged"));
    gone = interpretPage(*Document::fromBytes(pageWithContents("/Contents 2 0 R", {text})), 0);
    CHECK(contains(gone.error, "(object 2) is missing from the file or damaged"));   // not a stream
    gone = interpretPage(*Document::fromBytes(pageWithContents("/Contents [8 0 R 9 0 R]", {text})), 0);
    CHECK_EQ(gone.error, std::string("its content is missing from the file or damaged"));

    // One part of several missing: the rest is shown and the page says so.
    PageContent part = interpretPage(*Document::fromBytes(pageWithContents("/Contents [4 0 R 9 0 R]", {text})), 0);
    CHECK(part.error.empty());
    CHECK(contains(part.damage, "1 part of 2"));
    CHECK_EQ(extractText(part.list), std::string("here\n"));
    CHECK(anyWarning(part, "1 part of 2 of its content (object 9) is missing"));
}

TEST(page_content_that_cannot_be_understood_fails_the_page) {
    PageContent junk = contentOf("\x01\x02 kjh 234 sdf )( %$ zz 12 qq");
    CHECK(junk.list.runs.empty());
    CHECK(contains(junk.error, "nothing in its content could be read (unknown operator"));
    // Text in a font that is not there leaves nothing to show either.
    PageContent noFont = contentOf("BT /Gone 12 Tf 72 700 Td (text) Tj ET");
    CHECK(contains(noFont.error, "font /Gone is not in the page's resources"));

    // Problems on a page that still shows something are warnings.
    PageContent some = contentOf("kjh sdf BT /F1 12 Tf 72 700 Td (survivor) Tj ET zz");
    CHECK(some.error.empty());
    CHECK_EQ(extractText(some.list), std::string("survivor\n"));
    CHECK_EQ(some.warnings.size(), size_t(3));
    // A page of things that are understood but not drawn yet is not a failure.
    PageContent shapes = contentOf("0 0 10 10 re f frobnicate");
    CHECK(shapes.error.empty());
    CHECK(contentOf("q 1 0 0 1 5 5 cm Q").error.empty());
}

TEST(notice_text_is_wrapped_to_the_width) {
    const std::string text = "The cross-reference data cannot be used and /a/very/long/path/that/has/no/spaces/in/it.pdf is long";
    for (double width : {60.0, 150.0, 400.0}) {
        const std::vector<std::string> lines = wrapLabel(10, width, text);
        CHECK(lines.size() > 1);
        std::string joined;
        for (const std::string& line : lines) {
            CHECK(labelWidth(10, line) <= width);
            CHECK(!line.empty() && line.front() != ' ' && line.back() != ' ');
            joined += line;
        }
        // Nothing is lost: only spaces at the breaks are dropped.
        std::string letters;
        for (char c : text) letters += c == ' ' ? "" : std::string(1, c);
        std::string got;
        for (char c : joined) got += c == ' ' ? "" : std::string(1, c);
        CHECK_EQ(got, letters);
    }
    CHECK_EQ(wrapLabel(10, 1000, "one line").size(), size_t(1));
    CHECK(wrapLabel(10, 100, "").empty());
    CHECK_EQ(wrapLabel(10, 0.5, "ab").size(), size_t(2));   // narrower than a letter: one letter a line
}

TEST(viewer_shows_why_a_file_cannot_be_opened) {
    TempFile file("viewer_unopenable.pdf", "this is not a PDF file at all");
    Viewer v;
    v.setViewport(680, 300);
    const long before = inkOnFrame(v.frame());
    CHECK_EQ(before, 0L);
    std::string error;
    CHECK(!v.open(file.path, &error));
    CHECK_EQ(error, "cannot open " + file.path + ": not a PDF file (no %PDF header)");
    CHECK(!v.hasDocument());
    CHECK_EQ(v.openProblem(), std::string("not a PDF file (no %PDF header)"));
    CHECK(v.needsRedraw());
    CHECK(inkOnFrame(v.frame()) > 1500);   // the notice
    CHECK_EQ(v.title(), std::string("viewer_unopenable.pdf - cannot be opened - minipdf"));
    CHECK_EQ(v.pageCount(), 0);
    v.run(Command::NextPage);              // nothing to turn, nothing to crash
    CHECK(!v.idleWork());

    // The notice fits a small window too.
    v.setViewport(200, 120);
    CHECK(inkOnFrame(v.frame()) > 300);

    // A file that opens afterwards replaces the notice.
    TempFile good("viewer_openable.pdf", sample());
    CHECK(v.open(good.path, &error));
    CHECK(v.openProblem().empty());
    CHECK_EQ(v.title(), std::string("viewer_openable.pdf - page 1 of 4 - minipdf"));
}

TEST(viewer_shows_why_a_page_cannot_be_shown) {
    const std::string good = sample();
    TempFile file("viewer_bad_page.pdf", pdfwriter::blankOut(good, contentObject(good, 1)));
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    CHECK_EQ(v.pageCount(), 4);
    v.setViewport(164, 220);   // a small window: the notice has to wrap
    v.goToPage(1);
    const Pixmap page = v.pageImage();
    const InkBox box = inkBox(page);
    CHECK(box.pixels > 400);
    CHECK(box.x0 >= 8 && box.x1 <= page.w - 8);   // inside the page, not run off its edge
    CHECK(box.y1 - box.y0 > 50);                  // on several lines
    CHECK(box.y1 < page.h);
    CHECK_EQ(v.title(), std::string("viewer_bad_page.pdf - page 2 of 4 (cannot be shown) - minipdf"));
    // The pages around it are not affected.
    v.goToPage(2);
    CHECK(v.content(2)->error.empty());
    CHECK(inkBox(v.pageImage()).pixels > 100);
    CHECK_EQ(v.title(), std::string("viewer_bad_page.pdf - page 3 of 4 - minipdf"));
}

TEST(viewer_marks_a_page_with_part_missing) {
    Writer w;
    w.pageObjectFirst = true;
    const std::string good = fill(w).build();
    TempFile file("viewer_cut_off.pdf", pdfwriter::cutOffInside(good, contentObject(good, 2)));
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(400, 500);
    auto stripPixels = [](const Pixmap& p) {
        long n = 0;
        for (uint32_t pixel : p.px) n += pixel == 0xFF9A2A2A ? 1 : 0;
        return n;
    };
    CHECK_EQ(stripPixels(v.frame()), 0L);            // page 1 is whole
    v.goToPage(2);
    const Pixmap& frame = v.frame();
    CHECK(stripPixels(frame) > 400 * 10);            // a strip across the window
    CHECK_EQ(frame.at(0, 499), 0xFF9A2A2Au);         // along its bottom edge
    CHECK_EQ(frame.at(0, 0), 0xFF50545Au);
    CHECK_EQ(stripPixels(v.pageImage()), 0L);        // the page picture is only the page
    CHECK(inkBox(v.pageImage()).pixels > 100);       // with what is left of it
    CHECK_EQ(v.title(), std::string("viewer_cut_off.pdf - page 3 of 4 (damaged) - minipdf"));
    v.goToPage(1);
    CHECK_EQ(stripPixels(v.frame()), 0L);

    // Script mode: the page is given out, with a warning; it is not a failure.
    ScriptResult r = script("open " + file.path + "; page 3; dump; text");
    CHECK(r.ok);
    CHECK(contains(r.out, "  warnings   the page is damaged: its content is cut off where the file ends\n"));
    CHECK(contains(r.out, "  not drawn  nothing of the part of the page that could be read\n"));
    r = script("open " + file.path + "; page 4; dump");
    CHECK(!r.ok);
    CHECK(contains(r.out, "  page       cannot be shown: the page (object "));
    CHECK(!contains(r.out, "media box"));            // there is no size to report
    CHECK(contains(r.error, "dump: page 4 cannot be shown: the page (object "));
}

TEST(script_fails_on_a_page_that_cannot_be_shown) {
    const std::string good = sample();
    TempFile file("script_bad_page.pdf", pdfwriter::blankOut(good, contentObject(good, 1)));
    const std::string open = "open " + file.path + "; ";
    const std::string why = ": page 2 cannot be shown: its content cannot be read: object " +
                            std::to_string(contentObject(good, 1)) +
                            " is not in the file: neither where the cross-reference data says nor anywhere else";

    ScriptResult r = script(open + "info; dump; page 2; dump; page 3; text");
    CHECK(!r.ok);
    CHECK_EQ(r.error, "dump" + why);
    CHECK(contains(r.out, "page 1 of 4"));
    CHECK(contains(r.out, "page 2 of 4"));
    CHECK(contains(r.out, "  content    cannot be shown: its content cannot be read: object "));
    CHECK(!contains(r.out, "Page 3"));   // stopped there

    const std::string png = tempPath("script_bad_page.png");
    r = script(open + "page 2; text");
    CHECK(!r.ok && r.error == "text" + why && r.out.empty());
    r = script(open + "page 2; timing");
    CHECK(!r.ok && r.error == "timing" + why);
    r = script(open + "page 2; save " + png);
    CHECK(!r.ok && r.error == "save" + why);
    CHECK(!std::ifstream(png).good());   // no picture of a page that is not one

    // Turning to the page and taking a picture of the window still work, and
    // so does everything on the other pages.
    r = script(open + "page 2; screenshot " + png + "; next; text");
    CHECK(r.ok);
    CHECK(contains(r.out, "Page 3"));
    CHECK(std::ifstream(png).good());
    std::remove(png.c_str());
}

TEST(script_fails_on_a_file_that_cannot_be_opened) {
    TempFile file("script_unopenable.pdf", "%PDF-1.4\nnothing else\n");
    ScriptResult r = script("open " + file.path + "; info");
    CHECK(!r.ok);
    CHECK_EQ(r.error, "cannot open " + file.path + ": no pages were found in the file; its cross-reference data "
                      "cannot be used (no startxref marker at the end of the file; it may be cut off)");
    CHECK(r.out.empty());
}

TEST(repair_reading_through_a_hostile_file_ends) {
    // Every object header is followed by a string that never closes, so each
    // one would be read to the end of the file.
    std::string bytes = "%PDF-1.4\n";
    while (bytes.size() < (3u << 20)) bytes += "1 0 obj (\n";
    const auto start = std::chrono::steady_clock::now();
    const FileScan scan = scanFile(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), 0);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    CHECK(scan.objects.size() > 100000);
    CHECK(seconds < 5);
    CHECK_THROWS(Document::fromBytes(bytes), PdfError);
}
