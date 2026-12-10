#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "app/script.h"
#include "check.h"
#include "helpers.h"
#include "view/viewer.h"

using namespace minipdf;

namespace {

// A three-page file on disk: Letter, landscape, and a page whose content is
// packed in a way the viewer cannot read yet. Removed when the test ends.
struct SampleFile {
    std::string path;

    explicit SampleFile(const std::string& name) : path(tempPath(name)) {
        pdfwriter::RawPdf pdf;
        const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
        pdf.add(std::string("<< /Type /Pages /Kids [3 0 R 4 0 R 5 0 R] /Count 3 /Resources << /Font << ") +
                standardFonts() + ">> >> >>");
        pdf.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 6 0 R >>");
        pdf.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 800 400] /Contents 7 0 R >>");
        pdf.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 8 0 R >>");
        pdf.addStream("", "BT /F1 24 Tf 72 700 Td (Page one) Tj ET");
        pdf.addStream("", "BT /F1 24 Tf 72 300 Td (Page two) Tj ET");
        pdf.addStream("/Filter /JBIG2Decode", "not really JBIG2");
        std::ofstream(path, std::ios::binary) << pdf.build(catalog);
    }
    ~SampleFile() { std::remove(path.c_str()); }
};

// A file of `count` pages of one size, each with its number on it, and
// whatever else `more` draws. The second page can be given content that is
// damaged but still read to its end.
struct BookFile {
    std::string path;

    BookFile(const std::string& name, int count, const std::string& mediaBox = "[0 0 612 792]",
             bool damagedSecondPage = false, const std::string& more = "")
        : path(tempPath(name)) {
        pdfwriter::RawPdf pdf;
        const int catalog = pdf.reserve();
        const int pages = pdf.reserve();
        std::string kids;
        for (int i = 0; i < count; ++i) {
            const int page = pdf.reserve();
            const std::string text = "BT /F1 24 Tf 72 300 Td (Page " + std::to_string(i + 1) + ") Tj ET" + more;
            // Hexadecimal data without its end marker counts as cut short.
            const int contents = damagedSecondPage && i == 1 ? pdf.addStream("/Filter /ASCIIHexDecode", toHex(text))
                                                             : pdf.addStream("", text);
            pdf.define(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox " + mediaBox +
                                 " /Contents " + std::to_string(contents) + " 0 R >>");
            kids += std::to_string(page) + " 0 R ";
        }
        pdf.define(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R >>");
        pdf.define(pages, "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(count) +
                              " /Resources << /Font << " + standardFonts() + ">> >> >>");
        std::ofstream(path, std::ios::binary) << pdf.build(catalog);
    }
    ~BookFile() { std::remove(path.c_str()); }

    static std::string toHex(const std::string& bytes) {
        static const char digits[] = "0123456789ABCDEF";
        std::string out;
        for (unsigned char c : bytes) {
            out += digits[c >> 4];
            out += digits[c & 15];
        }
        return out;
    }
};

const uint32_t kPaper = 0xFFFFFFFFu, kBackground = 0xFF50545Au, kEdge = 0xFF2B2D30u, kStrip = 0xFF9A2A2Au;

// One row of a picture.
std::vector<uint32_t> row(const Pixmap& p, int y) {
    return std::vector<uint32_t>(p.px.begin() + static_cast<long>(y) * p.w, p.px.begin() + static_cast<long>(y + 1) * p.w);
}

std::string fileBytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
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

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

}  // namespace

TEST(viewer_opens_and_turns_pages) {
    SampleFile file("viewer_pages.pdf");
    Viewer v;
    std::string error;
    CHECK(!v.hasDocument());
    CHECK(v.open(file.path, &error));
    CHECK_EQ(v.pageCount(), 3);
    CHECK_EQ(v.currentPage(), 0);
    CHECK_EQ(v.title(), std::string("viewer_pages.pdf - page 1 of 3 - minipdf"));

    CHECK(v.run(Command::PreviousPage));   // already at the start
    CHECK_EQ(v.currentPage(), 0);
    v.run(Command::NextPage);
    CHECK_EQ(v.currentPage(), 1);
    v.run(Command::NextPage);
    v.run(Command::NextPage);              // already at the end
    CHECK_EQ(v.currentPage(), 2);
    v.run(Command::FirstPage);
    CHECK_EQ(v.currentPage(), 0);
    v.run(Command::LastPage);
    CHECK_EQ(v.currentPage(), 2);
    CHECK_EQ(v.title(), std::string("viewer_pages.pdf - page 3 of 3 - minipdf"));
    v.goToPage(-10);
    CHECK_EQ(v.currentPage(), 0);
    v.goToPage(999);
    CHECK_EQ(v.currentPage(), 2);
    CHECK(!v.run(Command::Quit));
    CHECK(v.run(Command::None));
}

TEST(viewer_failed_open_keeps_the_current_document) {
    SampleFile file("viewer_keep.pdf");
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.goToPage(1);
    CHECK(!v.open(tempPath("no_such_file.pdf"), &error));
    CHECK(contains(error, "cannot open"));
    CHECK(v.hasDocument());
    CHECK_EQ(v.currentPage(), 1);
    CHECK_EQ(v.path(), file.path);
}

TEST(viewer_fits_each_page_to_the_window) {
    SampleFile file("viewer_fit.pdf");
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(500, 700);

    // Portrait page: limited by the width, 12 px of background on each side.
    const Pixmap& page = v.pageImage();
    CHECK_EQ(page.w, 476);
    CHECK_EQ(page.h, 616);
    CHECK_NEAR(v.scale(), 476.0 / 612, 1e-9);

    // Landscape page: limited by the width too.
    v.goToPage(1);
    CHECK(v.needsRedraw());
    CHECK_EQ(v.pageImage().w, 476);
    CHECK_EQ(v.pageImage().h, 238);

    // A wide window: limited by the height.
    v.setViewport(2000, 424);
    CHECK(v.needsRedraw());
    CHECK_EQ(v.pageImage().h, 400);
    CHECK_EQ(v.pageImage().w, 800);
    v.setViewport(2000, 424);
    v.frame();
    v.setViewport(2000, 424);   // the same size again changes nothing
    CHECK(!v.needsRedraw());
}

TEST(viewer_shows_the_pages_one_under_the_other) {
    SampleFile file("viewer_column.pdf");
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(500, 700);
    // A margin of 12, page 1 (616 high), a gap of 16, page 2 (238), a gap,
    // page 3 (616), a margin: 1526 pixels, of which the window shows 700.
    CHECK_EQ(v.scrollPosition(), 0LL);
    CHECK_EQ(v.scrollLimit(), 826LL);

    const Pixmap& frame = v.frame();
    CHECK_EQ(frame.w, 500);
    CHECK_EQ(frame.h, 700);
    CHECK(!v.needsRedraw());
    CHECK_EQ(frame.at(0, 0), kBackground);
    CHECK_EQ(frame.at(499, 699), kBackground);
    CHECK_EQ(frame.at(12, 10), kBackground);
    CHECK_EQ(frame.at(12, 11), kEdge);          // a one-pixel edge around each page
    CHECK_EQ(frame.at(12, 12), kPaper);         // the first page's top-left pixel
    CHECK_EQ(frame.at(11, 12), kEdge);
    CHECK_EQ(frame.at(10, 12), kBackground);
    CHECK_EQ(frame.at(487, 627), kPaper);       // and its bottom-right
    CHECK_EQ(frame.at(488, 627), kEdge);
    CHECK_EQ(frame.at(250, 628), kEdge);
    for (int y = 629; y < 643; ++y) CHECK_EQ(frame.at(250, y), kBackground);   // the gap
    CHECK_EQ(frame.at(250, 643), kEdge);
    CHECK_EQ(frame.at(12, 644), kPaper);        // the second page starts
    CHECK_EQ(frame.at(487, 699), kPaper);       // and runs out of the window

    // Each page is the picture that `save` gives of it.
    const Pixmap first = v.pageImage();
    for (int y : {0, 60, 100, 615}) {
        std::vector<uint32_t> shown = row(frame, 12 + y);
        CHECK(std::vector<uint32_t>(shown.begin() + 12, shown.begin() + 488) == row(first, y));
    }
}

TEST(viewer_scrolls_by_pixels) {
    SampleFile file("viewer_scroll.pdf");
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(500, 700);
    const Pixmap before = v.frame();

    // Scrolling down moves the picture up by as much, and nothing else changes.
    v.scrollBy(100);
    CHECK(v.needsRedraw());
    CHECK_EQ(v.scrollPosition(), 100LL);
    const Pixmap after = v.frame();
    bool same = true;
    for (int y = 0; y < 600; ++y) same = same && row(after, y) == row(before, y + 100);
    CHECK(same);
    CHECK_EQ(after.at(250, 699), kPaper);       // the second page has come further in
    v.scrollBy(-37);
    CHECK_EQ(v.scrollPosition(), 63LL);
    same = true;
    for (int y = 0; y < 637; ++y) same = same && row(v.frame(), y) == row(before, y + 63);
    CHECK(same);

    // It stops at both ends, and where nothing moves nothing is drawn again.
    v.scrollBy(-1000);
    CHECK_EQ(v.scrollPosition(), 0LL);
    CHECK(v.frame().px == before.px);
    v.scrollBy(-1);
    CHECK(!v.needsRedraw());
    v.scrollBy(1000000000000LL);
    CHECK_EQ(v.scrollPosition(), 826LL);
    const Pixmap& end = v.frame();
    CHECK_EQ(end.at(250, 687), kPaper);         // the last row of the last page
    CHECK_EQ(end.at(250, 688), kEdge);
    CHECK_EQ(end.at(250, 689), kBackground);    // and the margin under it
    CHECK_EQ(end.at(250, 699), kBackground);
    v.scrollBy(5);
    CHECK(!v.needsRedraw());
}

