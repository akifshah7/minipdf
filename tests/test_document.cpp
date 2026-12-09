#include <string>

#include "check.h"
#include "helpers.h"
#include "pdf/error.h"
#include "pdf/text.h"

using namespace minipdf::pdf;
using pdfwriter::RawPdf;
using pdfwriter::Writer;

namespace {

std::string openError(const std::string& bytes) {
    try {
        Document::fromBytes(bytes);
    } catch (const PdfError& e) {
        return e.what();
    }
    return "";
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

bool anyWarning(const Document& doc, const std::string& needle) {
    for (const std::string& w : doc.warnings()) {
        if (contains(w, needle)) return true;
    }
    return false;
}

// A catalog (object 1) and page tree (object 2) around page objects that the
// caller numbers from 3.
std::string withPages(const std::string& pagesEntries, const std::vector<std::string>& pageBodies) {
    RawPdf pdf;
    const int catalog = pdf.reserve();
    const int pages = pdf.reserve();
    std::string kids;
    for (const std::string& body : pageBodies) kids += std::to_string(pdf.add(body)) + " 0 R ";
    pdf.define(catalog, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf.define(pages, "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pageBodies.size()) + " " +
                          pagesEntries + " >>");
    return pdf.build(catalog);
}

// The offset the file's last startxref gives.
size_t lastXref(const std::string& bytes) {
    const size_t at = bytes.rfind("startxref");
    return static_cast<size_t>(std::stoul(bytes.substr(at + 9)));
}

}  // namespace

TEST(document_reads_writer_output) {
    Writer w;
    w.setInfo("A title (with parentheses)", "Someone");
    w.addPage().font("Helvetica", 12).text(72, 700, "first");
    w.addPage(595, 842).font("Times-Roman", 12).text(72, 700, "second");
    auto doc = Document::fromBytes(w.build());
    CHECK_EQ(doc->version(), std::string("1.4"));
    CHECK_EQ(doc->pageCount(), 2);
    CHECK_NEAR(doc->page(0).mediaBox.width(), 612, 0);
    CHECK_NEAR(doc->page(0).mediaBox.height(), 792, 0);
    CHECK_NEAR(doc->page(1).shownWidth(), 595, 0);
    CHECK_NEAR(doc->page(1).shownHeight(), 842, 0);
    CHECK_EQ(doc->page(0).rotate, 0);
    CHECK_EQ(doc->info("Title"), std::string("A title (with parentheses)"));
    CHECK_EQ(doc->info("Author"), std::string("Someone"));
    CHECK_EQ(doc->xrefSections(), 1);
    CHECK(doc->warnings().empty());
    CHECK_EQ(extractText(interpretPage(*doc, 1).list), std::string("second\n"));
}

TEST(document_info_utf16) {
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] >>");
    pdf.add("<< /Title <FEFF00E9007400E920AC> /Author (caf\\351) >>");
    auto doc = Document::fromBytes(pdf.build(catalog, "/Info 4 0 R"));
    CHECK_EQ(doc->info("Title"), std::string("\xC3\xA9t\xC3\xA9\xE2\x82\xAC"));
    CHECK_EQ(doc->info("Author"), std::string("caf\xC3\xA9"));
    CHECK_EQ(doc->info("Subject"), std::string(""));
}

TEST(document_nested_page_tree_inherits) {
    Writer w;
    w.pagesPerNode = 4;
    for (int i = 0; i < 10; ++i) {
        w.addPage(i < 5 ? 612 : 300, 400).font("Helvetica", 12).text(10, 10, "page " + std::to_string(i + 1));
    }
    auto doc = Document::fromBytes(w.build());
    CHECK_EQ(doc->pageCount(), 10);
    CHECK_NEAR(doc->page(0).mediaBox.width(), 612, 0);
    CHECK_NEAR(doc->page(4).mediaBox.width(), 612, 0);
    CHECK_NEAR(doc->page(5).mediaBox.width(), 300, 0);
    CHECK_NEAR(doc->page(9).mediaBox.height(), 400, 0);
    // The fonts come from the inherited /Resources.
    PageContent c = interpretPage(*doc, 9);
    CHECK_EQ(extractText(c.list), std::string("page 10\n"));
    CHECK(c.warnings.empty());
    CHECK(doc->warnings().empty());
}

TEST(document_inherited_rotate_and_crop) {
    const std::string bytes = withPages(
        "/MediaBox [0 0 200 400] /Rotate 90",
        {"<< /Type /Page /Parent 2 0 R >>", "<< /Type /Page /Parent 2 0 R /Rotate -90 /CropBox [10 20 150 9999] >>",
         "<< /Type /Page /Parent 2 0 R /Rotate 450 /MediaBox [400 300 0 0] >>",
         "<< /Type /Page /Parent 2 0 R /Rotate 45 /UserUnit 2 >>"});
    auto doc = Document::fromBytes(bytes);
    CHECK_EQ(doc->pageCount(), 4);
    CHECK_EQ(doc->page(0).rotate, 90);
    CHECK_NEAR(doc->page(0).shownWidth(), 400, 0);
    CHECK_NEAR(doc->page(0).shownHeight(), 200, 0);

    CHECK_EQ(doc->page(1).rotate, 270);
    // The crop box is cut to the media box.
    CHECK_NEAR(doc->page(1).cropBox.x0, 10, 0);
    CHECK_NEAR(doc->page(1).cropBox.y0, 20, 0);
    CHECK_NEAR(doc->page(1).cropBox.x1, 150, 0);
    CHECK_NEAR(doc->page(1).cropBox.y1, 400, 0);

    CHECK_EQ(doc->page(2).rotate, 90);
    // Corners given in the other order are put right.
    CHECK_NEAR(doc->page(2).mediaBox.x1, 400, 0);
    CHECK_NEAR(doc->page(2).mediaBox.y1, 300, 0);

    CHECK_EQ(doc->page(3).rotate, 0);
    CHECK(anyWarning(*doc, "not a multiple of 90"));
    CHECK_NEAR(doc->page(3).shownWidth(), 400, 0);  // 200 units of 2 points
}

TEST(document_missing_media_box_falls_back_to_letter) {
    auto doc = Document::fromBytes(withPages("", {"<< /Type /Page /Parent 2 0 R >>"}));
    CHECK_EQ(doc->pageCount(), 1);
    CHECK_NEAR(doc->page(0).mediaBox.width(), 612, 0);
    CHECK_NEAR(doc->page(0).mediaBox.height(), 792, 0);
    CHECK(anyWarning(*doc, "MediaBox"));
}

TEST(document_indirect_stream_length) {
    Writer w;
    w.indirectLength = true;
    w.addPage().font("Helvetica", 12).text(72, 700, "length in its own object");
    auto doc = Document::fromBytes(w.build());
    CHECK_EQ(extractText(interpretPage(*doc, 0).list), std::string("length in its own object\n"));
    CHECK(doc->warnings().empty());
}

TEST(document_wrong_stream_length_is_recovered) {
    const std::string content = "BT /F1 12 Tf 72 700 Td (found anyway) Tj ET";
    for (const std::string& length : {std::string("5"), std::string("99999"), std::string("(x)"), std::string("4 0 R")}) {
        RawPdf pdf;
        const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
        pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
        pdf.add(std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << ") +
                standardFonts() + ">> >> >>");
        // "4 0 R" makes the stream's length point at the stream itself.
        pdf.add("<< /Length " + length + " >>\nstream\n" + content + "\nendstream");
        auto doc = Document::fromBytes(pdf.build(catalog));
        CHECK_EQ(extractText(interpretPage(*doc, 0).list), std::string("found anyway\n"));
        CHECK(anyWarning(*doc, "/Length is wrong"));
    }
}

TEST(document_wrong_stream_length_with_endstream_in_the_text) {
    // The word that ends a stream, in the text of the page, is not its end.
    const std::string content =
        "BT /F1 12 Tf 72 700 Td (the keyword endstream ends the data) Tj 0 -14 Td (endstream) Tj "
        "0 -14 Td (endstream 3 times, endstream endobjects, and the last line) Tj ET";
    const std::string text = "the keyword endstream ends the data\nendstream\n"
                             "endstream 3 times, endstream endobjects, and the last line\n";
    const std::string page = std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R "
                                         "/Resources << /Font << ") + standardFonts() + ">> >> >>";
    for (const std::string& length : {std::to_string(content.size()), std::string("20"), std::string("0"),
                                      std::string("99999"), std::string("(x)")}) {
        RawPdf pdf;
        const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
        pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
        pdf.add(page);
        pdf.add("<< /Length " + length + " >>\nstream\n" + content + "\nendstream");
        pdf.add("(the object after the stream)");
        const std::string bytes = pdf.build(catalog);
        auto doc = Document::fromBytes(bytes);
        CHECK_EQ(extractText(interpretPage(*doc, 0).list), text);
        CHECK_EQ(anyWarning(*doc, "/Length is wrong"), length != std::to_string(content.size()));

        // Read through without its table, the file gives the same page.
        auto rebuilt = Document::fromBytes(pdfwriter::withoutTrailer(bytes));
        CHECK(rebuilt->rebuilt());
        CHECK_EQ(extractText(interpretPage(*rebuilt, 0).list), text);

        // A file that leaves "endobj" out has the next object after the stream.
        std::string bare = bytes;
        const size_t end = bare.find("endobj", bare.rfind("endstream"));
        bare.replace(end, 6, "      ");
        auto sloppy = Document::fromBytes(bare);
        CHECK_EQ(extractText(interpretPage(*sloppy, 0).list), text);
    }

