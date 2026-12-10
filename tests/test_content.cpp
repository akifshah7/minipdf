#include <string>

#include "check.h"
#include "helpers.h"
#include "pdf/encoding.h"
#include "pdf/text.h"

using namespace minipdf::pdf;

namespace {

bool anyWarning(const PageContent& c, const std::string& needle) {
    for (const std::string& w : c.warnings) {
        if (w.find(needle) != std::string::npos) return true;
    }
    return false;
}

// Helvetica advances at 10 pt, in points.
const double kA = 6.67, kSpace = 2.78, kLowerA = 5.56;

}  // namespace

TEST(content_td_and_tj_place_glyphs) {
    PageContent c = contentOf("BT /F1 10 Tf 100 200 Td (AB) Tj ET");
    CHECK_EQ(c.list.runs.size(), size_t(1));
    const TextRun& run = c.list.runs[0];
    CHECK_EQ(run.glyphs.size(), size_t(2));
    CHECK_NEAR(run.glyphs[0].x, 100, 1e-9);
    CHECK_NEAR(run.glyphs[0].y, 200, 1e-9);
    CHECK_NEAR(run.glyphs[1].x, 100 + kA, 1e-9);
    CHECK_NEAR(run.glyphs[1].y, 200, 1e-9);
    CHECK_NEAR(run.a, 10, 1e-9);
    CHECK_NEAR(run.d, 10, 1e-9);
    CHECK_NEAR(run.b, 0, 1e-9);
    CHECK_NEAR(run.size, 10, 0);
    CHECK_EQ(run.fontName, std::string("F1"));
    CHECK_EQ(run.glyphs[0].unicode, U'A');
    CHECK_NEAR(run.glyphs[0].width, 667, 0);
    CHECK_EQ(c.glyphs, size_t(2));
    CHECK(c.warnings.empty());
    CHECK(c.notDrawn.empty());
}

TEST(content_td_is_relative_to_the_line_start) {
    PageContent c = contentOf("BT /F1 10 Tf 100 200 Td (AAAA) Tj 5 -12 Td (B) Tj ET");
    CHECK_EQ(c.list.runs.size(), size_t(2));
    CHECK_NEAR(c.list.runs[1].glyphs[0].x, 105, 1e-9);
    CHECK_NEAR(c.list.runs[1].glyphs[0].y, 188, 1e-9);
}

TEST(content_tj_array_kerning) {
    PageContent c = contentOf("BT /F1 10 Tf 100 200 Td [(A) 100 (B) -250.5 (C)] TJ ET");
    CHECK_EQ(c.list.runs.size(), size_t(1));
    const TextRun& run = c.list.runs[0];
    CHECK_EQ(run.glyphs.size(), size_t(3));
    CHECK_NEAR(run.glyphs[1].x, 100 + kA - 1.0, 1e-9);
    CHECK_NEAR(run.glyphs[2].x, 100 + kA - 1.0 + kA + 2.505, 1e-9);
}

TEST(content_character_and_word_spacing) {
    PageContent c = contentOf("BT /F1 10 Tf 1 Tc 5 Tw 100 200 Td (a b) Tj ET");
    const TextRun& run = c.list.runs[0];
    CHECK_NEAR(run.glyphs[1].x, 100 + kLowerA + 1, 1e-9);
    CHECK_NEAR(run.glyphs[2].x, 100 + kLowerA + 1 + kSpace + 1 + 5, 1e-9);
}

TEST(content_horizontal_scaling) {
    PageContent c = contentOf("BT /F1 10 Tf 50 Tz 2 Tc 0 0 Td (AA) Tj ET");
    const TextRun& run = c.list.runs[0];
    CHECK_NEAR(run.glyphs[1].x, (kA + 2) * 0.5, 1e-9);  // spacing is scaled too
    CHECK_NEAR(run.a, 5, 1e-9);
    CHECK_NEAR(run.d, 10, 1e-9);
}