TEST(viewer_names_the_page_most_in_view) {
    SampleFile file("viewer_current.pdf");
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(500, 700);
    CHECK_EQ(v.currentPage(), 0);
    v.scrollBy(300);                 // page 1 has 328 of its 616 rows in the window, page 2 is in it whole
    CHECK_EQ(v.currentPage(), 1);
    CHECK_EQ(v.title(), std::string("viewer_current.pdf - page 2 of 3 - minipdf"));
    v.scrollBy(-200);                // 528 of 616 against 156 of 238
    CHECK_EQ(v.currentPage(), 0);
    v.scrollBy(580);                 // page 2 has 202 of 238 in view, page 3 has 482 of 616
    CHECK_EQ(v.currentPage(), 1);
    v.scrollBy(20);                  // 182 of 238 against 502 of 616
    CHECK_EQ(v.currentPage(), 2);
    CHECK_EQ(v.title(), std::string("viewer_current.pdf - page 3 of 3 - minipdf"));

    // Going to a page puts its top at the top of the window, under the margin.
    v.goToPage(1);
    CHECK_EQ(v.currentPage(), 1);
    CHECK_EQ(v.scrollPosition(), 632LL);
    CHECK_EQ(v.frame().at(12, 11), kEdge);
    CHECK_EQ(v.frame().at(12, 12), kPaper);
    // The last page cannot come that far up: the document ends first. It is
    // the current page all the same.
    v.goToPage(2);
    CHECK_EQ(v.scrollPosition(), 826LL);
    CHECK_EQ(v.currentPage(), 2);
    v.run(Command::PreviousPage);
    CHECK_EQ(v.scrollPosition(), 632LL);
    v.scrollBy(50);
    v.goToPage(1);                   // back to the top of the page scrolled into
    CHECK_EQ(v.scrollPosition(), 632LL);
    v.run(Command::LastPage);
    CHECK_EQ(v.scrollPosition(), 826LL);
    v.run(Command::FirstPage);
    CHECK_EQ(v.scrollPosition(), 0LL);
}

TEST(viewer_reaches_the_last_page_by_scrolling) {
    // Four pages to a window: at the end the last four are all in it whole.
    BookFile file("viewer_end.pdf", 9, "[0 0 800 200]");
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(424, 500);         // pages of 400 x 100, 116 apart
    CHECK_EQ(v.scrollLimit(), 12 + 9 * 116 - 16 + 12 - 500LL);
    v.scrollBy(v.scrollLimit() - 1);
    CHECK_EQ(v.currentPage(), 5);    // the first of those that are in the window whole
    v.scrollBy(1);
    CHECK_EQ(v.currentPage(), 8);
    CHECK_EQ(v.title(), std::string("viewer_end.pdf - page 9 of 9 - minipdf"));
}

TEST(viewer_scrolls_by_lines_and_by_windowfuls) {
    BookFile file("viewer_keys.pdf", 12);
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));

    // A window in which a page is limited by the height: the page is 476
    // high and the next starts 492 further down, 8 short of a windowful.
    v.setViewport(400, 500);
    CHECK_EQ(v.scrollStep(), 25);
    v.run(Command::ScrollDown);
    v.run(Command::ScrollDown);
    CHECK_EQ(v.scrollPosition(), 50LL);
    v.run(Command::ScrollUp);
    CHECK_EQ(v.scrollPosition(), 25LL);
    v.run(Command::ScrollUp);
    v.run(Command::ScrollUp);
    CHECK_EQ(v.scrollPosition(), 0LL);

    // From the top of a page a windowful is one page exactly, however often.
    for (int i = 1; i <= 7; ++i) {
        v.run(Command::ScreenDown);
        CHECK_EQ(v.scrollPosition(), i * 492LL);
        CHECK_EQ(v.currentPage(), i);
    }
    CHECK_EQ(v.frame().at(16, 11), kEdge);
    CHECK_EQ(v.frame().at(16, 12), kPaper);
    CHECK_EQ(v.frame().at(16, 487), kPaper);    // the page has the window to itself
    for (int y = 489; y < 500; ++y) CHECK_EQ(v.frame().at(16, y), kBackground);
    for (int i = 6; i >= 0; --i) {
        v.run(Command::ScreenUp);
        CHECK_EQ(v.scrollPosition(), i * 492LL);
        CHECK_EQ(v.currentPage(), i);
    }
    v.run(Command::ScreenUp);
    CHECK_EQ(v.scrollPosition(), 0LL);

    // From elsewhere it is the window less a line step, so that what was at
    // its bottom edge is now near its top.
    v.scrollBy(100);
    v.run(Command::ScreenDown);
    CHECK_EQ(v.scrollPosition(), 575LL);
    v.run(Command::ScreenUp);
    CHECK_EQ(v.scrollPosition(), 100LL);
    // A page that would start within that step is put at the top instead.
    v.scrollBy(-90);                 // at 10: the second page starts at 492
    v.run(Command::ScreenDown);
    CHECK_EQ(v.scrollPosition(), 492LL);
    v.scrollBy(8);                   // at 500: the first page ends at the bottom of the window at 0
    v.run(Command::ScreenUp);
    CHECK_EQ(v.scrollPosition(), 0LL);

    // A taller window, in which a page (376 x 487) leaves room: a windowful
    // never passes anything over.
    v.setViewport(400, 700);
    v.goToPage(0);
    CHECK_EQ(v.scrollStep(), 35);
    v.run(Command::ScreenDown);
    CHECK_EQ(v.scrollPosition(), 665LL);
    v.run(Command::ScreenDown);
    CHECK_EQ(v.scrollPosition(), 1330LL);
    v.run(Command::LastPage);
    const long long end = v.scrollPosition();
    CHECK_EQ(end, v.scrollLimit());
    v.run(Command::ScreenDown);
    v.run(Command::ScrollDown);
    CHECK_EQ(v.scrollPosition(), end);
}

TEST(viewer_keeps_its_place_when_the_window_changes) {
    BookFile file("viewer_resize.pdf", 12);
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(400, 500);         // pages 476 high, 492 apart
    v.goToPage(3);
    v.frame();
    v.setViewport(800, 1000);        // pages 976 high, 992 apart
    CHECK(v.needsRedraw());
    CHECK_EQ(v.currentPage(), 3);
    CHECK_EQ(v.scrollPosition(), 3 * 992LL);    // still at the top of the page
    CHECK_EQ(v.frame().at(30, 12), kPaper);
    CHECK_EQ(v.frame().at(30, 11), kEdge);

    // Part of the way down a page stays as far down it: the top of the
    // window is 400 rows on, which is row 388 of the page.
    v.scrollBy(400);
    CHECK_EQ(v.currentPage(), 3);
    v.setViewport(400, 500);
    CHECK_EQ(v.currentPage(), 3);
    CHECK_EQ(v.scrollPosition(), 12 + 3 * 492LL + 189);   // row 388 of 976 is row 189 of 476
    // At the end of the document it stays at the end.
    v.run(Command::LastPage);
    v.setViewport(300, 900);
    CHECK_EQ(v.currentPage(), 11);
    CHECK_EQ(v.scrollPosition(), v.scrollLimit());
}

TEST(viewer_centres_a_document_shorter_than_the_window) {
    BookFile file("viewer_short.pdf", 2, "[0 0 800 400]");
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(500, 700);
    // Two pages of 476 x 238 with their margins and gap: 516 of the 700 rows.
    CHECK_EQ(v.scrollLimit(), 0LL);
    const Pixmap& frame = v.frame();
    CHECK_EQ(frame.at(250, 102), kBackground);
    CHECK_EQ(frame.at(250, 103), kEdge);
    CHECK_EQ(frame.at(250, 104), kPaper);
    CHECK_EQ(frame.at(250, 341), kPaper);
    CHECK_EQ(frame.at(250, 343), kBackground);
    CHECK_EQ(frame.at(250, 358), kPaper);
    CHECK_EQ(frame.at(250, 595), kPaper);
    CHECK_EQ(frame.at(250, 597), kBackground);
    // There is nowhere to scroll to, but both pages can be gone to.
    v.scrollBy(100);
    v.run(Command::ScreenDown);
    CHECK(!v.needsRedraw());
    CHECK_EQ(v.currentPage(), 0);
    v.run(Command::NextPage);
    CHECK_EQ(v.currentPage(), 1);
    CHECK_EQ(v.scrollPosition(), 0LL);
    CHECK_EQ(v.title(), std::string("viewer_short.pdf - page 2 of 2 - minipdf"));
}

TEST(viewer_marks_a_damaged_page_while_it_is_in_view) {
    BookFile file("viewer_strip.pdf", 4, "[0 0 612 792]", true);
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(400, 500);
    CHECK(!v.content(1)->damage.empty());
    CHECK(v.content(1)->error.empty());
    CHECK_EQ(v.frame().at(0, 499), kBackground);    // only the sound first page is in the window
    v.scrollBy(60);                                 // the damaged one comes in; the first is still the current page
    CHECK_EQ(v.currentPage(), 0);
    CHECK_EQ(v.frame().at(0, 499), kStrip);
    CHECK_EQ(v.title(), std::string("viewer_strip.pdf - page 1 of 4 - minipdf"));
    v.goToPage(1);
    CHECK_EQ(v.frame().at(0, 499), kStrip);
    CHECK_EQ(v.title(), std::string("viewer_strip.pdf - page 2 of 4 (damaged) - minipdf"));
    v.goToPage(2);
    CHECK_EQ(v.frame().at(0, 499), kBackground);
    v.scrollBy(-30);                                // its last rows are back in the window
    CHECK_EQ(v.currentPage(), 2);
    CHECK_EQ(v.frame().at(0, 499), kStrip);
}