    // Where no "endstream" is followed by the end of an object, the first is the end.
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add(page);
    pdf.add("<< /Length 7 >>\nstream\nBT /F1 12 Tf 72 700 Td (first) Tj ET\nendstream\n(left over) endstream (more)");
    auto doc = Document::fromBytes(pdf.build(catalog));
    CHECK_EQ(extractText(interpretPage(*doc, 0).list), std::string("first\n"));
}

TEST(document_stream_with_crlf_after_keyword) {
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add(std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << ") +
            standardFonts() + ">> >> >>");
    const std::string content = "BT /F1 12 Tf 1 1 Td (crlf) Tj ET";
    pdf.add("<< /Length " + std::to_string(content.size()) + " >>\r\nstream\r\n" + content + "\r\nendstream");
    auto doc = Document::fromBytes(pdf.build(catalog));
    std::string storage;
    CHECK_EQ(std::string(doc->pageContent(0, storage).bytes), content);
    CHECK(doc->warnings().empty());
}

TEST(document_contents_array_is_joined) {
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add(std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents [4 0 R 5 0 R 99 0 R] "
                        "/Resources << /Font << ") + standardFonts() + ">> >> >>");
    pdf.addStream("", "BT /F1 12 Tf 72 700 Td (one)");
    pdf.addStream("", "Tj ( two) Tj ET");
    auto doc = Document::fromBytes(pdf.build(catalog));
    PageContent c = interpretPage(*doc, 0);
    CHECK_EQ(c.streams, 2);
    CHECK_EQ(extractText(c.list), std::string("one two\n"));
}