TEST(content_rise) {
    PageContent c = contentOf("BT /F1 10 Tf 10 10 Td (A) Tj 4 Ts (B) Tj -3 Ts (C) Tj ET");
    CHECK_NEAR(c.list.runs[0].glyphs[0].y, 10, 1e-9);
    CHECK_NEAR(c.list.runs[1].glyphs[0].y, 14, 1e-9);
    CHECK_NEAR(c.list.runs[2].glyphs[0].y, 7, 1e-9);
    CHECK_NEAR(c.list.runs[2].glyphs[0].x, 10 + 2 * kA, 1e-9);
}

TEST(content_leading_operators) {
    PageContent c = contentOf("BT /F1 10 Tf 10 100 Td 0 -12 TD (A) Tj T* (B) Tj 14 TL (C) ' 3 2 (D E) \" ET");
    CHECK_EQ(c.list.runs.size(), size_t(4));
    CHECK_NEAR(c.list.runs[0].glyphs[0].y, 88, 1e-9);   // TD moved and set the leading to 12
    CHECK_NEAR(c.list.runs[1].glyphs[0].y, 76, 1e-9);   // T*
    CHECK_NEAR(c.list.runs[2].glyphs[0].y, 62, 1e-9);   // ' with leading 14
    CHECK_NEAR(c.list.runs[3].glyphs[0].y, 48, 1e-9);   // "
    CHECK_NEAR(c.list.runs[3].glyphs[0].x, 10, 1e-9);
    // " set word spacing 3 and character spacing 2. D is 7.22 wide.
    CHECK_NEAR(c.list.runs[3].glyphs[1].x, 10 + 7.22 + 2, 1e-9);
    CHECK_NEAR(c.list.runs[3].glyphs[2].x, 10 + 7.22 + 2 + kSpace + 2 + 3, 1e-9);
}

TEST(content_text_matrix_and_ctm) {
    PageContent c = contentOf("q 2 0 0 2 10 20 cm BT /F1 10 Tf 5 5 Td (AB) Tj ET Q BT /F1 10 Tf 5 5 Td (A) Tj ET");
    CHECK_EQ(c.list.runs.size(), size_t(2));
    CHECK_NEAR(c.list.runs[0].glyphs[0].x, 20, 1e-9);
    CHECK_NEAR(c.list.runs[0].glyphs[0].y, 30, 1e-9);
    CHECK_NEAR(c.list.runs[0].glyphs[1].x, 20 + 2 * kA, 1e-9);
    CHECK_NEAR(c.list.runs[0].a, 20, 1e-9);
    CHECK_NEAR(c.list.runs[1].glyphs[0].x, 5, 1e-9);  // Q undid the cm
    CHECK_NEAR(c.list.runs[1].a, 10, 1e-9);
}

TEST(content_rotated_text_matrix) {
    PageContent c = contentOf("BT /F1 10 Tf 0 1 -1 0 50 60 Tm (AB) Tj ET");
    const TextRun& run = c.list.runs[0];
    CHECK_NEAR(run.glyphs[0].x, 50, 1e-9);
    CHECK_NEAR(run.glyphs[0].y, 60, 1e-9);
    CHECK_NEAR(run.glyphs[1].x, 50, 1e-9);        // the baseline runs up the page
    CHECK_NEAR(run.glyphs[1].y, 60 + kA, 1e-9);
    CHECK_NEAR(run.a, 0, 1e-9);
    CHECK_NEAR(run.b, 10, 1e-9);
    CHECK_NEAR(run.c, -10, 1e-9);
    CHECK_NEAR(run.d, 0, 1e-9);
}

TEST(content_size_from_text_matrix) {
    PageContent c = contentOf("BT /F1 1 Tf 20 0 0 20 10 10 Tm [(A) -1000 (B)] TJ ET");
    const TextRun& run = c.list.runs[0];
    CHECK_NEAR(run.a, 20, 1e-9);
    CHECK_NEAR(run.glyphs[1].x, 10 + 20 * (0.667 + 1.0), 1e-9);
}