TEST(viewer_fits_the_widest_page_to_the_window_across) {
    SampleFile file("viewer_width.pdf");     // 612 x 792, 800 x 400, 612 x 792
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    CHECK(v.zoom() == Zoom::FitWidth);       // how a file opens
    v.setViewport(500, 700);

    // One scale for all three: the one at which the second page, the widest,
    // is as wide as the window less its margins.
    CHECK_NEAR(v.scale(), 476.0 / 800, 1e-9);
    CHECK_EQ(v.pageImage().w, 364);
    CHECK_EQ(v.pageImage().h, 471);
    v.goToPage(1);
    CHECK_NEAR(v.scale(), 476.0 / 800, 1e-9);
    CHECK_EQ(v.pageImage().w, 476);
    CHECK_EQ(v.pageImage().h, 238);
    v.goToPage(2);
    CHECK_NEAR(v.scale(), 476.0 / 800, 1e-9);
    CHECK_EQ(v.pageImage().w, 364);

    // The narrower pages are centred; the widest reaches from margin to margin.
    v.goToPage(0);
    const Pixmap& frame = v.frame();
    CHECK_EQ(frame.at(66, 12), kBackground);
    CHECK_EQ(frame.at(67, 12), kEdge);
    CHECK_EQ(frame.at(68, 12), kPaper);
    CHECK_EQ(frame.at(431, 482), kPaper);       // the first page's last pixel
    CHECK_EQ(frame.at(432, 482), kEdge);
    CHECK_EQ(frame.at(250, 483), kEdge);
    CHECK_EQ(frame.at(250, 484), kBackground);
    CHECK_EQ(frame.at(11, 499), kEdge);
    CHECK_EQ(frame.at(12, 499), kPaper);        // the second page, 16 rows on
    CHECK_EQ(frame.at(487, 499), kPaper);
    CHECK_EQ(frame.at(488, 499), kEdge);

    // A wider window makes every page larger, also taller than the window;
    // a higher one changes nothing but how much of them is in it.
    v.setViewport(1000, 700);
    CHECK_NEAR(v.scale(), 976.0 / 800, 1e-9);
    CHECK_EQ(v.pageImage().w, 747);
    CHECK_EQ(v.pageImage().h, 966);
    CHECK_EQ(v.scrollLimit(), 12 + 966 + 16 + 488 + 16 + 966 + 12 - 700LL);
    v.setViewport(1000, 300);
    CHECK_NEAR(v.scale(), 976.0 / 800, 1e-9);
    CHECK_EQ(v.pageImage().h, 966);
    CHECK_EQ(v.scrollLimit(), 12 + 966 + 16 + 488 + 16 + 966 + 12 - 300LL);

    // Fit page is each page by itself again, and fit width one scale.
    v.run(Command::FitPage);
    CHECK(v.zoom() == Zoom::FitPage);
    CHECK_NEAR(v.scale(), 276.0 / 792, 1e-9);
    v.goToPage(1);
    CHECK_NEAR(v.scale(), 276.0 / 400, 1e-9);
    v.run(Command::FitWidth);
    CHECK(v.zoom() == Zoom::FitWidth);
    CHECK_NEAR(v.scale(), 976.0 / 800, 1e-9);
    v.frame();
    v.run(Command::FitWidth);                   // the zoom it has changes nothing
    CHECK(!v.needsRedraw());
}

TEST(viewer_scrolls_down_through_a_page_taller_than_the_window) {
    BookFile file("viewer_tall.pdf", 5);
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(1200, 400);                // Letter pages of 1176 x 1522: nearly four windows high
    const Pixmap whole = v.pageImage();
    CHECK_EQ(whole.w, 1176);
    CHECK_EQ(whole.h, 1522);
    CHECK_EQ(v.scrollLimit(), 12 + 5 * 1538 - 16 + 12 - 400LL);

    // A windowful at a time, every row of the first page comes by, and each
    // is the row of the page drawn whole: also where the kept pictures of
    // the page meet, 1024 rows down.
    std::vector<bool> seen(1522, false);
    bool same = true, overlap = true;
    long long before = -1;
    while (v.currentPage() < 2) {
        const Pixmap& frame = v.frame();
        const long long top = v.scrollPosition();
        CHECK_EQ(frame.at(11, 200), kEdge);
        if (before >= 0) overlap = overlap && top - before <= 400 && top > before;
        before = top;
        for (int y = 0; y < 400; ++y) {
            const long long pageRow = top + y - 12;
            if (pageRow < 0 || pageRow >= 1522) continue;
            seen[static_cast<size_t>(pageRow)] = true;
            const std::vector<uint32_t> shown = row(frame, y);
            same = same && std::vector<uint32_t>(shown.begin() + 12, shown.begin() + 1188) == row(whole, static_cast<int>(pageRow));
        }
        v.run(Command::ScreenDown);
    }
    CHECK(same);
    CHECK(overlap);                          // no windowful starts below where the last one ended
    CHECK(std::find(seen.begin(), seen.end(), false) == seen.end());
    // The page has ink where the file puts it: "Page 1" at 24 pt, 300 pt up.
    const InkBox box = inkBox(whole);
    CHECK_NEAR(box.y1, (792 - 300 + 0.208 * 24) * 1176 / 612, 2);
    CHECK_NEAR(box.x0, (72 + 2.1) * 1176 / 612, 2);

    // Going to a page puts its top at the top; a windowful that would start
    // a page within its last lines starts at the page.
    v.goToPage(3);
    CHECK_EQ(v.scrollPosition(), 3 * 1538LL);
    v.scrollBy(1538 - 390);
    v.run(Command::ScreenDown);
    CHECK_EQ(v.scrollPosition(), 4 * 1538LL);
    CHECK_EQ(v.currentPage(), 4);
    v.run(Command::LastPage);
    CHECK_EQ(v.scrollPosition(), 4 * 1538LL);   // the last page is taller than the window: its top is reached
    v.scrollBy(1000000);
    CHECK_EQ(v.scrollPosition(), v.scrollLimit());
    CHECK_EQ(v.frame().at(12, 387), kPaper);    // its last row, the margin under it
    CHECK_EQ(v.frame().at(12, 389), kBackground);
}

TEST(viewer_keeps_only_the_part_of_a_tall_page_near_the_window) {
    // Two pages of the greatest height a PDF allows, 200 inches: at the
    // window's width each is 776 x 18259 pixels, 57 MB as one picture.
    BookFile file("viewer_long.pdf", 2, "[0 0 612 14400]");
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(800, 600);
    CHECK_EQ(v.scrollLimit(), 12 + 2 * 18259 + 16 + 12 - 600LL);
    CHECK_EQ(v.keptPixelsLimit(), size_t(800) * (600 + 4096));
    v.frame();
    CHECK_EQ(v.keptPixels(), size_t(776) * 1024);            // the first 1024 rows, no more
    CHECK(v.idleWork());                                     // the next 1024
    CHECK(!v.idleWork());                                    // and nothing above the first
    CHECK_EQ(v.keptPixels(), size_t(776) * 2048);

    // To the end and back, by lines, by windowfuls and by jumps: never more
    // than the limit, and with idle time the pieces above and below are there.
    size_t most = 0;
    auto look = [&] {
        v.frame();
        while (v.idleWork()) {}
        most = std::max(most, v.keptPixels());
        CHECK(!v.needsRedraw());
    };
    for (int i = 0; i < 40; ++i) {
        v.run(Command::ScreenDown);
        look();
    }
    for (int i = 0; i < 100; ++i) {
        v.run(Command::ScrollDown);
        look();
    }
    v.run(Command::LastPage);
    look();
    v.scrollBy(1000000);
    look();
    CHECK_EQ(v.currentPage(), 1);
    for (int i = 0; i < 70; ++i) {
        v.run(Command::ScreenUp);
        look();
    }
    CHECK(most <= v.keptPixelsLimit());
    CHECK(most >= size_t(776) * 3 * 1024);                   // what is in the window and a piece either side

    // The text near the foot of the first page is where the file puts it:
    // 300 pt up, which is 17879 rows down, in the eighteenth piece.
    v.goToPage(0);
    v.scrollBy(17879 - 300);
    const Pixmap& frame = v.frame();
    long dark = 0;
    int firstRow = 600, lastRow = 0;
    for (int y = 0; y < 600; ++y) {
        for (int x = 20; x < 780; ++x) {
            if ((frame.at(x, y) & 0xFF) > 96) continue;
            ++dark;
            firstRow = std::min(firstRow, y);
            lastRow = std::max(lastRow, y);
        }
    }
    CHECK(dark > 300);
    CHECK_NEAR(firstRow, 300 + 12 - 0.718 * 24 * 776 / 612, 2);    // the top of the P
    CHECK_NEAR(lastRow, 300 + 12 + 0.208 * 24 * 776 / 612, 2);     // the foot of the g
}