TEST(document_incremental_update_newest_object_wins) {
    Writer w;
    w.addPage().font("Helvetica", 12).text(72, 700, "old text");
    std::string bytes = w.build();
    auto before = Document::fromBytes(bytes);
    CHECK_EQ(extractText(interpretPage(*before, 0).list), std::string("old text\n"));
    const int contents = static_cast<int>(before->page(0).dict.asDict().get("Contents").asRef().num);
    const int size = before->objectSlots();

    // Append a new version of the content stream and a second
    // cross-reference section that points back at the first.
    const size_t previous = lastXref(bytes);
    const std::string content = "BT /F1 12 Tf 72 700 Td (new text) Tj ET";
    const size_t objectAt = bytes.size();
    bytes += std::to_string(contents) + " 0 obj\n<< /Length " + std::to_string(content.size()) + " >>\nstream\n" +
             content + "\nendstream\nendobj\n";
    const size_t xrefAt = bytes.size();
    char entry[32];
    std::snprintf(entry, sizeof entry, "%010zu 00000 n \n", objectAt);
    bytes += "xref\n" + std::to_string(contents) + " 1\n" + entry + "trailer\n<< /Size " + std::to_string(size) +
             " /Root 1 0 R /Prev " + std::to_string(previous) + " >>\nstartxref\n" + std::to_string(xrefAt) +
             "\n%%EOF\n";

    auto after = Document::fromBytes(bytes);
    CHECK_EQ(after->xrefSections(), 2);
    CHECK_EQ(after->pageCount(), 1);
    CHECK_EQ(extractText(interpretPage(*after, 0).list), std::string("new text\n"));
    CHECK(after->warnings().empty());
}