TEST(content_q_restores_text_state_and_colour) {
    PageContent c = contentOf("BT /F1 10 Tf 1 0 0 rg q /F2 20 Tf 3 Tc 0 0 1 rg 0 0 Td (A) Tj Q (B) Tj ET");
    CHECK_EQ(c.list.runs.size(), size_t(2));
    CHECK_EQ(c.list.runs[0].fontName, std::string("F2"));
    CHECK_EQ(c.list.runs[0].color.rgb(), 0x0000FFu);
    CHECK_EQ(c.list.runs[1].fontName, std::string("F1"));
    CHECK_NEAR(c.list.runs[1].size, 10, 0);
    CHECK_EQ(c.list.runs[1].color.rgb(), 0xFF0000u);
    // The text position is not part of the saved state: B follows A (Times A is 722).
    CHECK_NEAR(c.list.runs[1].glyphs[0].x, 14.44 + 3, 1e-9);
}

TEST(content_colours) {
    PageContent c = contentOf("BT /F1 10 Tf 0 0 Td (a) Tj 0.5 g (b) Tj 0 1 0 rg (c) Tj 0 0 0 1 k (d) Tj 1 0 0 0 k (e) Tj "
                              "/CS0 cs 0.2 0.4 0.6 sc (f) Tj /P1 scn (g) Tj 2 -1 0.5 rg (h) Tj ET");
    CHECK_EQ(c.list.runs.size(), size_t(8));
    CHECK_EQ(c.list.runs[0].color.rgb(), 0x000000u);
    CHECK_EQ(c.list.runs[1].color.rgb(), 0x808080u);
    CHECK_EQ(c.list.runs[2].color.rgb(), 0x00FF00u);
    CHECK_EQ(c.list.runs[3].color.rgb(), 0x000000u);
    CHECK_EQ(c.list.runs[4].color.rgb(), 0x00FFFFu);
    CHECK_EQ(c.list.runs[5].color.rgb(), 0x336699u);
    CHECK_EQ(c.list.runs[6].color.rgb(), 0x336699u);  // a pattern leaves the colour alone
    CHECK_EQ(c.list.runs[7].color.rgb(), 0xFF0080u);  // components are clamped
}

TEST(content_cmyk_colours_add_the_black_to_each_ink) {
    // PDF's rule: red is 1 - min(1, cyan + black), and so on. A dark blue
    // with black in it, as text, as a fill, as a line and through scn and SCN.
    PageContent c = contentOf("1 0.7 0.1 0.5 k BT /F1 10 Tf 0 0 Td (a) Tj ET 0 0 5 5 re f "
                              "1 0.7 0.1 0.5 K 0 0 m 5 5 l S "
                              "/CS0 cs 1 0.7 0.1 0.5 scn 0 0 5 5 re f /CS0 CS 1 0.7 0.1 0.5 SCN 0 0 m 5 5 l S");
    CHECK_EQ(c.list.runs.size(), size_t(1));
    CHECK_EQ(c.list.shapes.size(), size_t(4));
    if (c.list.runs.size() != 1 || c.list.shapes.size() != 4) return;
    // Cyan and black are 1.5, magenta and black 1.2: no red and no green.
    // Yellow and black are 0.6, which leaves 0.4 of the blue.
    CHECK_EQ(c.list.runs[0].color.rgb(), 0x000066u);
    for (const Shape& shape : c.list.shapes) CHECK_EQ(shape.color.rgb(), 0x000066u);

    // Each of the three by itself, and what the rule gives at its ends.
    auto colour = [](const std::string& k) {
        const PageContent one = contentOf(k + " k 0 0 5 5 re f");
        return one.list.shapes.size() == 1 ? one.list.shapes[0].color.rgb() : 0xFFFFFFFFu;
    };
    CHECK_EQ(colour("0 0 0 0"), 0xFFFFFFu);
    CHECK_EQ(colour("0 0 0 1"), 0x000000u);
    CHECK_EQ(colour("0 0 0 0.5"), 0x808080u);
    CHECK_EQ(colour("1 0 0 0"), 0x00FFFFu);
    CHECK_EQ(colour("0 1 0 0"), 0xFF00FFu);
    CHECK_EQ(colour("0 0 1 0"), 0xFFFF00u);
    CHECK_EQ(colour("0.5 0 0 0.5"), 0x008080u);        // half cyan and half black: no red at all
    CHECK_EQ(colour("0.2 0.4 0.6 0.2"), 0x996633u);    // 0.6, 0.4 and 0.2 are left
    CHECK_EQ(colour("0.8 0.2 0.9 0.6"), 0x003300u);    // a dark green
    CHECK_EQ(colour("1 1 1 1"), 0x000000u);
    // Numbers outside 0 to 1 are taken as the nearer end.
    CHECK_EQ(colour("2 -1 0.5 -3"), 0x00FF80u);
    CHECK_EQ(colour("-1 -1 -1 0.25"), 0xBFBFBFu);
}