TEST(viewer_keeps_its_place_when_the_zoom_changes) {
    BookFile file("viewer_zoom.pdf", 6);
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(1200, 400);                // fit width: 1176 x 1522, 1538 apart
    v.goToPage(2);
    v.scrollBy(700);
    CHECK_EQ(v.currentPage(), 2);
    v.frame();
    v.setZoom(Zoom::FitPage);                // fit page: 291 x 376, 392 apart
    CHECK(v.needsRedraw());
    CHECK_EQ(v.currentPage(), 2);
    // The top of the window was row 688 of the page: row 170 of 376.
    CHECK_EQ(v.scrollPosition(), 12 + 2 * 392LL + 170);
    v.setZoom(Zoom::FitWidth);
    CHECK_EQ(v.currentPage(), 2);
    CHECK_EQ(v.scrollPosition(), 2 * 1538LL + 700);   // and back to the very row
    // The top of a page stays the top of the page.
    v.goToPage(4);
    v.setZoom(Zoom::FitPage);
    CHECK_EQ(v.scrollPosition(), 4 * 392LL);
    v.setZoom(Zoom::FitWidth);
    CHECK_EQ(v.scrollPosition(), 4 * 1538LL);

    // A window that is only made higher shows more of the same pages.
    v.scrollBy(321);
    const long long position = v.scrollPosition();
    v.frame();
    const size_t glyphs = v.glyphCache().entries();
    v.setViewport(1200, 600);
    CHECK_EQ(v.scrollPosition(), position);
    v.frame();
    CHECK_EQ(v.glyphCache().entries(), glyphs);
}

// The bounds of the pixels darker than the window's background within a
// part of a picture: text, where the part holds no edge of a page.
InkBox darkBox(const Pixmap& p, int x0, int y0, int x1, int y1) {
    InkBox box{p.w, p.h, 0, 0, 0};
    for (int y = std::max(y0, 0); y < std::min(y1, p.h); ++y) {
        for (int x = std::max(x0, 0); x < std::min(x1, p.w); ++x) {
            const uint32_t v = p.at(x, y);
            if ((v & 0xFF) > 64 || ((v >> 8) & 0xFF) > 64 || ((v >> 16) & 0xFF) > 64) continue;
            box.x0 = std::min(box.x0, x);
            box.y0 = std::min(box.y0, y);
            box.x1 = std::max(box.x1, x + 1);
            box.y1 = std::max(box.y1, y + 1);
            ++box.pixels;
        }
    }
    return box;
}

TEST(viewer_zooms_in_steps_about_the_middle_of_the_window) {
    BookFile file("viewer_steps.pdf", 6);
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(800, 600);                 // fit width: pages of 776 x 1004, 1020 apart
    const double fitted = 776.0 / 612;
    v.goToPage(2);
    v.scrollBy(300);
    CHECK_EQ(v.scrollPosition(), 2340LL);    // the middle of the window is row 588 of the third page
    const Pixmap before = v.frame();

    // A step is a fifth larger, for every page, and the zoom no longer follows the window.
    v.zoomBy(1);
    CHECK(v.needsRedraw());
    CHECK(v.zoom() == Zoom::Stepped);
    CHECK_NEAR(v.scale(), fitted * 1.2, 1e-12);
    CHECK_EQ(v.pageImage().w, 931);
    CHECK_EQ(v.pageImage().h, 1205);
    CHECK_EQ(v.currentPage(), 2);
    // Row 588 of 1004 is row 706 of 1205, and the third page now starts at
    // 12 + 2 * 1221: that row is in the middle of the window again.
    CHECK_EQ(v.scrollPosition(), 12 + 2 * 1221 + 706 - 300LL);
    // Across, the middle of the page was in the middle, and is: the pages
    // are 155 pixels wider than the window with their margins, half of it
    // off either side.
    CHECK_EQ(v.scrollLeftLimit(), 931 + 24 - 800LL);
    CHECK_EQ(v.scrollLeft(), 78LL);
    v.goToPage(0);
    CHECK_NEAR(v.scale(), fitted * 1.2, 1e-12);
    v.setViewport(900, 500);                 // the window's size no longer changes the scale
    CHECK_NEAR(v.scale(), fitted * 1.2, 1e-12);
    CHECK_EQ(v.scrollLeftLimit(), 931 + 24 - 900LL);
    v.setViewport(800, 600);

    // Steps in and steps out again lead back to exactly where they began.
    v.goToPage(2);
    v.scrollBy(300 * 1221 / 1020);
    v.zoomBy(-1);
    CHECK_EQ(v.scale(), fitted);
    v.setZoom(Zoom::FitWidth);
    v.goToPage(2);
    v.scrollBy(300);
    CHECK(v.frame().px == before.px);
    for (int steps : {1, 3, -5, 2, -4, 3}) v.zoomBy(steps);
    CHECK_EQ(v.scale(), fitted);
    CHECK_EQ(v.scrollPosition(), 2340LL);
    CHECK_EQ(v.scrollLeft(), 0LL);
    CHECK(v.frame().px == before.px);
    CHECK(v.zoom() == Zoom::Stepped);        // though it looks the same, it stays where it was put
    v.run(Command::ZoomIn);
    v.run(Command::ZoomIn);
    CHECK_NEAR(v.scale(), fitted * 1.44, 1e-12);
    v.run(Command::ZoomOut);
    CHECK_NEAR(v.scale(), fitted * 1.2, 1e-12);

    // W goes back to the fitted width, with nothing off to the side.
    v.run(Command::FitWidth);
    CHECK(v.zoom() == Zoom::FitWidth);
    CHECK_EQ(v.scale(), fitted);
    CHECK_EQ(v.scrollLeft(), 0LL);
    CHECK_EQ(v.scrollLeftLimit(), 0LL);
}

TEST(viewer_keeps_what_is_read_in_place_while_zooming) {
    BookFile file("viewer_spot.pdf", 6);
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(800, 600);
    v.goToPage(3);
    // "Page 4" on the fourth page, as the window has it at fit width.
    const InkBox text = inkBox(v.pageImage());
    CHECK(text.pixels > 500);
    // Scroll its foot to the middle row of the window.
    v.scrollBy(12 + text.y1 - 300);
    const double middleX = 400, middleY = 300;
    const double left = 12 + text.x0 - middleX, right = 12 + text.x1 - middleX;   // from the middle of the window
    const double top = text.y0 - text.y1;
    for (int steps : {0, 1, 1, -3, -1, 2, 2}) {
        v.zoomBy(steps);
        const double grown = v.scale() / (776.0 / 612);
        // Where the text has to be if the point in the middle has not moved.
        const double x0 = middleX + left * grown, x1 = middleX + right * grown, y0 = middleY + top * grown;
        const InkBox now = darkBox(v.frame(), static_cast<int>(x0) - 10, static_cast<int>(y0) - 10,
                                   static_cast<int>(x1) + 10, static_cast<int>(middleY) + 10);
        CHECK(now.pixels > 100);
        if (x0 > 3) CHECK_NEAR(now.x0, x0, 2.5);    // two steps in, its first letter is off to the left
        CHECK_NEAR(now.x1, x1, 2.5);
        CHECK_NEAR(now.y0, y0, 2.5);
        CHECK_NEAR(now.y1, middleY, 2.5);
        CHECK_EQ(v.currentPage(), 3);
    }

    // At the very top of the document the middle cannot be kept when
    // zooming out, since nothing is above the first page; zooming in
    // again finds it all the same.
    v.setZoom(Zoom::FitWidth);
    v.goToPage(0);
    v.scrollBy(40);
    const Pixmap before = v.frame();
    v.zoomBy(-2);
    CHECK_EQ(v.scrollPosition(), 0LL);
    v.zoomBy(2);
    CHECK_EQ(v.scrollPosition(), 40LL);
    CHECK(v.frame().px == before.px);
    // After scrolling, the middle is wherever the window now is.
    v.zoomBy(-2);
    v.scrollBy(100);
    v.zoomBy(2);
    CHECK(v.scrollPosition() != 40LL);
}

TEST(viewer_keeps_its_place_while_the_window_is_dragged_narrower) {
    BookFile file("viewer_drag.pdf", 400);
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(717, 921);                 // fit width: pages of 693 x 897, 913 apart
    v.goToPage(199);
    v.scrollBy(120);                         // the top of the window is row 108 of page 200
    CHECK_EQ(v.scrollPosition(), 199 * 913LL + 120);
    const Pixmap before = v.frame();

    // The edge of a window that is dragged gives a new size for every pixel
    // it passes. At the end the pages are 356 x 461, 477 apart, and row 108
    // of 897 is row 56 of 461: what a single change of size gives.
    for (int w = 716; w >= 380; --w) v.setViewport(w, 921);
    CHECK_EQ(v.currentPage(), 199);
    CHECK_EQ(v.scrollPosition(), 12 + 199 * 477LL + 56);
    // Dragged back, the window is where it started, to the pixel.
    for (int w = 381; w <= 717; ++w) v.setViewport(w, 921);
    CHECK_EQ(v.scrollPosition(), 199 * 913LL + 120);
    CHECK(v.frame().px == before.px);
    // The same for a hand that goes back and forth on the way, and for a
    // corner, which changes the height as well.
    for (int round = 0; round < 6; ++round) {
        for (int w = 717; w >= 500 - 20 * round; w -= 1 + round) v.setViewport(w, 921 - (717 - w) / 2);
        for (int w = 500 - 20 * round; w <= 640; w += 2) v.setViewport(w, 921 - (717 - w) / 2);
    }
    v.setViewport(380, 921);
    CHECK_EQ(v.scrollPosition(), 12 + 199 * 477LL + 56);
    v.setViewport(717, 921);
    CHECK_EQ(v.scrollPosition(), 199 * 913LL + 120);

    // Once the window has been scrolled, its place is where it then is:
    // 40 rows on at the small size is row 96 of 461, and row 187 of 897.
    v.setViewport(380, 921);
    v.scrollBy(40);
    v.setViewport(717, 921);
    CHECK_EQ(v.scrollPosition(), 12 + 199 * 913LL + 187);

    // Between fit width and fit page as well: there and back is the same row.
    v.setZoom(Zoom::FitPage);
    v.setZoom(Zoom::FitWidth);
    CHECK_EQ(v.scrollPosition(), 12 + 199 * 913LL + 187);

    // A higher window near the end of the document stops at the end, and
    // made lower again is back where it was.
    v.goToPage(398);
    v.scrollBy(500);
    const long long nearEnd = v.scrollPosition();
    CHECK(nearEnd < v.scrollLimit());
    for (int h = 922; h <= 1500; ++h) v.setViewport(717, h);
    CHECK_EQ(v.scrollPosition(), v.scrollLimit());
    for (int h = 1499; h >= 921; --h) v.setViewport(717, h);
    CHECK_EQ(v.scrollPosition(), nearEnd);
}