TEST(document_bytes_before_the_header_shift_offsets) {
    Writer w;
    w.addPage().font("Helvetica", 12).text(72, 700, "shifted");
    auto doc = Document::fromBytes("some mail header\r\n\r\n" + w.build());
    CHECK_EQ(doc->pageCount(), 1);
    CHECK_EQ(extractText(interpretPage(*doc, 0).list), std::string("shifted\n"));

    // A server's response headers saved with the file are a few thousand bytes.
    std::string headers = "HTTP/1.1 200 OK\r\nContent-Type: application/pdf\r\n";
    while (headers.size() < 2500) headers += "X-Trace: edge.example.net; hit=1; age=37\r\n";
    headers += "\r\n";
    const std::string plain = w.build();
    w.flate = true;
    const std::string flate = w.build();
    w.layout.objectStreams = true;
    const std::string packed = w.build();
    for (const std::string& pdf : {plain, flate, packed}) {
        auto clean = Document::fromBytes(pdf);
        auto late = Document::fromBytes(headers + pdf);
        CHECK_EQ(late->pageCount(), 1);
        CHECK_EQ(late->version(), clean->version());
        CHECK_EQ(late->objectsInUse(), clean->objectsInUse());
        CHECK_EQ(extractText(interpretPage(*late, 0).list), std::string("shifted\n"));
        CHECK(late->warnings().empty());
        CHECK(!late->rebuilt());

        // The same file with its end cut off is still rebuilt from what is there.
        auto cut = Document::fromBytes(headers + pdf.substr(0, pdf.rfind("startxref")));
        CHECK(cut->rebuilt());
        CHECK_EQ(extractText(interpretPage(*cut, 0).list), std::string("shifted\n"));
    }

    // The header is looked for in the first 64 KB and no further.
    const size_t limit = 64 * 1024;
    CHECK_EQ(Document::fromBytes(std::string(limit - 5, ' ') + plain)->pageCount(), 1);
    CHECK(contains(openError(std::string(limit - 4, ' ') + plain), "not a PDF file (no %PDF header)"));
}

TEST(document_open_errors_say_what_is_wrong) {
    Writer w;
    w.addPage().font("Helvetica", 12).text(72, 700, "x");
    const std::string good = w.build();

    CHECK(contains(openError(""), "not a PDF"));
    CHECK(contains(openError("hello world"), "not a PDF"));
    // Nothing to repair from: the message gives the first thing that was wrong.
    CHECK(contains(openError("%PDF-1.4\n"), "startxref"));
    CHECK(contains(openError("%PDF-1.4\n"), "no pages were found"));
    CHECK(contains(openError("%PDF-1.4\n1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"), "no pages were found"));

    std::string encrypted = good;
    encrypted.replace(encrypted.rfind("/Root"), 5, "/Encrypt 9 0 R /Root");
    CHECK(contains(openError(encrypted), "password"));
    // Also when the table is gone and the trailer is found by reading through the file.
    encrypted.replace(encrypted.rfind("startxref"), std::string::npos, "startxref\n3\n%%EOF\n");
    CHECK(contains(openError(encrypted), "password"));

    CHECK_THROWS(Document::open("/nonexistent/minipdf/file.pdf"), PdfError);
    CHECK_THROWS(Document::fromBytes(encrypted), NotSupported);
}

TEST(document_filter_that_cannot_be_read_is_reported_not_guessed) {
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R 5 0 R] /Count 2 >>");
    pdf.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R >>");
    pdf.addStream("/Filter /JBIG2Decode", "\x80\x0B\x60\x50\x22\x0C\x0C\x85\x01");
    // The same as the second of two filters, after one that can be read.
    pdf.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 6 0 R >>");
    pdf.addStream("/Filter [/FlateDecode /DCTDecode]", "x\x9c\x03\x00\x00\x00\x00\x01");
    auto doc = Document::fromBytes(pdf.build(catalog));
    CHECK_EQ(doc->pageCount(), 2);
    PageContent c = interpretPage(*doc, 0);
    CHECK_EQ(c.error, std::string("the data is packed with JBIG2Decode, which minipdf cannot read yet"));
    CHECK(c.list.runs.empty());
    CHECK(contains(interpretPage(*doc, 1).error, "packed with DCTDecode"));
}

