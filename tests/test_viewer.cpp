#include <SDL.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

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

TEST(viewer_fits_the_page_in_the_window) {
    SampleFile file("viewer_fit.pdf");
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(500, 700);

    // Portrait page: limited by the width, 12 px of background on each side.
    const Pixmap& page = v.pageImage();
    CHECK_EQ(page.w, 476);
    CHECK_EQ(page.h, 616);
    CHECK_NEAR(v.scale(), 476.0 / 612, 1e-9);

    const Pixmap& frame = v.frame();
    CHECK_EQ(frame.w, 500);
    CHECK_EQ(frame.h, 700);
    const uint32_t background = frame.at(0, 0);
    CHECK(background != 0xFFFFFFFFu);
    CHECK_EQ(frame.at(499, 699), background);
    CHECK_EQ(frame.at(12, 42), 0xFFFFFFFFu);     // the page's top-left pixel
    CHECK_EQ(frame.at(487, 657), 0xFFFFFFFFu);   // and its bottom-right
    CHECK(frame.at(11, 42) != 0xFFFFFFFFu && frame.at(11, 42) != background);  // a one-pixel edge
    CHECK_EQ(frame.at(10, 42), background);
    CHECK(!v.needsRedraw());

    // Landscape page: limited by the width too, and centred vertically.
    v.goToPage(1);
    CHECK(v.needsRedraw());
    CHECK_EQ(v.pageImage().w, 476);
    CHECK_EQ(v.pageImage().h, 238);
    CHECK_EQ(v.frame().at(250, 231), 0xFFFFFFFFu);
    CHECK_EQ(v.frame().at(250, 229), background);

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

TEST(viewer_shows_the_text_of_the_page) {
    SampleFile file("viewer_text.pdf");
    Viewer v;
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
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(300, 400);
    v.goToPage(1);
    v.frame();
    CHECK(v.idleWork());    // page 3
    CHECK(v.idleWork());    // page 1
    CHECK(!v.idleWork());   // nothing left
    CHECK(!v.needsRedraw());
    v.setViewport(310, 400);
    v.frame();
    CHECK(v.idleWork());    // they are prepared again at the new size
}

TEST(viewer_says_why_a_page_cannot_be_shown) {
    SampleFile file("viewer_notice.pdf");
    Viewer v;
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
    CHECK(Window::commandForKey(SDLK_RIGHT, false) == Command::NextPage);
    CHECK(Window::commandForKey(SDLK_PAGEDOWN, false) == Command::NextPage);
    CHECK(Window::commandForKey(SDLK_SPACE, false) == Command::NextPage);
    CHECK(Window::commandForKey(SDLK_SPACE, true) == Command::PreviousPage);
    CHECK(Window::commandForKey(SDLK_LEFT, false) == Command::PreviousPage);
    CHECK(Window::commandForKey(SDLK_PAGEUP, false) == Command::PreviousPage);
    CHECK(Window::commandForKey(SDLK_BACKSPACE, false) == Command::PreviousPage);
    CHECK(Window::commandForKey(SDLK_HOME, false) == Command::FirstPage);
    CHECK(Window::commandForKey(SDLK_END, false) == Command::LastPage);
    CHECK(Window::commandForKey(SDLK_q, false) == Command::Quit);
    CHECK(Window::commandForKey(SDLK_ESCAPE, false) == Command::Quit);
    CHECK(Window::commandForKey(SDLK_x, false) == Command::None);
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
    CHECK_EQ(script(open + "key End; key PageUp; text").out, std::string("Page two\n"));
    CHECK_EQ(script(open + "key Q; text").out, std::string(""));   // Q quits: the rest does not run
    CHECK_EQ(script(open + "quit; text").out, std::string(""));
}

TEST(script_saves_pictures) {
    SampleFile file("script_save.pdf");
    const std::string png = tempPath("script_save.png"), ppm = tempPath("script_save.ppm"),
                      shot = tempPath("script_shot.ppm");
    ScriptResult r = script("open " + file.path + "; resize 300 400; save " + png + "; save " + ppm + " 36; screenshot " + shot);
    CHECK(r.ok);
    CHECK_EQ(r.out, std::string(""));
    const std::string pngBytes = fileBytes(png);
    CHECK_EQ(pngBytes.substr(1, 3), std::string("PNG"));
    // The picture is the page as the 300 x 400 window shows it: 276 x 357.
    CHECK_EQ(static_cast<int>(static_cast<uint8_t>(pngBytes[18])) * 256 + static_cast<uint8_t>(pngBytes[19]), 276);
    CHECK_EQ(static_cast<int>(static_cast<uint8_t>(pngBytes[22])) * 256 + static_cast<uint8_t>(pngBytes[23]), 357);
    CHECK_EQ(fileBytes(ppm).substr(0, 15), std::string("P6\n306 396\n255\n"));   // 36 dots per inch
    CHECK_EQ(fileBytes(shot).substr(0, 15), std::string("P6\n300 400\n255\n"));  // the whole window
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