TEST(content_strings_are_decoded) {
    PageContent c = contentOf("BT /F1 10 Tf 0 0 Td <48657820> Tj (\\(esc\\) \\101\\351) Tj ET");
    CHECK_EQ(runText(c.list.runs[0]), std::string("Hex "));
    CHECK_EQ(runText(c.list.runs[1]), std::string("(esc) A\xC3\xA9"));
}

TEST(content_fonts_have_their_own_widths) {
    PageContent c = contentOf("BT /F2 10 Tf 0 0 Td (AA) Tj /F3 10 Tf 0 -20 Td (iW) Tj ET");
    CHECK_NEAR(c.list.runs[0].glyphs[1].x, 7.22, 1e-9);  // Times-Roman A
    CHECK_NEAR(c.list.runs[1].glyphs[1].x, 6.0, 1e-9);   // Courier: every glyph 600
    CHECK(c.list.runs[1].font->style.mono);
    CHECK(!c.list.runs[0].font->style.mono);
    CHECK_EQ(c.fonts.size(), size_t(2));
}

TEST(content_font_dictionary_widths_and_differences) {
    const std::string fonts =
        "/FX << /Type /Font /Subtype /TrueType /BaseFont /ABCDEF+Custom-BoldItalic /FirstChar 65 /LastChar 67 "
        "/Widths [500 1000 250] /FontDescriptor << /MissingWidth 300 /Flags 1 /FontFile2 9 0 R >> "
        "/Encoding << /BaseEncoding /WinAnsiEncoding /Differences [65 /eacute /bullet 97 /uni20AC /nosuchglyph] >> >> ";
    PageContent c = contentOf("BT /FX 10 Tf 0 0 Td (ABCDab\\200) Tj ET", fonts);
    CHECK_EQ(c.list.runs.size(), size_t(1));
    const TextRun& run = c.list.runs[0];
    const Font& font = *run.font;
    CHECK_EQ(font.baseFont, std::string("Custom-BoldItalic"));
    CHECK(font.supported);
    CHECK(font.embedded);
    CHECK(font.style.bold);
    CHECK(font.style.italic);
    CHECK(font.style.mono);
    CHECK_EQ(run.glyphs[0].unicode, char32_t(0xE9));
    CHECK_EQ(run.glyphs[1].unicode, char32_t(0x2022));
    CHECK_EQ(run.glyphs[2].unicode, U'C');
    CHECK_EQ(run.glyphs[4].unicode, char32_t(0x20AC));
    CHECK_EQ(run.glyphs[5].unicode, char32_t(0));        // a glyph name nobody knows
    CHECK_EQ(run.glyphs[6].unicode, char32_t(0x20AC));   // WinAnsi 0x80
    CHECK_NEAR(run.glyphs[1].x, 5, 1e-9);
    CHECK_NEAR(run.glyphs[2].x, 15, 1e-9);
    CHECK_NEAR(run.glyphs[3].x, 17.5, 1e-9);
    CHECK_NEAR(run.glyphs[4].x, 20.5, 1e-9);             // D is outside /Widths: the missing width
    CHECK_EQ(runText(run), std::string("\xC3\xA9\xE2\x80\xA2" "CD\xE2\x82\xAC\xEF\xBF\xBD\xE2\x82\xAC"));
    // Only the unnamed glyph has no shape in the built-in font.
    CHECK_EQ(c.glyphsWithoutShape, size_t(1));
}