TEST(document_page_tree_loops_end) {
    // The tree lists itself and the same page twice.
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R 2 0 R 3 0 R 4 0 R 77 0 R] /Count 3 >>");
    pdf.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] >>");
    pdf.add("<< /Type /Pages /Kids [2 0 R 4 0 R] /Count 1 >>");
    auto doc = Document::fromBytes(pdf.build(catalog));
    // The page, and a place kept for object 77, which is not in the file.
    CHECK_EQ(doc->pageCount(), 2);
    CHECK(doc->page(0).error.empty());
    CHECK(contains(doc->page(1).error, "the page (object 77) is missing"));
    CHECK(anyWarning(*doc, "twice"));

    // A kid that points back at its parent, at itself and at the catalog: the
    // pages are the two that are there, each once and in their places.
    RawPdf back;
    const int top = back.add("<< /Type /Catalog /Pages 2 0 R >>");
    back.add("<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 /MediaBox [0 0 300 300] >>");
    back.add("<< /Type /Pages /Parent 2 0 R /Kids [2 0 R 5 0 R 3 0 R 1 0 R] /Count 1 >>");
    back.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] >>");
    back.add("<< /Type /Page /Parent 3 0 R >>");
    auto looped = Document::fromBytes(back.build(top));
    CHECK_EQ(looped->pageCount(), 2);
    CHECK_EQ(looped->page(0).ref.num, 5);
    CHECK_NEAR(looped->page(0).mediaBox.width(), 300, 0);
    CHECK_EQ(looped->page(1).ref.num, 4);
    CHECK(looped->page(0).error.empty() && looped->page(1).error.empty());
    CHECK(anyWarning(*looped, "lists object 2 twice"));
    CHECK(anyWarning(*looped, "lists object 3 twice"));
    CHECK(anyWarning(*looped, "lists the catalog (object 1) as one of its pages"));
    CHECK(!looped->rebuilt());
    // The same with the tree packed into an object stream.
    pdfwriter::Layout packed;
    packed.objectStreams = true;
    auto loopedPacked = Document::fromBytes(back.build(top, "", packed));
    CHECK_EQ(loopedPacked->pageCount(), 2);
    CHECK_EQ(loopedPacked->page(0).ref.num, 5);
    CHECK_EQ(loopedPacked->page(1).ref.num, 4);
    CHECK(!loopedPacked->rebuilt());

    // A catalog that names itself as its page tree has lost the tree: the
    // pages are found by reading through the file, with what is left above them.
    RawPdf self;
    const int own = self.add("<< /Type /Catalog /Pages 1 0 R >>");
    self.add("<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 /MediaBox [0 0 300 300] >>");
    self.add("<< /Type /Page /Parent 2 0 R >>");
    self.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] >>");
    auto lost = Document::fromBytes(self.build(own));
    CHECK_EQ(lost->pageCount(), 2);
    CHECK_EQ(lost->page(0).ref.num, 3);
    CHECK_NEAR(lost->page(0).mediaBox.width(), 300, 0);
    CHECK_NEAR(lost->page(1).mediaBox.width(), 200, 0);
    CHECK(anyWarning(*lost, "the list of pages is lost"));
}

TEST(document_dangling_and_circular_references) {
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add("<< /Type /Page /Parent 2 0 R /MediaBox 4 0 R /Rotate 5 0 R /Resources 50 0 R >>");
    pdf.add("[0 0 6 0 R 200]");
    pdf.add("5 0 R");  // refers to itself
    pdf.add("300");
    auto doc = Document::fromBytes(pdf.build(catalog));
    CHECK_EQ(doc->pageCount(), 1);
    CHECK_NEAR(doc->page(0).mediaBox.width(), 300, 0);
    CHECK_EQ(doc->page(0).rotate, 0);
    CHECK(doc->page(0).resources.isNull());
    CHECK(doc->resolve(Object::ref({12345, 0})).isNull());
    CHECK(doc->resolve(Object::ref({-3, 0})).isNull());
}

TEST(document_object_that_is_nowhere_fails_its_page) {
    Writer w;
    w.addPage().font("Helvetica", 12).text(72, 700, "x");
    std::string bytes = w.build();
    // Renumber the content stream's object header without touching the table.
    auto doc = Document::fromBytes(bytes);
    const int contents = static_cast<int>(doc->page(0).dict.asDict().get("Contents").asRef().num);
    const std::string header = "\n" + std::to_string(contents) + " 0 obj";
    bytes.replace(bytes.find(header), header.size(), "\n9 0 obj");
    auto damaged = Document::fromBytes(bytes);
    PageContent c = interpretPage(*damaged, 0);
    CHECK(c.list.runs.empty());
    CHECK_EQ(c.error, "its content cannot be read: object " + std::to_string(contents) +
                          " is not in the file: neither where the cross-reference data says nor anywhere else");
    CHECK(anyWarning(*damaged, "1 object is not where the cross-reference data says; found 0 of them"));
    CHECK(anyWarning(*damaged, "is not in the file"));
    CHECK(!damaged->rebuilt());
}
