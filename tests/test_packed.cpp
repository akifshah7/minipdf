#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "app/script.h"
#include "check.h"
#include "deflate.h"
#include "helpers.h"
#include "pdf/error.h"
#include "pdf/text.h"
#include "view/viewer.h"

using namespace minipdf;
using namespace minipdf::pdf;
using pdfwriter::Layout;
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

std::string warningsOf(const Document& doc) {
    std::string all;
    for (const std::string& w : doc.warnings()) all += w + "\n";
    return all;
}

// How a sample file is written.
enum class Mode { Plain, Flate, Packed };

// Six pages with a title, each with a heading and a paragraph; enough objects
// for several object streams when they hold five each.
std::string sample(Mode mode, void (*adjust)(Writer&) = nullptr) {
    Writer w;
    w.setInfo("Packed sample", "test");
    w.flate = mode != Mode::Plain;
    w.layout.objectStreams = mode == Mode::Packed;
    w.layout.objectsPerStream = 5;
    for (int i = 1; i <= 6; ++i) {
        pdfwriter::Page& p = w.addPage(i == 3 ? 500 : 612, 792);
        p.font("Helvetica-Bold", 20).text(72, 700, "Page " + std::to_string(i));
        p.font("Times-Roman", 11).paragraph(72, 670, 300, 14,
                                            "Some running text for page " + std::to_string(i) +
                                                ", long enough to wrap onto several lines of the page so that "
                                                "damage in the middle of it leaves some lines and loses others.");
    }
    if (adjust) adjust(w);
    return w.build();
}

std::vector<std::string> pageTexts(Document& doc) {
    std::vector<std::string> out;
    for (int i = 0; i < doc.pageCount(); ++i) {
        PageContent c = interpretPage(doc, i);
        out.push_back(c.error.empty() ? extractText(c.list) : "error: " + c.error);
    }
    return out;
}

// True when the file reads exactly as the plain sample does.
bool readsLikePlain(Document& doc) {
    auto plain = Document::fromBytes(sample(Mode::Plain));
    if (doc.pageCount() != plain->pageCount()) return false;
    for (int i = 0; i < plain->pageCount(); ++i) {
        if (doc.page(i).mediaBox.width() != plain->page(i).mediaBox.width()) return false;
    }
    return pageTexts(doc) == pageTexts(*plain) && doc.info("Title") == "Packed sample";
}

int contentObject(const std::string& pdf, int pageIndex) {
    auto doc = Document::fromBytes(pdf);
    return doc->page(pageIndex).dict.asDict().get("Contents").asRef().num;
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

// One object, numbered, as it stands in a file.
std::string object(int number, const std::string& body) {
    return std::to_string(number) + " 0 obj\n" + body + "\nendobj\n";
}

// Rows of a cross-reference stream with /W [1 4 2].
std::string xrefRow(int kind, size_t second, size_t third) {
    std::string row;
    row += static_cast<char>(kind);
    for (int shift = 24; shift >= 0; shift -= 8) row += static_cast<char>(second >> shift);
    row += static_cast<char>(third >> 8);
    row += static_cast<char>(third);
    return row;
}

}  // namespace