TEST(content_fonts_that_cannot_be_placed_are_left_out) {
    const std::string fonts = "/FC << /Type /Font /Subtype /Type0 /BaseFont /Composite /Encoding /Identity-H >> ";
    PageContent c = contentOf("BT /FC 10 Tf 0 0 Td <00410042> Tj /F1 10 Tf (ok) Tj /Nope 10 Tf (gone) Tj ET", fonts);
    CHECK_EQ(c.list.runs.size(), size_t(1));
    CHECK_EQ(runText(c.list.runs[0]), std::string("ok"));
    CHECK_EQ(c.glyphsLeftOut, size_t(8));
    CHECK(!c.fonts.at("FC")->supported);
    CHECK(c.fonts.at("Nope") == nullptr);
    CHECK(anyWarning(c, "/Nope is not in the page's resources"));
}

TEST(content_counts_what_is_not_drawn) {
    PageContent c = contentOf("0 0 10 10 re f 0 0 m 5 5 l S 1 1 5 5 re W n /Im1 Do "
                              "BI /W 2 /H 1 /BPC 8 /CS /G ID \x01(\xff EI BT /F1 10 Tf 0 0 Td (after) Tj ET");
    CHECK_EQ(c.list.shapes.size(), size_t(2));   // the square is filled and the line drawn
    CHECK_EQ(c.notDrawn.at("clipping paths"), 1);
    CHECK_EQ(c.notDrawn.at("other XObjects"), 1);
    CHECK_EQ(c.notDrawn.size(), size_t(2));
    // The inline image is one of the page's images, with the bytes between ID and EI.
    CHECK_EQ(c.list.images.size(), size_t(1));
    const ImagePixels pixels = c.list.images[0].image->pixels();
    CHECK_EQ(pixels.rows, 1);
    CHECK_EQ(pixels.data.size(), size_t(2));
    CHECK_EQ(pixels.data[0], 0x01);
    CHECK_EQ(pixels.data[1], '(');
    // The image bytes held an unbalanced parenthesis; the text after it still comes out.
    CHECK_EQ(c.list.runs.size(), size_t(1));
    CHECK_EQ(runText(c.list.runs[0]), std::string("after"));
    CHECK(c.warnings.empty());
}

TEST(content_survives_nonsense) {
    PageContent c = contentOf("Q Q Q BT (no font) Tj /F1 Tf 12 Tf /F1 x Tf 1 2 Td Td (a) 5 Tc Tc frobnicate "
                              "[ [ << >> ] ] ) > } { /F1 10 Tf [(still) (here] TJ");
    CHECK(!c.warnings.empty());
    CHECK(anyWarning(c, "frobnicate"));
    CHECK(anyWarning(c, "no usable font"));
    // Nothing came out of it, so the page is reported as failed, not blank.
    CHECK(c.list.runs.empty());
    CHECK(c.error.find("nothing in its content could be read (") == 0);

    // More saved states and more operands than any real page has.
    std::string deep;
    for (int i = 0; i < 1000; ++i) deep += "q 1 0 0 1 1 0 cm ";
    deep += "BT /F1 10 Tf (x) Tj ET ";
    for (int i = 0; i < 1000; ++i) deep += "Q ";
    deep += "BT /F1 10 Tf (y) Tj ET ";
    for (int i = 0; i < 20000; ++i) deep += "1 ";
    deep += "BT /F1 10 Tf (z) Tj ET";
    PageContent d = contentOf(deep);
    CHECK_EQ(d.list.runs.size(), size_t(3));
    CHECK_NEAR(d.list.runs[0].glyphs[0].x, 1000, 1e-9);
    CHECK_NEAR(d.list.runs[1].glyphs[0].x, 0, 1e-9);
    CHECK_EQ(runText(d.list.runs[2]), std::string("z"));
}

TEST(text_extraction_puts_spaces_and_lines_back) {
    PageContent c = contentOf("BT /F1 10 Tf 72 700 Td (Hello) Tj 40 0 Td (world) Tj -40 -14 Td (next ) Tj (line) Tj "
                              "0 -14 Td [(wide) -500 (gap) -30 (tight)] TJ 0 -14 Td (x) Tj 4 Ts (2) Tj ET");
    CHECK_EQ(extractText(c.list), std::string("Hello world\nnext line\nwide gaptight\nx2\n"));
    CHECK_EQ(extractText(DisplayList{}), std::string(""));
}