TEST(viewer_keeps_the_line_at_the_top_of_the_window_when_it_is_resized) {
    BookFile file("viewer_topline.pdf", 400);
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(717, 921);
    const double fitted = 693.0 / 612;
    v.goToPage(199);
    // "Page 200" on its page, as the window has it at fit width.
    const InkBox text = inkBox(v.pageImage());
    CHECK(text.pixels > 500);
    // Scroll it to the top of the window, its top in the first row.
    v.scrollBy(12 + text.y0);
    const int current = v.currentPage();
    struct Size {
        int w, h;
    };
    // Wider, much narrower, wide and low, narrow and high, and as it was.
    for (Size size : {Size{1400, 921}, Size{380, 921}, Size{1900, 300}, Size{300, 1100}, Size{717, 921}}) {
        v.setViewport(size.w, size.h);
        const double grown = v.scale() / fitted;
        // Where the text has to be if it is still whole at the top of the window.
        const double x0 = 12 + text.x0 * grown, x1 = 12 + text.x1 * grown, y1 = (text.y1 - text.y0) * grown;
        const Pixmap& frame = v.frame();
        Pixmap part(static_cast<int>(x1 - x0) + 20, static_cast<int>(y1) + 10, 0xFFFFFFFF);
        for (int y = 0; y < part.h; ++y) {
            for (int x = 0; x < part.w; ++x) part.px[static_cast<size_t>(y) * part.w + x] = frame.at(static_cast<int>(x0) - 10 + x, y);
        }
        const InkBox now = inkBox(part);
        CHECK(now.pixels > 50);
        CHECK_NEAR(now.y0, 0, 1.5);
        CHECK_NEAR(now.y1, y1, 1.5);
        CHECK_NEAR(now.x0, 10 + x0 - static_cast<int>(x0), 1.5);
        CHECK_NEAR(now.x1, 10 + x1 - static_cast<int>(x0), 1.5);
        CHECK_EQ(v.currentPage(), current);
    }
    CHECK_EQ(v.scrollPosition(), 199 * 913LL + 12 + text.y0);
}

TEST(viewer_scrolls_sideways_when_pages_are_wider_than_the_window) {
    BookFile file("viewer_sideways.pdf", 6);
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(800, 600);
    v.goToPage(1);

    // Fitted to the width there is nowhere to go sideways, and the arrow
    // keys turn pages.
    CHECK_EQ(v.scrollLeftLimit(), 0LL);
    v.frame();
    v.scrollSideways(50);
    v.run(Command::PanRight);
    v.run(Command::PanLeft);
    CHECK(!v.needsRedraw());
    v.run(Command::Right);
    CHECK_EQ(v.currentPage(), 2);
    v.run(Command::Left);
    CHECK_EQ(v.currentPage(), 1);

    // Two steps in, the pages are 1117 wide: 341 pixels of the column do not fit.
    v.zoomBy(2);
    CHECK_EQ(v.scrollLeftLimit(), 1117 + 24 - 800LL);
    CHECK_EQ(v.scrollLeft(), 171LL);         // the middle stayed in the middle
    v.scrollSideways(-1000);
    CHECK_EQ(v.scrollLeft(), 0LL);
    const Pixmap leftmost = v.frame();
    CHECK_EQ(leftmost.at(11, 300), kEdge);   // the page's left edge, a margin in
    CHECK_EQ(leftmost.at(12, 300), kPaper);
    CHECK_EQ(leftmost.at(799, 300), kPaper);
    v.scrollSideways(-5);
    CHECK(!v.needsRedraw());

    // Scrolling right moves the picture left by as much, and nothing else.
    v.scrollSideways(137);
    CHECK(v.needsRedraw());
    const Pixmap moved = v.frame();
    bool same = true;
    for (int y = 0; y < 600; ++y) {
        for (int x = 0; x < 800 - 137; ++x) same = same && moved.at(x, y) == leftmost.at(x + 137, y);
    }
    CHECK(same);
    v.scrollSideways(100000);
    CHECK_EQ(v.scrollLeft(), 341LL);
    CHECK_EQ(v.frame().at(787, 300), kPaper);       // the page's right edge and its margin
    CHECK_EQ(v.frame().at(788, 300), kEdge);
    CHECK_EQ(v.frame().at(789, 300), kBackground);

    // The arrow keys now move across by a line step, and N and P still turn pages.
    const int page = v.currentPage();
    v.run(Command::Left);
    CHECK_EQ(v.scrollLeft(), 341LL - 30);
    v.run(Command::PanLeft);
    CHECK_EQ(v.scrollLeft(), 341LL - 60);
    v.run(Command::Right);
    v.run(Command::PanRight);
    v.run(Command::Right);
    CHECK_EQ(v.scrollLeft(), 341LL);
    CHECK_EQ(v.currentPage(), page);
    v.run(Command::NextPage);
    CHECK_EQ(v.currentPage(), page + 1);
    CHECK_EQ(v.scrollLeft(), 341LL);         // going to a page does not move the window across
    // Scrolling down does not either.
    v.scrollBy(500);
    CHECK_EQ(v.scrollLeft(), 341LL);
    // A wider window has less left over, and one wide enough nothing.
    v.setViewport(1000, 600);
    CHECK_EQ(v.scrollLeft(), 141LL);
    v.setViewport(1200, 600);
    CHECK_EQ(v.scrollLeftLimit(), 0LL);
    CHECK_EQ(v.frame().at((1200 - 1117) / 2, 300), kPaper);   // the pages centred
    CHECK_EQ(v.frame().at((1200 - 1117) / 2 - 1, 300), kEdge);
}

TEST(viewer_keeps_only_the_tiles_near_the_window_when_zoomed_far_in) {
    // Pages with lines of large type from edge to edge, so that there is
    // ink wherever tiles meet.
    std::string lines = " BT /F2 90 Tf 1 0 0 1 10 700 Tm 80 TL";
    for (int i = 0; i < 9; ++i) lines += " (Tiles meet here) '";
    lines += " ET";
    BookFile file("viewer_tiles.pdf", 4, "[0 0 612 792]", false, lines);
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(800, 600);
    v.zoomBy(8);                             // 4.3 times the fitted width
    const Pixmap whole = v.pageImage();      // 14 million pixels as one picture
    CHECK_EQ(whole.w, 3337);
    CHECK_EQ(whole.h, 4318);
    CHECK_EQ(v.scrollLeftLimit(), 3337 + 24 - 800LL);
    const size_t limit = size_t(2048) * (600 + 4096);     // two tiles across, the window's rows and four tiles down
    CHECK_EQ(v.keptPixelsLimit(), limit);
    // There is ink on both sides of each line where tiles meet.
    for (int seam : {1024, 2048}) {
        long across = 0, down = 0;
        for (int i = 0; i < whole.w; ++i) across += whole.at(i, seam - 1) != kPaper && whole.at(i, seam) != kPaper ? 1 : 0;
        for (int i = 0; i < whole.h; ++i) down += whole.at(seam - 1, i) != kPaper && whole.at(seam, i) != kPaper ? 1 : 0;
        CHECK(across > 20);
        CHECK(down > 20);
    }

    // What the window shows is the part of the page it is over, also
    // where four tiles meet in it. Type this large (490 pixels to the em)
    // is not kept as glyph pictures but drawn where it goes, and a tile
    // draws it from another corner than the whole page does: a pixel here
    // and there comes out one level of 255 apart, and none by more.
    v.goToPage(0);
    size_t most = 0;
    long apart = 0, compared = 0;
    int furthest = 0;
    auto look = [&] {
        const Pixmap& frame = v.frame();
        const long long x0 = v.scrollLeft() - 12, y0 = v.scrollPosition() - 12;   // the window's corner on the page
        for (int y = 0; y < 600; ++y) {
            for (int x = 0; x < 800; ++x) {
                const long long px = x0 + x, py = y0 + y;
                if (px < 0 || px >= whole.w || py < 0 || py >= whole.h) continue;
                ++compared;
                const uint32_t shown = frame.at(x, y), drawn = whole.at(static_cast<int>(px), static_cast<int>(py));
                if (shown == drawn) continue;
                ++apart;
                for (int shift = 0; shift < 24; shift += 8) {
                    furthest = std::max(furthest, std::abs(static_cast<int>((shown >> shift) & 255) -
                                                           static_cast<int>((drawn >> shift) & 255)));
                }
            }
        }
        while (v.idleWork()) {}
        most = std::max(most, v.keptPixels());
        CHECK(!v.needsRedraw());
    };
    v.scrollSideways(-100000);
    for (long long y : {0LL, 2048LL - 300, 1024LL - 300, 3072LL - 300}) {
        v.scrollBy(y - v.scrollPosition());
        for (long long x : {0LL, 1024LL - 400, 2048LL - 400, 100000LL}) {
            v.scrollSideways(x - v.scrollLeft());
            look();
        }
    }
    CHECK(compared > 16 * 700 * 500);
    CHECK(apart * 100000 < compared);        // fewer than one in a hundred thousand
    CHECK(furthest <= 1);
    // Through all four pages by windowfuls, back by lines along the right
    // edge: never more than the limit.
    v.goToPage(0);
    for (int i = 0; i < 40; ++i) {
        v.run(Command::ScreenDown);
        v.run(i % 3 == 0 ? Command::PanRight : Command::PanLeft);
        v.frame();
        while (v.idleWork()) {}
        most = std::max(most, v.keptPixels());
    }
    v.run(Command::LastPage);
    for (int i = 0; i < 60; ++i) {
        v.run(Command::ScrollUp);
        v.frame();
        while (v.idleWork()) {}
        most = std::max(most, v.keptPixels());
    }
    CHECK(most <= limit);
    CHECK(most >= size_t(800) * 600);
    // With the tiles above and below prepared, a windowful down draws no glyph.
    const size_t hits = v.glyphCache().hits(), misses = v.glyphCache().misses();
    v.scrollBy(500);
    v.frame();
    CHECK_EQ(v.glyphCache().hits(), hits);
    CHECK_EQ(v.glyphCache().misses(), misses);
    // Zoomed in further the limit is the same, though a page is now 6919 x
    // 8954, four times the limit.
    v.zoomBy(4);
    CHECK_EQ(v.pageImage().w / 100, 69);
    CHECK_EQ(v.keptPixelsLimit(), limit);
    for (int i = 0; i < 12; ++i) {
        v.run(Command::ScreenDown);
        v.run(Command::Right);
        v.frame();
        while (v.idleWork()) {}
        CHECK(v.keptPixels() <= limit);
    }
}