TEST(packed_files_read_like_plain_ones) {
    const std::string plain = sample(Mode::Plain), flate = sample(Mode::Flate), packed = sample(Mode::Packed);
    CHECK(flate.size() < plain.size());
    CHECK(packed.size() < flate.size());
    CHECK(!contains(flate, "Some running text"));        // the content really is compressed
    CHECK(!contains(packed, "/Type /Page"));              // and so are the objects
    CHECK(!contains(packed, "trailer") && !contains(packed, "\nxref\n"));

    auto a = Document::fromBytes(flate);
    CHECK(readsLikePlain(*a));
    CHECK(a->warnings().empty());
    CHECK_EQ(a->packedObjects(), 0);

    auto b = Document::fromBytes(packed);
    CHECK(readsLikePlain(*b));
    CHECK_EQ(warningsOf(*b), std::string(""));
    CHECK_EQ(b->version(), std::string("1.5"));
    CHECK_EQ(b->xrefSections(), 1);
    CHECK(!b->rebuilt());
    CHECK_EQ(b->packedObjects(), 11);            // everything but the six content streams
    CHECK(b->trailer().get("Root").isRef());
    CHECK(!b->trailer().has("W") && !b->trailer().has("Filter"));   // only what a trailer holds

    // The compressed size of the content is reported next to the real one.
    PageContent c = interpretPage(*b, 0);
    CHECK(c.storedBytes > 0 && c.storedBytes < c.bytes);
    PageContent p = interpretPage(*Document::fromBytes(plain), 0);
    CHECK_EQ(c.bytes, p.bytes);
    CHECK_EQ(p.storedBytes, p.bytes);
    CHECK_EQ(c.list.runs.size(), p.list.runs.size());
}

TEST(packed_files_in_other_shapes) {
    // Object streams and cross-reference stream left uncompressed.
    auto bare = Document::fromBytes(sample(Mode::Packed, [](Writer& w) { w.layout.compressStructure = false; }));
    CHECK(readsLikePlain(*bare));
    CHECK(bare->warnings().empty());
    // One object to a stream, and all of them in one.
    CHECK(readsLikePlain(*Document::fromBytes(sample(Mode::Packed, [](Writer& w) { w.layout.objectsPerStream = 1; }))));
    CHECK(readsLikePlain(*Document::fromBytes(sample(Mode::Packed, [](Writer& w) { w.layout.objectsPerStream = 1000; }))));
    // Stream lengths that are objects of their own, inside object streams;
    // a nested page tree whose nodes are packed too.
    auto indirect = Document::fromBytes(sample(Mode::Packed, [](Writer& w) {
        w.indirectLength = true;
        w.pagesPerNode = 2;
    }));
    CHECK(readsLikePlain(*indirect));
    CHECK_EQ(warningsOf(*indirect), std::string(""));
    // Bytes before the header move every offset the same way.
    CHECK(readsLikePlain(*Document::fromBytes("junk before the header\n" + sample(Mode::Packed))));
}

TEST(packed_file_updated_by_appending) {
    // A new version of page 1's content and a second cross-reference stream
    // that lists only what changed and points back at the first.
    std::string bytes = sample(Mode::Packed);
    auto before = Document::fromBytes(bytes);
    const int contents = contentObject(bytes, 0);
    const int size = before->objectSlots();
    const size_t previous = static_cast<size_t>(std::stoul(bytes.substr(bytes.rfind("startxref") + 9)));

    const std::string content = "BT /F1 12 Tf 72 700 Td (changed) Tj ET";
    const size_t contentAt = bytes.size();
    bytes += object(contents, "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream");
    const size_t xrefAt = bytes.size();
    const std::string rows = xrefRow(1, contentAt, 0) + xrefRow(1, xrefAt, 0);
    bytes += object(size, "<< /Type /XRef /Size " + std::to_string(size + 1) + " /W [1 4 2] /Index [" +
                              std::to_string(contents) + " 1 " + std::to_string(size) + " 1] /Root 1 0 R /Prev " +
                              std::to_string(previous) + " /Length " + std::to_string(rows.size()) + " >>\nstream\n" + rows +
                              "\nendstream");
    bytes += "startxref\n" + std::to_string(xrefAt) + "\n%%EOF\n";

    auto after = Document::fromBytes(bytes);
    CHECK_EQ(warningsOf(*after), std::string(""));
    CHECK_EQ(after->xrefSections(), 2);
    CHECK_EQ(after->pageCount(), 6);
    CHECK_EQ(extractText(interpretPage(*after, 0).list), std::string("changed\n"));
    CHECK(contains(extractText(interpretPage(*after, 5).list), "Page 6"));
}