TEST(encodings) {
    const char* const* win = baseEncoding("WinAnsiEncoding");
    const char* const* standard = baseEncoding("StandardEncoding");
    const char* const* mac = baseEncoding("MacRomanEncoding");
    CHECK(win && standard && mac && baseEncoding("MacExpertEncoding"));
    CHECK(baseEncoding("Identity-H") == nullptr);
    // The character of a code: its glyph name, looked up in the glyph list.
    auto at = [](const char* const* table, int code) { return table[code] ? glyphNameToUnicode(table[code]) : char32_t(0); };
    for (int c = 0x20; c < 0x7F; ++c) {
        CHECK_EQ(at(win, c), char32_t(c));
        CHECK_EQ(at(mac, c), char32_t(c));
        if (c != 0x27 && c != 0x60) CHECK_EQ(at(standard, c), char32_t(c));
    }
    CHECK_EQ(at(win, 0x80), char32_t(0x20AC));
    CHECK_EQ(at(win, 0x93), char32_t(0x201C));
    CHECK_EQ(at(win, 0xE9), char32_t(0xE9));
    CHECK_EQ(at(win, 0x81), char32_t(0x2022));       // PDF fills the unused codes with bullets
    CHECK_EQ(at(standard, 0x27), char32_t(0x2019));
    CHECK_EQ(at(standard, 0xAE), char32_t(0xFB01));
    CHECK_EQ(at(standard, 0xD0), char32_t(0x2014));
    CHECK_EQ(at(standard, 0x80), char32_t(0));
    CHECK_EQ(at(mac, 0x8E), char32_t(0xE9));
    CHECK_EQ(at(mac, 0xA5), char32_t(0x2022));
    CHECK_EQ(at(mac, 0xD0), char32_t(0x2013));
    CHECK_EQ(at(mac, 0xFF), char32_t(0x02C7));
    CHECK_EQ(at(mac, 0xB9), char32_t(0x03C0));       // pi: in Mac OS Roman, though not in the Adobe fonts
    CHECK_EQ(std::string(builtInEncoding(minipdf::font::StandardFont::Symbol)['a']), std::string("alpha"));
    CHECK_EQ(std::string(builtInEncoding(minipdf::font::StandardFont::ZapfDingbats)['!']), std::string("a1"));
    CHECK(builtInEncoding(minipdf::font::StandardFont::TimesBold) == standard);

    CHECK_EQ(glyphNameToUnicode("A"), U'A');
    CHECK_EQ(glyphNameToUnicode("space"), U' ');
    CHECK_EQ(glyphNameToUnicode("asciitilde"), U'~');
    CHECK_EQ(glyphNameToUnicode("exclamdown"), char32_t(0xA1));
    CHECK_EQ(glyphNameToUnicode("Agrave"), char32_t(0xC0));
    CHECK_EQ(glyphNameToUnicode("germandbls"), char32_t(0xDF));
    CHECK_EQ(glyphNameToUnicode("ydieresis"), char32_t(0xFF));
    CHECK_EQ(glyphNameToUnicode("fi"), char32_t(0xFB01));
    CHECK_EQ(glyphNameToUnicode("uni20AC"), char32_t(0x20AC));
    CHECK_EQ(glyphNameToUnicode("u1F600"), char32_t(0x1F600));
    CHECK_EQ(glyphNameToUnicode("uniXYZW"), char32_t(0));
    CHECK_EQ(glyphNameToUnicode("g123"), char32_t(0));
    CHECK_EQ(glyphNameToUnicode("alpha"), char32_t(0x3B1));
    CHECK_EQ(glyphNameToUnicode("afii10017"), char32_t(0x410));   // Cyrillic A, by its old name
    CHECK_EQ(glyphNameToUnicode("a1"), char32_t(0x2701));         // the first of the dingbats
    CHECK_EQ(glyphNameToUnicode("Lslash"), char32_t(0x141));
    CHECK_EQ(glyphNameToUnicode("a.sc"), U'a');                   // a variant of a
    CHECK_EQ(glyphNameToUnicode("uniD800"), char32_t(0));         // half of a pair is no character
    CHECK_EQ(glyphNameToUnicode(""), char32_t(0));
    CHECK_EQ(glyphNameToUnicode(".notdef"), char32_t(0));
}