TEST(viewer_stops_zooming_at_its_limits) {
    BookFile file("viewer_limits.pdf", 3);
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(400, 400);
    v.goToPage(1);
    v.zoomBy(1000);
    CHECK(v.scale() <= 64 && v.scale() > 64 / 1.2);       // 64 pixels to the point: a Letter page 39,000 wide
    const double largest = v.scale();
    InkBox box = inkBox(v.frame());
    CHECK_EQ(v.frame().w, 400);
    CHECK(v.keptPixels() <= v.keptPixelsLimit());
    v.frame();
    v.zoomBy(1);
    CHECK(!v.needsRedraw());                               // no further
    CHECK_EQ(v.scale(), largest);
    v.run(Command::ScreenDown);
    v.run(Command::Right);
    v.frame();
    CHECK(v.keptPixels() <= v.keptPixelsLimit());
    v.zoomBy(-1000);
    CHECK(v.scale() >= 0.1 && v.scale() < 0.1 * 1.2);      // a tenth of a pixel to the point: 61 x 79
    const double smallest = v.scale();
    CHECK_EQ(v.scrollLimit(), 0LL);                        // all three pages in the window, centred
    box = inkBox(v.frame());
    CHECK(box.pixels > 400 * 400 / 2);
    v.frame();
    v.zoomBy(-1);
    CHECK(!v.needsRedraw());
    CHECK_EQ(v.scale(), smallest);
    v.zoomBy(3);
    CHECK_NEAR(v.scale(), smallest * 1.728, 1e-9);

    // Another file opens fitted to the width, not at the steps of the last.
    BookFile other("viewer_limits_other.pdf", 2);
    CHECK(v.open(other.path, &error));
    CHECK(v.zoom() == Zoom::FitWidth);
    CHECK_NEAR(v.scale(), 376.0 / 612, 1e-12);
    // And with no file open there is nothing to zoom.
    Viewer empty;
    empty.zoomBy(3);
    empty.scrollSideways(10);
    empty.run(Command::ZoomIn);
    empty.run(Command::Left);
    CHECK(empty.zoom() == Zoom::FitWidth);
}

TEST(viewer_shows_the_text_of_the_page) {
    SampleFile file("viewer_text.pdf");
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(636, 816);  // 100%
    InkBox box = inkBox(v.pageImage());
    // "Page one" at 24 pt from (72, 700): the P's stem starts 2 pt right of the origin.
    CHECK_NEAR(box.x0, 72 + 2.1, 1.01);
    CHECK_NEAR(box.y0, 792 - 700 - 0.718 * 24, 1.01);
    CHECK_NEAR(box.y1, 792 - 700 + 0.208 * 24, 1.01);  // the g reaches below the baseline

    v.goToPage(1);
    const Pixmap second = v.pageImage();
    v.goToPage(0);
    CHECK(!(second.px == v.pageImage().px));
}

TEST(viewer_prepares_neighbouring_pages_when_idle) {
    SampleFile file("viewer_idle.pdf");
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(300, 400);
    v.goToPage(1);
    v.frame();              // pages 2 and 3 are in the window
    CHECK(v.idleWork());    // page 1, above it
    CHECK(!v.idleWork());   // nothing left
    CHECK(!v.needsRedraw());
    v.setViewport(310, 400);
    v.frame();
    CHECK(v.idleWork());    // it is prepared again at the new size
    v.goToPage(0);
    v.frame();              // page 1 and the first rows of page 2
    CHECK(!v.idleWork());   // page 3, below them, is still there from before

    // In a longer file: the page below the window first, then the one above.
    BookFile book("viewer_idle_book.pdf", 12);
    CHECK(v.open(book.path, &error));
    v.setViewport(400, 500);
    v.goToPage(5);
    const Pixmap shown = v.frame();
    CHECK(v.idleWork());
    CHECK(v.idleWork());
    CHECK(!v.idleWork());
    CHECK(!v.needsRedraw());
    // Scrolling into either then draws nothing new.
    const size_t glyphs = v.glyphCache().entries();
    v.scrollBy(300);
    v.frame();
    v.scrollBy(-600);
    v.frame();
    CHECK_EQ(v.glyphCache().entries(), glyphs);
    v.scrollBy(300);
    CHECK(v.frame().px == shown.px);
}

TEST(viewer_says_why_a_page_cannot_be_shown) {
    SampleFile file("viewer_notice.pdf");
    Viewer v;
    v.setZoom(Zoom::FitPage);
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(636, 816);
    v.goToPage(2);
    CHECK(contains(v.content(2)->error, "JBIG2Decode"));
    InkBox box = inkBox(v.pageImage());
    CHECK(box.pixels > 200);            // a notice is drawn on the page
    CHECK(box.y1 < 150);                // near its top
}

TEST(window_key_bindings) {
    CHECK(Window::commandForKey(SDLK_DOWN, false) == Command::ScrollDown);
    CHECK(Window::commandForKey(SDLK_j, false) == Command::ScrollDown);
    CHECK(Window::commandForKey(SDLK_UP, false) == Command::ScrollUp);
    CHECK(Window::commandForKey(SDLK_k, false) == Command::ScrollUp);
    CHECK(Window::commandForKey(SDLK_PAGEDOWN, false) == Command::ScreenDown);
    CHECK(Window::commandForKey(SDLK_SPACE, false) == Command::ScreenDown);
    CHECK(Window::commandForKey(SDLK_SPACE, true) == Command::ScreenUp);
    CHECK(Window::commandForKey(SDLK_PAGEUP, false) == Command::ScreenUp);
    CHECK(Window::commandForKey(SDLK_BACKSPACE, false) == Command::ScreenUp);
    CHECK(Window::commandForKey(SDLK_n, false) == Command::NextPage);
    CHECK(Window::commandForKey(SDLK_p, false) == Command::PreviousPage);
    CHECK(Window::commandForKey(SDLK_RIGHT, false) == Command::Right);
    CHECK(Window::commandForKey(SDLK_LEFT, false) == Command::Left);
    CHECK(Window::commandForKey(SDLK_l, false) == Command::PanRight);
    CHECK(Window::commandForKey(SDLK_h, false) == Command::PanLeft);
    // Ctrl with the plus key, which on most keyboards is the = key, or the
    // keypad's; with or without Shift.
    CHECK(Window::commandForKey(SDLK_PLUS, false, true) == Command::ZoomIn);
    CHECK(Window::commandForKey(SDLK_PLUS, true, true) == Command::ZoomIn);
    CHECK(Window::commandForKey(SDLK_EQUALS, false, true) == Command::ZoomIn);
    CHECK(Window::commandForKey(SDLK_EQUALS, true, true) == Command::ZoomIn);
    CHECK(Window::commandForKey(SDLK_KP_PLUS, false, true) == Command::ZoomIn);
    CHECK(Window::commandForKey(SDLK_MINUS, false, true) == Command::ZoomOut);
    CHECK(Window::commandForKey(SDLK_KP_MINUS, false, true) == Command::ZoomOut);
    CHECK(Window::commandForKey(SDLK_0, false, true) == Command::FitWidth);
    CHECK(Window::commandForKey(SDLK_EQUALS, false, false) == Command::None);   // not without Ctrl
    CHECK(Window::commandForKey(SDLK_MINUS, false, false) == Command::None);
    CHECK(Window::commandForKey(SDLK_DOWN, false, true) == Command::ScrollDown);   // Ctrl changes no other key
    CHECK(Window::commandForKey(SDLK_HOME, false) == Command::FirstPage);
    CHECK(Window::commandForKey(SDLK_END, false) == Command::LastPage);
    CHECK(Window::commandForKey(SDLK_w, false) == Command::FitWidth);
    CHECK(Window::commandForKey(SDLK_f, false) == Command::FitPage);
    CHECK(Window::commandForKey(SDLK_q, false) == Command::Quit);
    CHECK(Window::commandForKey(SDLK_ESCAPE, false) == Command::Quit);
    CHECK(Window::commandForKey(SDLK_x, false) == Command::None);
}