TEST(packed_objects_next_to_a_table) {
    // A file for old and new programs alike: a table that old ones read,
    // which calls the packed font free, and a cross-reference stream named
    // by /XRefStm that says where it really is.
    std::string bytes = "%PDF-1.5\n";
    std::vector<size_t> at(9, 0);
    auto put = [&](int number, const std::string& body) {
        at[static_cast<size_t>(number)] = bytes.size();
        bytes += object(number, body);
    };
    const std::string content = "BT /F1 12 Tf 72 700 Td (both kinds) Tj ET";
    put(1, "<< /Type /Catalog /Pages 2 0 R >>");
    put(2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    put(3, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << /F1 6 0 R >> >> >>");
    put(4, "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream");
    const std::string packedFont = "6 0 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>";
    put(7, "<< /Type /ObjStm /N 1 /First 4 /Length " + std::to_string(packedFont.size()) + " >>\nstream\n" + packedFont +
               "\nendstream");
    const std::string rows = xrefRow(2, 7, 0);
    put(8, "<< /Type /XRef /Size 9 /W [1 4 2] /Index [6 1] /Length " + std::to_string(rows.size()) + " >>\nstream\n" + rows +
               "\nendstream");
    const size_t table = bytes.size();
    bytes += "xref\n0 9\n";
    for (int number = 0; number < 9; ++number) {
        char line[32];
        const bool free = number == 0 || number == 5 || number == 6;
        std::snprintf(line, sizeof line, "%010zu %05d %c \n", free ? size_t(0) : at[static_cast<size_t>(number)],
                      free ? 65535 : 0, free ? 'f' : 'n');
        bytes += line;
    }
    bytes += "trailer\n<< /Size 9 /Root 1 0 R /XRefStm " + std::to_string(at[8]) + " >>\nstartxref\n" +
             std::to_string(table) + "\n%%EOF\n";

    auto doc = Document::fromBytes(bytes);
    CHECK_EQ(warningsOf(*doc), std::string(""));
    CHECK_EQ(doc->packedObjects(), 0);          // the table spoke first and called it free
    PageContent c = interpretPage(*doc, 0);
    // An old program sees no font, and neither does a reader that lets the
    // table win. What matters here is that /XRefStm is read without harm.
    CHECK_EQ(doc->xrefSections(), 2);
    CHECK(c.list.runs.empty());

    // The same file with the table saying nothing about object 6: the stream fills it in.
    std::string open = bytes;
    const size_t entry = open.find("0000000000 65535 f \n", open.find("xref\n0 9\n") + 9 + 20 * 6);
    open.replace(open.find("xref\n0 9\n"), 9, "xref\n0 6\n");
    open.erase(entry, 20);                       // object 6's line
    open.insert(entry, "7 2\n");                 // a new run starting at object 7
    open.replace(open.rfind("startxref"), std::string::npos, "startxref\n" + std::to_string(table) + "\n%%EOF\n");
    auto filled = Document::fromBytes(open);
    CHECK_EQ(warningsOf(*filled), std::string(""));
    CHECK_EQ(filled->packedObjects(), 1);
    CHECK_EQ(extractText(interpretPage(*filled, 0).list), std::string("both kinds\n"));
}

TEST(packed_file_repaired_by_reading_through_it) {
    const std::string good = sample(Mode::Packed);

    // The cross-reference stream gone: the catalog, the page tree and the
    // pages are all inside object streams, and have to be found there.
    auto bare = Document::fromBytes(pdfwriter::withoutTrailer(good));
    CHECK(bare->rebuilt());
    CHECK(readsLikePlain(*bare));
    CHECK_EQ(bare->packedObjects(), 11);
    CHECK(anyWarning(*bare, "by reading through the file instead"));
    CHECK_EQ(bare->warnings().size(), size_t(1));

    // A line added near the start: the stream is still there but nothing is
    // where it says, itself included.
    std::string added = good;
    added.insert(added.find('\n') + 1, "% a line added on the way here\n");
    auto moved = Document::fromBytes(added);
    CHECK(moved->rebuilt());
    CHECK(readsLikePlain(*moved));

    // Every offset wrong but the stream itself found: corrected, not rebuilt.
    auto shifted = Document::fromBytes(sample(Mode::Packed, [](Writer& w) { w.layout.offsetError = 7; }));
    CHECK(!shifted->rebuilt());
    CHECK(readsLikePlain(*shifted));
    CHECK(anyWarning(*shifted, "not where the cross-reference data says; found all of them"));
    CHECK_EQ(shifted->warnings().size(), size_t(1));

    // The cross-reference stream's data damaged.
    auto badXref = Document::fromBytes(pdfwriter::corruptStream(good, pdfwriter::objectOfType(good, "XRef")));
    CHECK(badXref->rebuilt());
    CHECK(readsLikePlain(*badXref));
    CHECK(anyWarning(*badXref, "the cross-reference stream cannot be unpacked: its compressed data "));

    // Predictor settings that make no sense, or do not fit the data.
    for (const char* settings : {"/Predictor 77 /Columns 7", "/Predictor 12 /Columns 0", "/Predictor 12 /Columns 9"}) {
        std::string bytes = good;
        const size_t at = bytes.rfind("/Predictor 12 /Columns 7");
        CHECK(at != std::string::npos);
        bytes.replace(at, 24, settings);
        auto doc = Document::fromBytes(bytes);
        CHECK(doc->rebuilt());
        CHECK(readsLikePlain(*doc));
    }

    // The same for a file whose structure is not compressed.
    const std::string bareGood = sample(Mode::Packed, [](Writer& w) { w.layout.compressStructure = false; });
    CHECK(readsLikePlain(*Document::fromBytes(pdfwriter::withoutTrailer(bareGood))));
}

TEST(packed_file_cut_off) {
    // Two objects to a stream, so that object streams are spread through the file.
    const std::string good = sample(Mode::Packed, [](Writer& w) {
        w.pageObjectFirst = true;
        w.layout.objectsPerStream = 2;
    });
    auto sound = Document::fromBytes(good);
    const std::vector<std::string> texts = pageTexts(*sound);

    // Cut inside page 5's content. The object streams written before that
    // point hold the page tree and the first pages.
    auto doc = Document::fromBytes(pdfwriter::cutOffInside(good, contentObject(good, 4)));
    CHECK(doc->rebuilt());
    CHECK_EQ(doc->pageCount(), 6);
    const std::vector<std::string> got = pageTexts(*doc);
    CHECK_EQ(got[0], texts[0]);
    CHECK_EQ(got[1], texts[1]);
    CHECK_EQ(got[2], texts[2]);
    CHECK_EQ(got[3], texts[3]);
    // Page 5's own object is in a stream that was written after the cut.
    CHECK(contains(got[4], "error: the page (object"));
    CHECK(contains(got[5], "error: the page (object"));

    // With the page tree at the end of the numbering it is lost, and the
    // pages that are in the surviving object streams are found by what they are.
    RawPdf pdf;
    std::string kids;
    const std::string fonts = std::string("/Resources << /Font << ") + standardFonts() + ">> >>";
    const int tree = 13;
    for (int i = 0; i < 4; ++i) {
        const int content = pdf.addStream("", "BT /F1 12 Tf 72 700 Td (loose page " + std::to_string(i + 1) + ") Tj ET", true);
        const int page = pdf.add("<< /Type /Page /Parent " + std::to_string(tree) + " 0 R /MediaBox [0 0 300 400] /Contents " +
                                 std::to_string(content) + " 0 R " + fonts + " >>");
        const int filler = pdf.add("(something else)");
        kids += std::to_string(page) + " 0 R ";
        (void)filler;
    }
    CHECK_EQ(pdf.add("<< /Type /Pages /Kids [" + kids + "] /Count 4 >>"), tree);
    const int catalog = pdf.add("<< /Type /Catalog /Pages " + std::to_string(tree) + " 0 R >>");
    Layout layout;
    layout.objectStreams = true;
    layout.objectsPerStream = 2;
    const std::string loose = pdf.build(catalog, "", layout);
    CHECK_EQ(Document::fromBytes(loose)->pageCount(), 4);
    // Cut in the last page's content: three object streams are ahead of it.
    auto found = Document::fromBytes(pdfwriter::cutOffInside(loose, 10));
    CHECK(found->rebuilt());
    CHECK_EQ(found->pageCount(), 3);
    CHECK(anyWarning(*found, "the list of pages is lost; showing the 3 pages found in the file"));
    CHECK_EQ(pageTexts(*found)[0], std::string("loose page 1\n"));
    CHECK_EQ(pageTexts(*found)[2], std::string("loose page 3\n"));
}

TEST(damaged_compressed_content_shows_what_it_can) {
    const std::string good = sample(Mode::Packed);
    const int contents = contentObject(good, 1);
    const std::string sound = extractText(interpretPage(*Document::fromBytes(good), 1).list);

    // The second half of the compressed data overwritten.
    auto doc = Document::fromBytes(pdfwriter::corruptStream(good, contents));
    CHECK(doc->warnings().empty());              // the file itself is in order
    PageContent c = interpretPage(*doc, 1);
    CHECK(c.error.empty());
    CHECK(c.damage.find("its compressed data is damaged ") == 0);
    CHECK(!c.warnings.empty() && c.warnings.front().find("the page is damaged: its compressed data is damaged ") == 0);
    const std::string partial = extractText(c.list);
    CHECK(partial.size() >= 6 && partial.compare(0, 6, "Page 2") == 0);   // the heading comes first
    CHECK(partial != sound);
    // The pages around it are whole.
    CHECK(interpretPage(*doc, 0).damage.empty());
    CHECK(contains(extractText(interpretPage(*doc, 2).list), "Page 3"));

    // Damaged from its first byte: nothing to show.
    std::string bytes = good;
    const size_t data = bytes.find("\nstream\n", pdfwriter::objectStart(bytes, contents)) + 8;
    bytes[data] = 'Q';
    PageContent none = interpretPage(*Document::fromBytes(bytes), 1);
    CHECK_EQ(none.error, std::string("its content cannot be unpacked: its compressed data is damaged 0 bytes in (no Flate "
                                     "header at its start)"));

    // Only the checksum at the end wrong: everything is there, and it is said.
    bytes = good;
    const size_t end = bytes.find("\nendstream", data);
    bytes[end - 1] = static_cast<char>(bytes[end - 1] ^ 0x40);
    PageContent checked = interpretPage(*Document::fromBytes(bytes), 1);
    CHECK(checked.error.empty());
    CHECK_EQ(extractText(checked.list), sound);
    CHECK_EQ(checked.damage, std::string("its compressed data does not match its checksum"));

    // Cut off inside compressed content.
    const std::string cut = pdfwriter::cutOffInside(sample(Mode::Flate, [](Writer& w) { w.pageObjectFirst = true; }),
                                                    contentObject(sample(Mode::Flate, [](Writer& w) { w.pageObjectFirst = true; }), 3));
    auto cutDoc = Document::fromBytes(cut);
    PageContent last = interpretPage(*cutDoc, 3);
    CHECK(last.error.empty());
    CHECK(contains(extractText(last.list), "Page 4"));
    CHECK(contains(last.damage, "its compressed data is damaged"));
    CHECK_EQ(last.warnings.size(), size_t(2));   // the damage, and that the file ends there
}

TEST(damaged_object_stream_loses_only_its_objects) {
    const std::string good = sample(Mode::Packed);
    // The second object stream of the sample holds pages 2 to 6.
    const int stream = pdfwriter::objectOfType(good, "ObjStm", 1);
    auto doc = Document::fromBytes(pdfwriter::corruptStream(good, stream));
    CHECK(!doc->rebuilt());
    CHECK_EQ(doc->pageCount(), 6);
    const std::vector<std::string> texts = pageTexts(*doc);
    CHECK(contains(texts[0], "Page 1"));
    int lost = 0;
    for (const std::string& text : texts) lost += contains(text, "error: the page cannot be read: object ") ? 1 : 0;
    CHECK(lost >= 1 && lost <= 5);
    // The last page in the stream, and why it is lost.
    CHECK(contains(texts[5], "error: the page cannot be read: object "));
    CHECK(contains(texts[5], " is in the damaged part of object stream " + std::to_string(stream)));
    CHECK(anyWarning(*doc, "object stream " + std::to_string(stream) + ": its compressed data is damaged"));
    CHECK(anyWarning(*doc, "is in the damaged part of object stream " + std::to_string(stream)));
    CHECK(anyWarning(*doc, "cannot be shown: the page cannot be read: object "));

    // The whole stream blanked out.
    auto blank = Document::fromBytes(pdfwriter::blankOut(good, stream));
    CHECK_EQ(blank->pageCount(), 6);
    CHECK(contains(pageTexts(*blank)[0], "Page 1"));
    CHECK(anyWarning(*blank, "object stream " + std::to_string(stream) + " is missing from the file or damaged"));

    // The first object stream holds the catalog. Without it nothing leads to
    // the pages, but the pages in the other streams are still found.
    const int first = pdfwriter::objectOfType(good, "ObjStm", 0);
    auto headless = Document::fromBytes(pdfwriter::blankOut(good, first));
    CHECK(headless->rebuilt());
    CHECK(headless->pageCount() >= 4);
    CHECK(anyWarning(*headless, "the list of pages is lost"));
}

TEST(object_streams_that_lie) {
    // An object stream by hand, with the cross-reference stream saying
    // things about it that are not so.
    auto build = [](const std::string& objStmEntries, const std::string& packed, const std::vector<std::string>& rowsFor) {
        std::string bytes = "%PDF-1.5\n";
        std::vector<size_t> at(8, 0);
        auto put = [&](int number, const std::string& body) {
            at[static_cast<size_t>(number)] = bytes.size();
            bytes += object(number, body);
        };
        const std::string content = "BT /F1 12 Tf 72 700 Td (found) Tj ET";
        put(4, "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream");
        put(5, "<< /Type /ObjStm " + objStmEntries + " /Length " + std::to_string(packed.size()) + " >>\nstream\n" + packed +
                   "\nendstream");
        at[6] = bytes.size();
        std::string rows = xrefRow(0, 0, 65535);
        for (int number = 1; number <= 3; ++number) rows += rowsFor[static_cast<size_t>(number - 1)];
        rows += xrefRow(1, at[4], 0) + xrefRow(1, at[5], 0) + xrefRow(1, at[6], 0);
        bytes += object(6, "<< /Type /XRef /Size 7 /W [1 4 2] /Root 1 0 R /Length " + std::to_string(rows.size()) +
                               " >>\nstream\n" + rows + "\nendstream");
        return bytes + "startxref\n" + std::to_string(at[6]) + "\n%%EOF\n";
    };
    const std::string catalog = "<< /Type /Catalog /Pages 2 0 R >>";
    const std::string tree = "<< /Type /Pages /Kids [3 0 R] /Count 1 >>";
    const std::string page = std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << ") +
                             standardFonts() + ">> >> >>";
    const std::string bodies = catalog + " " + tree + " " + page;
    const std::string index = "1 0 2 " + std::to_string(catalog.size() + 1) + " 3 " +
                              std::to_string(catalog.size() + tree.size() + 2) + " ";
    const std::string entries = "/N 3 /First " + std::to_string(index.size());
    const std::vector<std::string> right = {xrefRow(2, 5, 0), xrefRow(2, 5, 1), xrefRow(2, 5, 2)};

    auto text = [](const std::string& bytes) {
        try {
            auto doc = Document::fromBytes(bytes);
            return doc->pageCount() == 1 ? extractText(interpretPage(*doc, 0).list) : std::string("pages: ") + std::to_string(doc->pageCount());
        } catch (const PdfError& e) {
            return std::string("error: ") + e.what();
        }
    };
    CHECK_EQ(text(build(entries, index + bodies, right)), std::string("found\n"));
    // The places within the stream given wrongly: the objects are found by number.
    CHECK_EQ(text(build(entries, index + bodies, {xrefRow(2, 5, 2), xrefRow(2, 5, 0), xrefRow(2, 5, 9)})), std::string("found\n"));
    // /N larger than what is there.
    CHECK_EQ(text(build("/N 300 /First " + std::to_string(index.size()), index + bodies, right)), std::string("found\n"));
    // Objects said to be in a stream that is not an object stream, in one
    // that does not exist, and in itself: repair finds them all the same.
    CHECK_EQ(text(build(entries, index + bodies, {xrefRow(2, 4, 0), xrefRow(2, 99, 1), xrefRow(2, 3, 2)})), std::string("found\n"));
    // No /First or /N: the stream cannot be used, and nothing else has the pages.
    CHECK(text(build("/N 3", index + bodies, right)).find("error: ") == 0);
    CHECK(text(build("/First 5", index + bodies, right)).find("error: ") == 0);
    // An index that points past the data, and one that is not numbers.
    CHECK(text(build(entries, "1 0 2 9000 3 9999 " + bodies, right)).find("error: ") == 0);
    CHECK(text(build(entries, "one two three four five " + bodies, right)).find("error: ") == 0);
    // An object stream that claims to hold itself and its own stream.
    CHECK_EQ(text(build("/N 4 /First " + std::to_string(index.size() + 4), "5 0 " + index + bodies,
                        {xrefRow(2, 5, 1), xrefRow(2, 5, 2), xrefRow(2, 5, 3)})),
             std::string("found\n"));
}

TEST(cross_reference_streams_that_lie) {
    const std::string good = sample(Mode::Packed, [](Writer& w) { w.layout.compressStructure = false; });
    const size_t dict = good.rfind("/Type /XRef");
    auto with = [&](const std::string& from, const std::string& to) {
        std::string bytes = good;
        const size_t at = bytes.find(from, dict);
        if (at == std::string::npos) return std::string("(the test did not find ") + from + ")";
        bytes.replace(at, from.size(), to);
        try {
            auto doc = Document::fromBytes(bytes);
            return std::string(readsLikePlain(*doc) ? (doc->rebuilt() ? "rebuilt" : "read") : "wrong");
        } catch (const PdfError& e) {
            return std::string("error: ") + e.what();
        }
    };
    CHECK_EQ(with("/Type /XRef", "/Type /XRef"), std::string("read"));
    // Whatever is wrong with the stream, the file is rebuilt and reads the same.
    CHECK_EQ(with("/W [1 4 2]", "/W [1 4 9]"), std::string("rebuilt"));
    CHECK_EQ(with("/W [1 4 2]", "/W [0 0 0]"), std::string("rebuilt"));
    CHECK_EQ(with("/W [1 4 2]", "/W [1 4]  "), std::string("rebuilt"));
    CHECK_EQ(with("/W [1 4 2]", "/W [2 4 1]"), std::string("rebuilt"));   // every entry read askew
    CHECK_EQ(with("/Type /XRef", "/Type /XReg"), std::string("rebuilt"));
    CHECK_EQ(with("/Size ", "/Size 9999999999 /X "), std::string("rebuilt"));
    CHECK_EQ(with("/Size ", "/Index [0 99999] /Size "), std::string("rebuilt"));
    CHECK_EQ(with("/Size ", "/Index [-5 3] /Size "), std::string("rebuilt"));
    CHECK_EQ(with("/Root ", "/Toor "), std::string("rebuilt"));
    CHECK_EQ(with("/Type /XRef", "/Type /XRef /Filter /FlateDecode"), std::string("rebuilt"));   // it is not compressed
    CHECK_EQ(with("/Type /XRef", "/Type /XRef /DecodeParms << /Predictor 77 >>"), std::string("read"));   // no filter to apply it to

    // The same for the other filters it is not packed with.
    CHECK_EQ(with("/Type /XRef", "/Type /XRef /Filter /LZWDecode"), std::string("rebuilt"));
    CHECK_EQ(with("/Type /XRef", "/Type /XRef /Filter [/ASCII85Decode /RunLengthDecode]"), std::string("rebuilt"));

    // A filter that cannot be read yet is said, not repaired around.
    CHECK(with("/Type /XRef", "/Type /XRef /Filter /JBIG2Decode").find("error: the data is packed with JBIG2Decode") == 0);
    std::string unreadable = good;
    unreadable.replace(unreadable.find("/Type /XRef", dict), 11, "/Type /XRef /Filter /JBIG2Decode");
    CHECK_THROWS(Document::fromBytes(unreadable), NotSupported);
    // A predictor on the content of a page.
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add(std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << ") +
            standardFonts() + ">> >> >>");
    const std::string content = "BT /F1 12 Tf 72 700 Td (rows) Tj ET ";   // 36 bytes: four rows of nine
    std::string rows;
    for (size_t at = 0; at < content.size(); at += 9) {
        rows += static_cast<char>(2);   // each row as its difference from the one above
        for (size_t i = 0; i < 9; ++i) rows += static_cast<char>(content[at + i] - (at ? content[at - 9 + i] : 0));
    }
    const std::string stored = pdfwriter::deflate(rows);
    pdf.add("<< /Length " + std::to_string(stored.size()) + " /Filter [/FlateDecode] /DecodeParms [<< /Predictor 12 /Columns 9 >>] >>\nstream\n" +
            stored + "\nendstream");
    CHECK_EQ(extractText(interpretPage(*Document::fromBytes(pdf.build(catalog)), 0).list), std::string("rows\n"));
}

TEST(viewer_and_script_with_packed_files) {
    const std::string good = sample(Mode::Packed);
    TempFile file("packed_sample.pdf", good);
    ScriptResult r = script("open " + file.path + "; info; page 2; dump; text; timing");
    CHECK(r.ok);
    CHECK(contains(r.out, "version   PDF 1.5\n"));
    CHECK(contains(r.out, " of them packed in object streams, 1 cross-reference section\n"));
    CHECK(contains(r.out, "warnings  none\n"));
    CHECK(contains(r.out, " in the file, packed with FlateDecode), "));
    CHECK(contains(r.out, "Page 2\n"));
    CHECK(contains(r.out, "file: opened in "));
    CHECK(contains(r.out, "(6 pages, "));

    // A page whose compressed content is damaged part way: shown, marked, and
    // not a failure. Damaged from the start: a failure, with the reason.
    const int contents = contentObject(good, 1);
    TempFile damaged("packed_damaged.pdf", pdfwriter::corruptStream(good, contents));
    Viewer v;
    std::string error;
    CHECK(v.open(damaged.path, &error));
    v.setViewport(400, 500);
    v.goToPage(1);
    const Pixmap& frame = v.frame();
    CHECK_EQ(frame.at(0, 499), 0xFF9A2A2Au);     // the strip
    CHECK(inkBox(v.pageImage()).pixels > 100);   // and the part of the page that is there
    CHECK_EQ(v.title(), std::string("packed_damaged.pdf - page 2 of 6 (damaged) - minipdf"));
    r = script("open " + damaged.path + "; page 2; dump; text");
    CHECK(r.ok);
    CHECK(contains(r.out, "  warnings   the page is damaged: its compressed data is damaged "));

    std::string bytes = good;
    bytes[bytes.find("\nstream\n", pdfwriter::objectStart(bytes, contents)) + 8] = 'Q';
    TempFile unreadable("packed_unreadable.pdf", bytes);
    r = script("open " + unreadable.path + "; page 2; dump");
    CHECK(!r.ok);
    CHECK_EQ(r.error, std::string("dump: page 2 cannot be shown: its content cannot be unpacked: its compressed data is "
                                  "damaged 0 bytes in (no Flate header at its start)"));
    CHECK(script("open " + unreadable.path + "; page 3; text").ok);
}