// The window itself, on SDL's video driver that needs no display: the events
// a person causes are put in SDL's queue and the window reads them from it.
TEST(window_scrolls_with_the_wheel_and_the_keys) {
    BookFile file("window_wheel.pdf", 12);
    SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
    Session session;
    std::string error;
    if (!session.open(file.path, &error)) {
        CHECK(contains(error, "cannot start the display"));   // an SDL built without that driver
        return;
    }
    Viewer& v = session.viewer;
    // The window opens in the shape of the page with its margins, so that
    // the first page, fitted to the width, has the window to itself.
    {
        const int w = v.viewportWidth(), h = v.viewportHeight();
        CHECK_EQ(w, static_cast<int>((h - 24) * 612.0 / 792) + 24);
        session.window->present();
        Pixmap opened;
        CHECK(session.window->screenshot(opened, &error));
        CHECK_EQ(opened.at(12, 12), kPaper);
        CHECK_EQ(opened.at(w - 13, 12), kPaper);
        CHECK_EQ(opened.at(12, h - 15), kPaper);        // the page ends within two rows of the margin
        CHECK_EQ(opened.at(12, h - 11), kBackground);
        CHECK_EQ(opened.at(12, h - 1), kBackground);    // and the next page is out of sight
    }
    session.window->resize(400, 500);
    CHECK_EQ(v.viewportWidth(), 400);
    CHECK_EQ(v.viewportHeight(), 500);
    CHECK_EQ(v.scrollStep(), 25);

    auto wheel = [&](float notches) {
        SDL_Event event{};
        event.type = SDL_MOUSEWHEEL;
        event.wheel.y = static_cast<Sint32>(notches);
        event.wheel.preciseY = notches;
        SDL_PushEvent(&event);
    };
    auto key = [&](SDL_Keycode code, Uint16 mod = KMOD_NONE) {
        SDL_Event event{};
        event.type = SDL_KEYDOWN;
        event.key.keysym.sym = code;
        event.key.keysym.mod = mod;
        SDL_PushEvent(&event);
    };
    auto shown = [&] {
        CHECK(session.window->pump(0));
        session.window->present();
        Pixmap shot;
        CHECK(session.window->screenshot(shot, &error));
        return shot;
    };

    const Pixmap start = shown();
    CHECK_EQ(start.w, 400);
    CHECK_EQ(start.at(12, 12), kPaper);
    wheel(-1);                               // a notch towards the user: three line steps down
    Pixmap now = shown();
    CHECK_EQ(v.scrollPosition(), 75LL);
    bool same = true;
    for (int y = 0; y < 425; ++y) same = same && row(now, y) == row(start, y + 75);
    CHECK(same);                             // and that is what the window shows
    wheel(-1);
    wheel(-1);
    wheel(-1);                               // several before the next frame add up
    shown();
    CHECK_EQ(v.scrollPosition(), 300LL);
    CHECK_EQ(v.currentPage(), 1);
    CHECK_EQ(v.title(), std::string("window_wheel.pdf - page 2 of 12 - minipdf"));
    wheel(2);
    shown();
    CHECK_EQ(v.scrollPosition(), 150LL);
    for (int i = 0; i < 4; ++i) wheel(-0.125f);   // a touchpad: half a notch in four parts, 37.5 pixels
    shown();
    CHECK_EQ(v.scrollPosition(), 187LL);
    for (int i = 0; i < 4; ++i) wheel(-0.125f);   // the half pixel is not lost
    shown();
    CHECK_EQ(v.scrollPosition(), 225LL);
    wheel(100);
    shown();
    CHECK_EQ(v.scrollPosition(), 0LL);

    key(SDLK_DOWN);
    key(SDLK_j);
    shown();
    CHECK_EQ(v.scrollPosition(), 50LL);
    key(SDLK_UP);
    key(SDLK_k);
    shown();
    CHECK_EQ(v.scrollPosition(), 0LL);

    // W and F change the zoom: a page as wide as the window (376 x 487, 11
    // rows more than fit), or the page whole (368 x 476).
    CHECK(v.zoom() == Zoom::FitWidth);
    CHECK_EQ(start.at(12, 498), kPaper);
    CHECK_EQ(start.at(12, 499), kEdge);
    key(SDLK_f);
    const Pixmap fitted = shown();
    CHECK(v.zoom() == Zoom::FitPage);
    CHECK_EQ(fitted.at(12, 12), kBackground);
    CHECK_EQ(fitted.at(16, 487), kPaper);
    CHECK_EQ(fitted.at(16, 489), kBackground);
    key(SDLK_w);
    CHECK(shown().px == start.px);
    key(SDLK_f);
    key(SDLK_SPACE);
    shown();
    CHECK_EQ(v.scrollPosition(), 492LL);
    key(SDLK_PAGEDOWN);
    key(SDLK_SPACE, KMOD_LSHIFT);
    key(SDLK_PAGEDOWN);
    key(SDLK_RIGHT);
    shown();
    CHECK_EQ(v.currentPage(), 3);
    key(SDLK_PAGEUP);
    key(SDLK_LEFT);
    shown();
    CHECK_EQ(v.scrollPosition(), 492LL);
    key(SDLK_END);
    now = shown();
    CHECK_EQ(v.currentPage(), 11);
    CHECK_EQ(now.at(16, 487), kPaper);
    CHECK_EQ(now.at(16, 489), kBackground);
    key(SDLK_HOME);
    CHECK(shown().px == fitted.px);

    // Ctrl with plus and minus zooms a step, about the middle of the window.
    key(SDLK_w);
    key(SDLK_DOWN);
    key(SDLK_DOWN);
    const Pixmap unzoomed = shown();
    const double width = v.scale();
    key(SDLK_EQUALS, KMOD_LCTRL);
    Pixmap zoomed = shown();
    CHECK(v.zoom() == Zoom::Stepped);
    CHECK_NEAR(v.scale(), width * 1.2, 1e-12);
    CHECK_EQ(v.scrollLeft(), 38LL);          // pages of 451: 75 too wide, half of it either side
    CHECK_EQ(zoomed.at(0, 250), kPaper);     // the page fills the window across
    CHECK_EQ(zoomed.at(399, 250), kPaper);
    key(SDLK_PLUS, KMOD_RCTRL | KMOD_LSHIFT);
    key(SDLK_KP_PLUS, KMOD_LCTRL);
    shown();
    CHECK_NEAR(v.scale(), width * 1.728, 1e-12);
    key(SDLK_MINUS, KMOD_LCTRL);
    key(SDLK_KP_MINUS, KMOD_LCTRL);
    CHECK(shown().px == zoomed.px);
    key(SDLK_EQUALS);                        // without Ctrl the keys do nothing
    key(SDLK_MINUS);
    CHECK(shown().px == zoomed.px);

    // Sideways: a wheel turned sideways, a wheel with Shift held, the arrow
    // keys, H and L.
    auto wheelAcross = [&](float notches) {
        SDL_Event event{};
        event.type = SDL_MOUSEWHEEL;
        event.wheel.x = static_cast<Sint32>(notches);
        event.wheel.preciseX = notches;
        SDL_PushEvent(&event);
    };
    wheelAcross(-1);
    now = shown();
    CHECK_EQ(v.scrollLeft(), 0LL);           // 75 pixels a notch, and only 38 to go
    CHECK_EQ(now.at(11, 250), kEdge);
    CHECK_EQ(now.at(12, 250), kPaper);
    wheelAcross(0.5f);
    shown();
    CHECK_EQ(v.scrollLeft(), 37LL);
    const long long down = v.scrollPosition();
    SDL_SetModState(KMOD_LSHIFT);
    wheel(-0.25f);                           // towards the user with Shift: to the right
    shown();
    CHECK_EQ(v.scrollLeft(), 56LL);
    CHECK_EQ(v.scrollPosition(), down);
    wheel(1);
    shown();
    CHECK_EQ(v.scrollLeft(), 0LL);
    SDL_SetModState(KMOD_NONE);
    key(SDLK_RIGHT);
    key(SDLK_l);
    shown();
    CHECK_EQ(v.scrollLeft(), 50LL);
    key(SDLK_LEFT);
    key(SDLK_h);
    key(SDLK_h);
    shown();
    CHECK_EQ(v.scrollLeft(), 0LL);
    CHECK_EQ(v.scrollPosition(), down);
    // Ctrl+0 is the fitted width again; there the arrow keys turn pages.
    key(SDLK_MINUS, KMOD_LCTRL);
    key(SDLK_0, KMOD_LCTRL);
    key(SDLK_RIGHT);
    shown();
    CHECK(v.zoom() == Zoom::FitWidth);
    CHECK_EQ(v.currentPage(), 1);
    key(SDLK_LEFT);
    key(SDLK_DOWN);
    key(SDLK_DOWN);
    CHECK(shown().px == unzoomed.px);
    key(SDLK_q);
    CHECK(!session.window->pump(0));
}

TEST(script_prints_what_was_parsed) {
    SampleFile file("script_dump.pdf");
    ScriptResult r = script("open \"" + file.path + "\"\ninfo; dump # a comment; not a command\n\n text");
    CHECK(r.ok);
    CHECK(contains(r.out, "version   PDF 1.4\n"));
    CHECK(contains(r.out, "pages     3\n"));
    CHECK(contains(r.out, "          1: 612 x 792 pt\n"));
    CHECK(contains(r.out, "          2: 800 x 400 pt\n"));
    CHECK(contains(r.out, "warnings  none\n"));
    CHECK(contains(r.out, "page 1 of 3 (object 3)\n"));
    CHECK(contains(r.out, "  media box  0 0 612 792\n"));
    CHECK(contains(r.out, "  content    1 stream, 39 bytes, 5 operators\n"));
    CHECK(contains(r.out, "/F1  Helvetica, Type1, WinAnsiEncoding, widths from the standard Helvetica metrics"));
    CHECK(contains(r.out, "  text       1 run, 8 glyphs\n"));
    CHECK(contains(r.out, "  not drawn  nothing"));
    CHECK(contains(r.out, "     72.00    700.00   24.00    0.0  /F1    #000000  \"Page one\"\n"));
    CHECK(r.out.size() > 9 && r.out.compare(r.out.size() - 9, 9, "Page one\n") == 0);
}

TEST(script_dump_gives_the_direction_of_turned_text) {
    const std::string path = tempPath("script_angle.pdf");
    std::ofstream(path, std::ios::binary)
        << onePagePdf("BT /F1 10 Tf 50 60 Td ( padded ) Tj 0 1 -1 0 50 60 Tm (up) Tj "
                      "0.7071 -0.7071 0.7071 0.7071 50 60 Tm (down right) Tj -1 0 0 -1 50 60 Tm (back) Tj ET");
    ScriptResult r = script("open " + path + "; dump");
    std::remove(path.c_str());
    CHECK(r.ok);
    // Spaces that are in the file are shown; nothing follows the closing quote.
    CHECK(contains(r.out, "   10.00    0.0  /F1    #000000  \" padded \"\n"));
    CHECK(contains(r.out, "   10.00   90.0  /F1    #000000  \"up\"\n"));
    CHECK(contains(r.out, "   10.00  315.0  /F1    #000000  \"down right\"\n"));
    CHECK(contains(r.out, "   10.00  180.0  /F1    #000000  \"back\"\n"));
}

TEST(script_turns_pages_and_presses_keys) {
    SampleFile file("script_keys.pdf");
    const std::string open = "open " + file.path + "; ";
    CHECK_EQ(script(open + "next; text").out, std::string("Page two\n"));
    CHECK_EQ(script(open + "page 2; prev; text").out, std::string("Page one\n"));
    CHECK_EQ(script(open + "last; first; key Right; text").out, std::string("Page two\n"));
    CHECK_EQ(script(open + "key End; key Left; text").out, std::string("Page two\n"));
    CHECK_EQ(script(open + "key Q; text").out, std::string(""));   // Q quits: the rest does not run
    CHECK_EQ(script(open + "quit; text").out, std::string(""));
}

TEST(script_scrolls) {
    BookFile file("script_scroll.pdf", 6);
    const std::string open = "open " + file.path + "; resize 400 500; zoom page; ";   // pages 492 apart
    CHECK_EQ(script(open + "scroll 200; text").out, std::string("Page 1\n"));
    CHECK_EQ(script(open + "scroll 200; scroll 100; text").out, std::string("Page 2\n"));
    CHECK_EQ(script(open + "scroll 1200; scroll -600; text").out, std::string("Page 2\n"));
    CHECK_EQ(script(open + "scroll 99999; text").out, std::string("Page 6\n"));
    CHECK_EQ(script(open + "key Down; key Down; text").out, std::string("Page 1\n"));
    CHECK_EQ(script(open + "key PageDown; key Space; text").out, std::string("Page 3\n"));
    CHECK_EQ(script(open + "page 4; key PageUp; key Backspace; key Up; text").out, std::string("Page 2\n"));
    CHECK_EQ(script(open + "page 4; key Shift+Space; text").out, std::string("Page 3\n"));
    // Zoomed in, Right and L move across and leave the page what it was; N still turns it.
    CHECK_EQ(script(open + "page 4; zoom in; key Right; key L; text").out, std::string("Page 4\n"));
    CHECK_EQ(script(open + "page 4; zoom in; key N; text").out, std::string("Page 5\n"));
    CHECK_EQ(script(open + "key End; key Left; key P; key N; text").out, std::string("Page 5\n"));
    // A page scrolled to is the page that `save` saves, at the size the window shows it.
    const std::string ppm = tempPath("script_scroll.ppm");
    CHECK(script(open + "scroll 1000; save " + ppm).ok);
    CHECK_EQ(fileBytes(ppm).substr(0, 15), std::string("P6\n368 476\n255\n"));
    std::remove(ppm.c_str());
    ScriptResult r = script(open + "scroll down");
    CHECK(!r.ok && contains(r.error, "expected \"scroll PIXELS\""));
    r = script(open + "scroll");
    CHECK(!r.ok);
}

TEST(script_saves_pictures) {
    SampleFile file("script_save.pdf");
    const std::string png = tempPath("script_save.png"), ppm = tempPath("script_save.ppm"),
                      shot = tempPath("script_shot.ppm");
    ScriptResult r = script("open " + file.path + "; resize 300 400; zoom page; save " + png + "; save " + ppm +
                            " 36; screenshot " + shot);
    CHECK(r.ok);
    CHECK_EQ(r.out, std::string(""));
    const std::string pngBytes = fileBytes(png);
    CHECK_EQ(pngBytes.substr(1, 3), std::string("PNG"));
    // The picture is the page as the 300 x 400 window shows it whole: 276 x 357.
    CHECK_EQ(static_cast<int>(static_cast<uint8_t>(pngBytes[18])) * 256 + static_cast<uint8_t>(pngBytes[19]), 276);
    CHECK_EQ(static_cast<int>(static_cast<uint8_t>(pngBytes[22])) * 256 + static_cast<uint8_t>(pngBytes[23]), 357);
    CHECK_EQ(fileBytes(ppm).substr(0, 15), std::string("P6\n306 396\n255\n"));   // 36 dots per inch
    CHECK_EQ(fileBytes(shot).substr(0, 15), std::string("P6\n300 400\n255\n"));  // the whole window
    // As a file opens, the page is at the scale at which the widest page of
    // the file, 800 pt, is 276 pixels wide; in a wide window it is larger
    // than the window, and saved whole.
    CHECK(script("open " + file.path + "; resize 300 400; save " + ppm).ok);
    CHECK_EQ(fileBytes(ppm).substr(0, 15), std::string("P6\n211 273\n255\n"));
    CHECK(script("open " + file.path + "; resize 1000 300; save " + ppm + "; zoom page; zoom width; screenshot " + shot).ok);
    CHECK_EQ(fileBytes(ppm).substr(0, 15), std::string("P6\n747 966\n255\n"));
    CHECK_EQ(fileBytes(shot).substr(0, 16), std::string("P6\n1000 300\n255\n"));
    // A step in: a fifth larger, and saved whole. Steps back, or the fitted width: as before.
    CHECK(script("open " + file.path + "; resize 300 400; zoom in; save " + ppm).ok);
    CHECK_EQ(fileBytes(ppm).substr(0, 15), std::string("P6\n253 328\n255\n"));
    CHECK(script("open " + file.path + "; resize 300 400; key Ctrl+Plus; key Ctrl+Plus; key Ctrl+Minus; save " + ppm).ok);
    CHECK_EQ(fileBytes(ppm).substr(0, 15), std::string("P6\n253 328\n255\n"));
    CHECK(script("open " + file.path + "; resize 300 400; zoom out; key Ctrl+Minus; zoom in; key Ctrl+=; save " + ppm).ok);
    CHECK_EQ(fileBytes(ppm).substr(0, 15), std::string("P6\n211 273\n255\n"));
    CHECK(script("open " + file.path + "; resize 300 400; zoom in; zoom in; key Ctrl+0; save " + ppm).ok);
    CHECK_EQ(fileBytes(ppm).substr(0, 15), std::string("P6\n211 273\n255\n"));
    CHECK(script("open " + file.path + "; resize 300 400; key Plus; key Minus; save " + ppm).ok);   // not without Ctrl
    CHECK_EQ(fileBytes(ppm).substr(0, 15), std::string("P6\n211 273\n255\n"));
    r = script("open " + file.path + "; zoom");
    CHECK(!r.ok && contains(r.error, "expected \"zoom width|page|in|out\""));
    r = script("open " + file.path + "; zoom 150");
    CHECK(!r.ok);
    r = script("open " + file.path + "; key Ctrl+NoSuchKey");
    CHECK(!r.ok && contains(r.error, "no key called Ctrl+NoSuchKey"));
    std::remove(png.c_str());
    std::remove(ppm.c_str());
    std::remove(shot.c_str());
}

TEST(script_reports_mistakes) {
    SampleFile file("script_errors.pdf");
    const std::string open = "open " + file.path + "; ";
    ScriptResult r = script("dump");
    CHECK(!r.ok);
    CHECK(contains(r.error, "no file is open"));
    r = script("open " + tempPath("missing.pdf"));
    CHECK(!r.ok && r.error.find("cannot open " + tempPath("missing.pdf") + ": ") == 0);
    r = script(open + "page 4");
    CHECK(!r.ok && contains(r.error, "there is no page 4; the file has 3"));
    r = script(open + "page two");
    CHECK(!r.ok && contains(r.error, "expected \"page N\""));
    r = script(open + "text; frobnicate; text");
    CHECK(!r.ok && contains(r.error, "frobnicate: unknown command"));
    CHECK_EQ(r.out, std::string("Page one\n"));   // stopped at the mistake
    r = script(open + "key NoSuchKey");
    CHECK(!r.ok && contains(r.error, "no key called NoSuchKey"));
    r = script(open + "save " + tempPath("no_such_folder/x.png"));
    CHECK(!r.ok && contains(r.error, "cannot write"));
    r = script(open + "save");
    CHECK(!r.ok);
    r = script(open + "resize 10 10");
    CHECK(!r.ok);
    CHECK(script("").ok);
    CHECK(script("# only a comment\n;;\n").ok);
}
