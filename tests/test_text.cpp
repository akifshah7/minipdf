#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "app/script.h"
#include "base/utf8.h"
#include "check.h"
#include "font/builtin.h"
#include "font/metrics.h"
#include "helpers.h"
#include "pdf/cmap.h"
#include "pdf/encoding.h"
#include "pdf/text.h"
#include "render/glyphcache.h"
#include "render/renderer.h"

using namespace minipdf;
using namespace minipdf::pdf;
using pdfwriter::RawPdf;

namespace {

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

// The text a map gives a code, whatever length the map wrote the code with.
bool has(const ToUnicode& map, uint32_t code) { return map.find(code, 1) != nullptr; }
std::u32string at(const ToUnicode& map, uint32_t code) { return has(map, code) ? *map.find(code, 1) : std::u32string(); }

std::string utf8(const std::u32string& text) {
    std::string out;
    for (char32_t c : text) appendUtf8(out, c);
    return out;
}

// A one-page file with one font, /FX, whose dictionary entries are given,
// with a ToUnicode map when `cmap` is not empty.
std::string fontPdf(const std::string& content, const std::string& fontEntries, const std::string& cmap = "",
                    bool flateMap = false) {
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add(std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << ") +
            standardFonts() + "/FX 5 0 R >> >> >>");
    pdf.addStream("", content);
    pdf.add("<< /Type /Font " + fontEntries + (cmap.empty() ? "" : " /ToUnicode 6 0 R") + " >>");
    if (!cmap.empty()) pdf.addStream("", cmap, flateMap);
    return pdf.build(catalog);
}

PageContent fontContent(const std::string& content, const std::string& fontEntries, const std::string& cmap = "") {
    auto doc = Document::fromBytes(fontPdf(content, fontEntries, cmap));
    return interpretPage(*doc, 0);
}

std::string textOf(const std::string& content, const std::string& fonts = "") {
    return extractText(contentOf(content, fonts).list);
}

// A page of the given size drawn at `scale` pixels a point.
Pixmap draw(const std::string& content, double scale, const std::string& mediaBox = "[0 0 200 220]") {
    auto doc = Document::fromBytes(onePagePdf(content, mediaBox));
    PageContent c = interpretPage(*doc, 0);
    int w, h;
    const Matrix m = pageToDevice(doc->page(0), scale, &w, &h);
    Pixmap page(w, h, 0xFFFFFFFF);
    GlyphCache cache;
    drawDisplayList(c.list, m, page, cache);
    return page;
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

const uint32_t kWhite = 0xFFFFFFFF, kRed = 0xFFFF0000, kBlue = 0xFF0000FF, kBlack = 0xFF000000;

}  // namespace

TEST(builtin_font_draws_the_latin_encodings_and_greek) {
    // Every character a code of the three Latin encodings stands for, and
    // the letters of the Symbol font.
    int checked = 0;
    for (const char* name : {"WinAnsiEncoding", "MacRomanEncoding", "StandardEncoding"}) {
        const char* const* table = baseEncoding(name);
        for (int code = 0; code < 256; ++code) {
            if (!table[code]) continue;
            const char32_t c = glyphNameToUnicode(table[code]);
            ++checked;
            if (c == 0 || !font::builtinHasGlyph(c)) {
                testing::fail(__FILE__, __LINE__, std::string(name) + " " + table[code] + " has no shape");
            }
        }
    }
    CHECK(checked > 550);
    const char* const* symbol = builtInEncoding(font::StandardFont::Symbol);
    for (int code = 'A'; code <= 'z'; ++code) {
        if ((code > 'Z' && code < 'a') || !symbol[code]) continue;
        const char32_t c = glyphNameToUnicode(symbol[code]);
        if (!font::builtinHasGlyph(c)) testing::fail(__FILE__, __LINE__, std::string("Symbol ") + symbol[code] + " has no shape");
    }
    for (char32_t c : {0x3B1, 0x3C9, 0x3A9, 0x394, 0x3BC, 0x2211, 0x221E, 0x2192, 0x20AC, 0x152, 0x17E, 0x151, 0x1E84}) {
        CHECK(font::builtinHasGlyph(c));
    }

    // Every shape, in every form, has ink and keeps to its place: within a
    // fifth of an em of its advance, between the accents of a capital and
    // the bottom of a descender.
    const std::vector<char32_t> all = font::builtinCharacters();
    CHECK(all.size() > 500);
    CHECK(std::is_sorted(all.begin(), all.end()));
    for (char32_t c : all) {
        CHECK(font::builtinHasGlyph(c));
        const double advance = font::builtinAdvance(c);
        if (c == ' ' || c == 0xA0) continue;
        CHECK(advance > 100 && advance < 1100);
        for (int form = 0; form < 3; ++form) {
            font::Style style;
            style.bold = form == 1;
            style.mono = form == 2;
            // 100 pixels to the em, the origin at (60, 150) of a 260 px square.
            Rasterizer r;
            font::addBuiltinGlyph(r, c, advance, style, Matrix{0.1, 0, 0, -0.1, 60, 150});
            if (r.empty()) {
                testing::fail(__FILE__, __LINE__, "glyph has no outline: " + std::to_string(c));
                continue;
            }
            int x0, y0, x1, y1;
            r.bounds(x0, y0, x1, y1);
            const bool inside = x0 >= 60 - 20 && x1 <= 60 + advance / 10 + 20 && y0 >= 150 - 102 && y1 <= 150 + 28;
            if (!inside) testing::fail(__FILE__, __LINE__, "glyph leaves its box: " + std::to_string(c));
        }
    }
    CHECK_NEAR(font::builtinAdvance('A'), 667, 0);
    CHECK_NEAR(font::builtinAdvance(0xC5), 667, 0);     // A with a ring is as wide as A
    CHECK_NEAR(font::builtinAdvance(0x4E2D), 0, 0);

    // An accented letter is its letter and more: the same ink below the
    // accent, and ink above it.
    auto ink = [](char32_t c, double advance) {
        Rasterizer r;
        font::addBuiltinGlyph(r, c, advance, {}, Matrix{0.1, 0, 0, -0.1, 60, 150});
        int x0, y0, x1, y1;
        r.bounds(x0, y0, x1, y1);
        return std::vector<int>{x0, y0, x1, y1};
    };
    const std::vector<int> e = ink('e', 556), eacute = ink(0xE9, 556), Eacute = ink(0xC9, 667), ccedilla = ink(0xE7, 500);
    CHECK_EQ(eacute[0], e[0]);
    CHECK_EQ(eacute[2], e[2]);
    CHECK_EQ(eacute[3], e[3]);
    CHECK(eacute[1] < e[1] - 15);                 // the accent stands above the letter
    CHECK(Eacute[1] < eacute[1] - 15);            // and higher on a capital
    CHECK(ccedilla[3] > ink('c', 500)[3] + 8);    // a cedilla hangs below
}

// Every glyph a page places is asked whether the built-in font has it, so
// the answer comes from a table by character and not from a search of the
// font: it has to be yes for the characters of the font and for no other.
TEST(builtin_font_says_which_characters_it_has) {
    const std::vector<char32_t> all = font::builtinCharacters();
    size_t next = 0, wrong = 0;
    for (char32_t c = 0; c < 0x30000; ++c) {
        const bool listed = next < all.size() && all[next] == c;
        if (listed) ++next;
        if (font::builtinHasGlyph(c) != listed && wrong++ < 5) {
            testing::fail(__FILE__, __LINE__, "wrong about character " + std::to_string(c));
        }
    }
    CHECK_EQ(next, all.size());
    CHECK(!font::builtinHasGlyph(0x10FFFF));
    CHECK(!font::builtinHasGlyph(0xFFFFFFFF));
}

TEST(fonts_take_their_codes_from_the_encoding) {
    // The same four bytes in each encoding.
    const std::string show = "BT /FX 10 Tf 0 0 Td <8EE9A5D0> Tj ET";
    PageContent mac = fontContent(show, "/Subtype /Type1 /BaseFont /Helvetica /Encoding /MacRomanEncoding");
    CHECK_EQ(runText(mac.list.runs[0]), utf8(U"\u00E9\u00C8\u2022\u2013"));
    PageContent win = fontContent(show, "/Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding");
    CHECK_EQ(runText(win.list.runs[0]), utf8(U"\u017D\u00E9\u00A5\u00D0"));
    // No encoding named: a standard text font has StandardEncoding.
    PageContent own = fontContent("BT /FX 10 Tf 0 0 Td <27AEE1F5> Tj ET", "/Subtype /Type1 /BaseFont /Times-Roman");
    CHECK_EQ(runText(own.list.runs[0]), utf8(U"\u2019\uFB01\u00C6\u0131"));
    CHECK(contains(own.fonts.at("FX")->describe(), "StandardEncoding, widths from the standard Times-Roman metrics"));
    CHECK_NEAR(own.list.runs[0].glyphs[1].x - own.list.runs[0].glyphs[0].x, 3.33, 1e-6);   // quoteright
    CHECK_NEAR(own.list.runs[0].glyphs[2].x - own.list.runs[0].glyphs[1].x, 5.56, 1e-6);   // fi
    CHECK_NEAR(own.list.runs[0].glyphs[3].x - own.list.runs[0].glyphs[2].x, 8.89, 1e-6);   // AE

    // /Differences on a named encoding and on the font's own, with widths
    // by glyph name from the standard metrics.
    PageContent named = fontContent("BT /FX 10 Tf 0 0 Td <41808182E9> Tj ET",
                                    "/Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding << /BaseEncoding "
                                    "/WinAnsiEncoding /Differences [128 /Lslash /ohungarumlaut 130 /uni0126] >>");
    const TextRun& run = named.list.runs[0];
    CHECK_EQ(runText(run), utf8(U"A\u0141\u0151\u0126\u00E9"));
    CHECK_NEAR(run.glyphs[1].x, 7.22, 1e-6);                      // A in Helvetica-Bold
    CHECK_NEAR(run.glyphs[2].x - run.glyphs[1].x, 6.11, 1e-6);    // Lslash
    CHECK_NEAR(run.glyphs[3].x - run.glyphs[2].x, 6.11, 1e-6);    // ohungarumlaut
    CHECK_NEAR(run.glyphs[4].x - run.glyphs[3].x, 2.78, 1e-6);    // a glyph the font has not: its missing width
    CHECK_EQ(named.glyphsWithoutShape, size_t(1));                // H with a stroke
    CHECK(contains(named.fonts.at("FX")->describe(), "WinAnsiEncoding with /Differences"));

    // Symbol and ZapfDingbats have their own codes, glyphs and widths.
    PageContent symbol = fontContent("BT /FX 10 Tf 0 0 Td (abmDW\\245) Tj ET", "/Subtype /Type1 /BaseFont /Symbol");
    CHECK_EQ(runText(symbol.list.runs[0]), utf8(U"\u03B1\u03B2\u03BC\u0394\u03A9\u221E"));   // the letters, not the look-alike signs
    CHECK_NEAR(symbol.list.runs[0].glyphs[1].x, 6.31, 1e-6);
    CHECK_NEAR(symbol.list.runs[0].glyphs[2].x, 6.31 + 5.49, 1e-6);
    CHECK_EQ(symbol.glyphsWithoutShape, size_t(0));
    CHECK(contains(symbol.fonts.at("FX")->describe(), "the font's own encoding, widths from the standard Symbol metrics"));
    PageContent dingbats = fontContent("BT /FX 10 Tf 0 0 Td (!4) Tj ET", "/Subtype /Type1 /BaseFont /ZapfDingbats");
    CHECK_EQ(runText(dingbats.list.runs[0]), utf8(U"\u2701\u2714"));
    CHECK_NEAR(dingbats.list.runs[0].glyphs[1].x, 9.74, 1e-6);
    CHECK_EQ(dingbats.glyphsWithoutShape, size_t(2));             // drawn as boxes
    // /Differences on Symbol starts from Symbol's encoding.
    PageContent changed = fontContent("BT /FX 10 Tf 0 0 Td (ab) Tj ET",
                                      "/Subtype /Type1 /BaseFont /Symbol /Encoding << /Differences [98 /omega] >>");
    CHECK_EQ(runText(changed.list.runs[0]), utf8(U"\u03B1\u03C9"));

    // Every standard font by name, with the width its own metrics give an é.
    struct Case {
        const char* name;
        double eacute, W;
    };
    for (const Case& c : {Case{"Helvetica", 556, 944}, Case{"Helvetica-Bold", 556, 944}, Case{"Helvetica-Oblique", 556, 944},
                          Case{"Helvetica-BoldOblique", 556, 944}, Case{"Times-Roman", 444, 944}, Case{"Times-Bold", 444, 1000},
                          Case{"Times-Italic", 444, 833}, Case{"Times-BoldItalic", 444, 889}, Case{"Courier", 600, 600},
                          Case{"Courier-Bold", 600, 600}, Case{"Courier-Oblique", 600, 600}, Case{"Courier-BoldOblique", 600, 600}}) {
        PageContent page = fontContent("BT /FX 100 Tf 0 0 Td <E95720> Tj ET", std::string("/Subtype /Type1 /BaseFont /") + c.name +
                                                                                 " /Encoding /WinAnsiEncoding");
        const TextRun& r = page.list.runs[0];
        CHECK_NEAR(r.glyphs[1].x, c.eacute / 10, 1e-6);
        CHECK_NEAR(r.glyphs[2].x - r.glyphs[1].x, c.W / 10, 1e-6);
    }
}

TEST(to_unicode_maps_are_read) {
    const std::string head = "/CIDInit /ProcSet findresource begin 12 dict begin begincmap /CMapType 2 def\n"
                             "1 begincodespacerange <00> <FF> endcodespacerange\n";
    ToUnicode map = parseToUnicode(head +
                                   "4 beginbfchar\n<01> <00660069>\n<02> <D835DC4E>\n<03> <0041>\n<04> /eacute\nendbfchar\n"
                                   "3 beginbfrange\n<20> <22> <0061>\n<30> <32> [<0058> <00590059> <005A>]\n"
                                   "<40> <41> <D83DDE00>\nendbfrange\nendcmap end end");
    CHECK(at(map, 1) == U"fi");                    // a ligature is two letters
    CHECK(at(map, 2) == U"\U0001D44E");            // a pair of surrogates is one character
    CHECK(at(map, 3) == U"A");
    CHECK(at(map, 4) == U"\u00E9");                // a glyph name where the text should be
    CHECK(at(map, 0x20) == U"a" && at(map, 0x21) == U"b" && at(map, 0x22) == U"c");
    CHECK(at(map, 0x30) == U"X" && at(map, 0x31) == U"YY" && at(map, 0x32) == U"Z");
    CHECK(at(map, 0x40) == U"\U0001F600" && at(map, 0x41) == U"\U0001F601");
    CHECK_EQ(map.text.size(), size_t(12));

    // Codes of two bytes, a destination of one byte, and what cannot be read.
    map = parseToUnicode("2 beginbfchar <0041> <0042> <05> <43> endbfchar\n"
                         "5 beginbfchar <06> <0000> <07> <DC00> <08> (not hex) <0102030405> <0041> <09> endbfchar\n"
                         "3 beginbfrange <50> <4F> <0041> <60> <62> [<0041>] <70> <71> endbfrange <80> <0041>");
    CHECK(at(map, 0x41) == U"B");
    CHECK(at(map, 5) == U"C");
    CHECK(!has(map, 6));                     // a map to nothing
    CHECK(at(map, 7) == U"\uFFFD");                // half a pair
    CHECK(has(map, 8));                     // any string is taken as it stands
    CHECK(!has(map, 0x50));                  // a range that runs backwards
    CHECK(at(map, 0x60) == U"A" && !has(map, 0x61));
    CHECK(!has(map, 0x70) && !has(map, 0x80));
    CHECK(parseToUnicode("").text.empty());
    CHECK(parseToUnicode("beginbfchar beginbfrange <00> <FFFFFFFF> <0041> [ [ ( endbfrange").text.empty());
    // A range as long as a map may be, and one beyond it.
    CHECK_EQ(parseToUnicode("1 beginbfrange <0000> <FFFF> <0000> endbfrange").text.size(), size_t(65535));
    CHECK(parseToUnicode("1 beginbfrange <00000000> <00FFFFFF> <0041> endbfrange").text.empty());
}

TEST(to_unicode_maps_give_the_text_and_the_encoding_the_shape) {
    const std::string map = "2 beginbfchar <01> <00660069> <41> <0058> endbfchar 1 beginbfrange <61> <63> <0031> endbfrange";
    // The glyph is fi, the text is f and i; the glyph is A, the text says X.
    PageContent c = fontContent("BT /FX 10 Tf 0 0 Td (\\001Aabcz) Tj ET",
                                "/Subtype /Type1 /BaseFont /Helvetica /Encoding << /BaseEncoding /WinAnsiEncoding "
                                "/Differences [1 /fi] >>", map);
    const TextRun& run = c.list.runs[0];
    CHECK_EQ(runText(run), std::string("fiX123z"));    // z is not in the map: its glyph says
    CHECK_EQ(extractText(c.list), std::string("fiX123z\n"));
    CHECK_EQ(run.glyphs[0].unicode, char32_t(0xFB01)); // drawn as the ligature
    CHECK_EQ(run.glyphs[1].unicode, U'A');             // and as the A it is
    CHECK(run.font->toUnicode);
    CHECK(contains(run.font->describe(), "text from its /ToUnicode map"));
    CHECK_EQ(c.glyphsWithoutShape, size_t(0));

    // Glyph names that say nothing, as embedded subsets have them: the map
    // is all there is, for the text and for which shape to draw.
    PageContent subset = fontContent("BT /FX 10 Tf 0 0 Td <2122232124> Tj ET",
                                     "/Subtype /Type1 /BaseFont /ABCDEF+Thing /FirstChar 33 /LastChar 36 /Widths [500 600 700 800] "
                                     "/Encoding << /Differences [33 /g1 /g2 /g3 /g4] >>",
                                     "3 beginbfchar <21> <0153> <22> <03B1> <23> <4E2D> endbfchar");
    CHECK_EQ(runText(subset.list.runs[0]), utf8(U"\u0153\u03B1\u4E2D\u0153\uFFFD"));
    CHECK_EQ(subset.list.runs[0].glyphs[0].unicode, char32_t(0x153));
    CHECK_EQ(subset.list.runs[0].glyphs[4].unicode, char32_t(0));
    CHECK_NEAR(subset.list.runs[0].glyphs[2].x, 11, 1e-6);
    CHECK_EQ(subset.glyphsWithoutShape, size_t(2));    // the Chinese character and the one nobody names

    // Without the map the same font has no text to give.
    PageContent bare = fontContent("BT /FX 10 Tf 0 0 Td <2122> Tj ET",
                                   "/Subtype /Type1 /BaseFont /ABCDEF+Thing /FirstChar 33 /LastChar 36 /Widths [500 600 700 800] "
                                   "/Encoding << /Differences [33 /g1 /g2 /g3 /g4] >>");
    CHECK_EQ(runText(bare.list.runs[0]), utf8(U"\uFFFD\uFFFD"));
    CHECK(!bare.list.runs[0].font->toUnicode);

    // A compressed map, and one whose data is damaged: a font without a map.
    const std::string entries = "/Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding";
    const std::string packed = fontPdf("BT /FX 10 Tf 0 0 Td (A) Tj ET", entries, map, true);
    CHECK_EQ(extractText(interpretPage(*Document::fromBytes(packed), 0).list), std::string("X\n"));
    std::string damaged = packed;
    const size_t data = damaged.find("stream\n", damaged.find("6 0 obj")) + 7;
    for (size_t i = data; i < data + 20; ++i) damaged[i] = '#';
    PageContent d = interpretPage(*Document::fromBytes(damaged), 0);
    CHECK_EQ(extractText(d.list), std::string("A\n"));
    CHECK(d.error.empty());
}

TEST(character_and_word_spacing_belong_to_the_advance) {
    PageContent c = contentOf("BT /F1 10 Tf 0 0 Td 2 Tc 3 Tw (a b) Tj 150 Tz (cd) Tj ET");
    const TextRun& run = c.list.runs[0];
    CHECK_NEAR(run.glyphs[0].spacing, 200, 1e-3);      // 2 points at 10 points: 200 thousandths of an em
    CHECK_NEAR(run.glyphs[1].spacing, 500, 1e-3);      // a space gets the word spacing too
    CHECK_NEAR(run.glyphs[1].x, 5.56 + 2, 1e-9);
    CHECK_NEAR(run.glyphs[2].x, 5.56 + 2 + 2.78 + 5, 1e-9);
    // Horizontal scaling stretches the spacing with the glyphs.
    const TextRun& wide = c.list.runs[1];
    CHECK_NEAR(wide.glyphs[1].x - wide.glyphs[0].x, (5.0 + 2) * 1.5, 1e-9);
    CHECK_NEAR(wide.glyphs[0].spacing, 200, 1e-3);
}

TEST(text_extraction_keeps_letter_spaced_words_together) {
    // Character spacing: wide letters, real spaces.
    CHECK_EQ(textOf("BT /F1 12 Tf 72 700 Td 3 Tc (SPACED HEADING) Tj ET"), std::string("SPACED HEADING\n"));
    CHECK_EQ(textOf("BT /F1 12 Tf 72 700 Td 9 Tc (very wide) Tj 0 Tc ( then not) Tj ET"), std::string("very wide then not\n"));
    // Squeezed together, and still words.
    CHECK_EQ(textOf("BT /F1 12 Tf 72 700 Td -1 Tc (tight text here) Tj ET"), std::string("tight text here\n"));
    // Word spacing on its own leaves one space.
    CHECK_EQ(textOf("BT /F1 12 Tf 72 700 Td 20 Tw (far apart words) Tj ET"), std::string("far apart words\n"));

    // Each letter moved in a TJ array, with no space characters at all: the
    // usual gap is between letters, the wider one between words.
    CHECK_EQ(textOf("BT /F1 12 Tf 72 700 Td [(S)-300(P)-300(A)-300(C)-300(E)-300(D)-900(O)-300(U)-300(T)] TJ ET"),
             std::string("SPACED OUT\n"));
    // The same next to ordinary text on the line.
    CHECK_EQ(textOf("BT /F1 12 Tf 72 700 Td (Chapter 1) Tj 100 0 Td [(T)-300(I)-300(T)-300(L)-300(E)-900(H)-300(E)-300(R)-300(E)] TJ ET"),
             std::string("Chapter 1 TITLE HERE\n"));
    // And with an operator for every letter.
    std::string letters = "BT /F1 12 Tf 72 700 Td ";
    for (char ch : std::string("WIDE WORDS")) {
        // Each letter 4 points after the one before, and 8 more between the words.
        const double width = font::standardWidth(font::StandardFont::Helvetica, static_cast<unsigned char>(ch)) * 0.012;
        if (ch == ' ') letters += "8 0 Td ";
        else letters += std::string("(") + ch + ") Tj " + pdfwriter::num(width + 4) + " 0 Td ";
    }
    CHECK_EQ(textOf(letters + "ET"), std::string("WIDE WORDS\n"));

    // Ordinary text is read as before: a gap in a TJ array is a space, kerning is not.
    CHECK_EQ(textOf("BT /F1 10 Tf 72 700 Td [(Hello)-333(world,)-333(here)-333(are)-333(words)] TJ ET"),
             std::string("Hello world, here are words\n"));
    CHECK_EQ(textOf("BT /F1 10 Tf 72 700 Td [(A)80(V)80(A)-20(T)110(A)80(R)] TJ ET"), std::string("AVATAR\n"));
    // A few things set apart are not letter spacing: there is too little to judge by.
    CHECK_EQ(textOf("BT /F1 10 Tf 72 700 Td [(a)-600(b)-600(c)] TJ ET"), std::string("a b c\n"));
    CHECK_EQ(textOf("BT /F1 10 Tf 72 700 Td (x) Tj 30 0 Td (y) Tj ET"), std::string("x y\n"));
    // Columns of single letters far apart stay apart.
    CHECK_EQ(textOf("BT /F1 10 Tf 72 700 Td [(a)-3000(b)-3000(c)-3000(d)-3000(e)-3000(f)-3000(g)] TJ ET"),
             std::string("a b c d e f g\n"));
}

TEST(render_modes_are_read) {
    PageContent c = contentOf("0.5 G 1 0 0 RG 3 w BT /F1 10 Tf 0 0 Td (a) Tj 1 Tr (b) Tj ET "
                              "q 2 0 0 2 0 0 cm 0 0 1 RG 0 1 0 0 K BT /F1 10 Tf 2 Tr (c) Tj ET Q "
                              "BT /F1 10 Tf 3 Tr (d) Tj 0 0 0 1 K 0.2 0.4 0.6 SC 7 Tr (e) Tj ET");
    CHECK_EQ(c.list.runs.size(), size_t(5));
    CHECK(c.list.runs[0].fills() && !c.list.runs[0].outlines());
    CHECK(!c.list.runs[1].fills() && c.list.runs[1].outlines());
    CHECK_EQ(c.list.runs[1].stroke.rgb(), 0xFF0000u);
    CHECK_NEAR(c.list.runs[1].lineWidth, 3, 1e-9);
    CHECK(c.list.runs[2].fills() && c.list.runs[2].outlines());
    CHECK_EQ(c.list.runs[2].stroke.rgb(), 0xFF00FFu);            // magenta, from K
    CHECK_NEAR(c.list.runs[2].lineWidth, 6, 1e-9);               // the line width is scaled with the page
    CHECK(!c.list.runs[3].fills() && !c.list.runs[3].outlines());
    CHECK_EQ(c.list.runs[3].stroke.rgb(), 0xFF0000u);            // Q brought the red back
    CHECK_EQ(c.list.runs[4].stroke.rgb(), 0x336699u);
    CHECK(!c.list.runs[4].fills() && !c.list.runs[4].outlines());
    CHECK(c.warnings.empty());
    // All of it is text, whatever it paints.
    std::string text = extractText(c.list);
    text.erase(std::remove(text.begin(), text.end(), '\n'), text.end());
    CHECK_EQ(text, std::string("abcde"));

    // Clipping: the glyphs of modes 4 to 7 become a shape at ET, within the
    // shape before; Q takes it off again.
    PageContent clip = contentOf("BT /F1 10 Tf (none) Tj ET q BT /F1 10 Tf 7 Tr (A) Tj 4 Tr (B) Tj 0 Tr (inside) Tj ET "
                                 "BT /F1 10 Tf (one) Tj 5 Tr (C) Tj ET BT /F1 10 Tf 0 Tr (two) Tj ET Q "
                                 "BT /F1 10 Tf (free) Tj ET");
    CHECK_EQ(clip.list.clips.size(), size_t(2));
    CHECK_EQ(clip.list.clips[0].parent, -1);
    CHECK_EQ(clip.list.clips[0].runs.size(), size_t(2));        // A and B
    CHECK_EQ(clip.list.clips[1].parent, 0);
    CHECK_EQ(clip.list.clips[1].runs.size(), size_t(1));        // C
    std::vector<int> clips;
    for (const TextRun& run : clip.list.runs) clips.push_back(run.clip);
    // none, A, B, inside: no clip until ET. one, C: the first. two: both. free: none.
    CHECK(clips == (std::vector<int>{-1, -1, -1, -1, 0, 0, 1, -1}));

    // More clipping text than is kept: said, and the page still reads.
    std::string many;
    for (int i = 0; i < 70; ++i) many += "BT /F1 10 Tf 7 Tr (x) Tj ET ";
    PageContent capped = contentOf(many + "BT /F1 10 Tf 0 Tr (end) Tj ET");
    CHECK_EQ(capped.list.clips.size(), size_t(64));
    CHECK_EQ(capped.warnings.size(), size_t(1));
    CHECK(contains(capped.warnings[0], "clipping shape"));
    CHECK_EQ(capped.list.runs.back().clip, 63);
}

TEST(render_modes_are_drawn) {
    // A 100 pt H at (50, 60) on a 200 x 220 page, two pixels to the point.
    // Its left stem is 7.6 pt wide about x = 61.9; (62, 120) is its middle.
    auto at = [](const Pixmap& p, double x, double y) { return p.at(static_cast<int>(x * 2), static_cast<int>((220 - y) * 2)); };
    const std::string h = " BT /F1 100 Tf 50 60 Td (H) Tj ET";
    const std::string colours = "0 0 1 rg 1 0 0 RG 2 w";

    const Pixmap fill = draw(colours + " 0 Tr" + h, 2);
    CHECK_EQ(at(fill, 62, 120), kBlue);
    CHECK_EQ(at(fill, 58.6, 120), kBlue);                // just inside its edge
    CHECK_EQ(at(fill, 57.4, 120), kWhite);               // just outside

    // The outline is 2 pt wide, centred on the edge of the shape: red from
    // 57.1 to 59.1, and nothing in the middle of the stem.
    const Pixmap outline = draw(colours + " 1 Tr" + h, 2);
    CHECK_EQ(at(outline, 62, 120), kWhite);
    CHECK_EQ(at(outline, 58.1, 120), kRed);
    CHECK_EQ(at(outline, 57.6, 120), kRed);
    CHECK_EQ(at(outline, 56.4, 120), kWhite);
    CHECK_EQ(at(outline, 65.7, 120), kRed);              // the other edge of the stem
    const InkBox outlined = inkBox(outline), filled = inkBox(fill);
    CHECK(outlined.x0 < filled.x0 && outlined.y1 > filled.y1);      // one pixel further out all round
    CHECK(outlined.pixels < filled.pixels);                         // though it covers less

    const Pixmap both = draw(colours + " 2 Tr" + h, 2);
    CHECK_EQ(at(both, 62, 120), kBlue);
    CHECK_EQ(at(both, 58.1, 120), kRed);
    CHECK_EQ(at(both, 56.4, 120), kWhite);

    // A thicker line; and a width of nothing, which is the thinnest line there is.
    const Pixmap thick = draw("1 0 0 RG 6 w 1 Tr" + h, 2);
    CHECK_EQ(at(thick, 62, 120), kWhite);                // 0.8 pt are still open in the middle
    CHECK_EQ(at(thick, 55.6, 120), kRed);
    CHECK_EQ(at(thick, 60.5, 120), kRed);
    const Pixmap hair = draw("1 0 0 RG 0 w 1 Tr" + h, 2);
    CHECK_EQ(at(hair, 62, 120), kWhite);
    CHECK(inkBox(hair).pixels > 200);

    // A file can ask for any width. One wider than the type is tall is drawn
    // at that, which already fills the letter and its surroundings in.
    const Pixmap absurd = draw("1 0 0 RG 999999999 w 1 Tr" + h, 2);
    CHECK_EQ(at(absurd, 62, 120), kRed);
    CHECK_EQ(at(absurd, 20, 120), kRed);                 // half an em to the left of the stem
    CHECK_EQ(at(absurd, 2, 215), kWhite);                // and no further
    CHECK(inkBox(draw("1 0 0 RG 1e30 w 2 Tr BT /F1 1e9 Tf 50 60 Td (H) Tj ET", 2)).pixels >= 0);

    CHECK_EQ(inkBox(draw(colours + " 3 Tr" + h, 2)).pixels, 0L);
    CHECK_EQ(inkBox(draw(colours + " 7 Tr" + h, 2)).pixels, 0L);

    // Clipping. The H is the shape; a row of black bars (the letter l, set
    // tight) is drawn across it and shows only inside the stems.
    // 115 of them a point apart, each 1.5 pt wide: a solid bar from x = 21 to 136, y = 96 to 108.
    const std::string bars = " BT /F1 20 Tf -3.44 Tc 0 0 0 rg 0 Tr 20 95 Td (" + std::string(115, 'l') + ") Tj ET";
    const Pixmap unclipped = draw(bars, 2);
    CHECK_EQ(at(unclipped, 30, 104), kBlack);
    CHECK_EQ(at(unclipped, 62, 104), kBlack);
    CHECK_EQ(at(unclipped, 80, 104), kBlack);
    const Pixmap clipped = draw("q " + colours + " 7 Tr" + h + bars + " Q", 2);
    CHECK_EQ(at(clipped, 62, 104), kBlack);              // inside the left stem
    CHECK_EQ(at(clipped, 110, 104), kBlack);             // and the right one
    CHECK_EQ(at(clipped, 30, 104), kWhite);              // left of the H
    CHECK_EQ(at(clipped, 80, 104), kWhite);              // between its stems
    CHECK_EQ(at(clipped, 62, 80), kWhite);               // the H itself is not painted
    const InkBox inside = inkBox(clipped);
    CHECK(inside.x0 >= 2 * 58 && inside.x1 <= 2 * 116);

    // Modes 4 to 6 paint as 0 to 2 and clip as well.
    const Pixmap fillClip = draw("q " + colours + " 4 Tr" + h + bars + " Q", 2);
    CHECK_EQ(at(fillClip, 62, 104), kBlack);
    CHECK_EQ(at(fillClip, 62, 80), kBlue);
    CHECK_EQ(at(fillClip, 80, 104), kWhite);
    const Pixmap outlineClip = draw("q " + colours + " 5 Tr" + h + bars + " Q", 2);
    CHECK_EQ(at(outlineClip, 62, 104), kBlack);
    CHECK_EQ(at(outlineClip, 62, 80), kWhite);
    CHECK_EQ(at(outlineClip, 57.6, 80), kRed);           // the outline was drawn before the clip took hold
    CHECK_EQ(at(outlineClip, 80, 104), kWhite);

    // Q ends the clip; a second shape cuts the first down to what both cover.
    const Pixmap after = draw("q 7 Tr" + h + " Q" + bars, 2);
    CHECK_EQ(at(after, 30, 104), kBlack);
    const Pixmap twice = draw("q 7 Tr" + h + " BT /F1 100 Tf 7 Tr 100 60 Td (I) Tj ET" + bars + " Q", 2);
    CHECK_EQ(at(twice, 62, 104), kWhite);                // in the H but not in the I
    CHECK_EQ(at(twice, 113.9, 104), kBlack);             // the I stands on the H's right stem
    CHECK_EQ(at(twice, 30, 104), kWhite);

    // A glyph too large for the glyph cache goes the same ways.
    const Pixmap large = draw("0 0 1 rg 1 0 0 RG 4 w 2 Tr BT /F1 400 Tf 20 40 Td (I) Tj ET", 2, "[0 0 200 400]");
    auto big = [&](double x, double y) { return large.at(static_cast<int>(x * 2), static_cast<int>((400 - y) * 2)); };
    CHECK_EQ(big(75.6, 200), kBlue);                     // the stem is 30.4 pt wide about x = 75.6
    CHECK_EQ(big(60.4, 200), kRed);
    CHECK_EQ(big(57, 200), kWhite);
    const Pixmap largeClip = draw("q 7 Tr BT /F1 400 Tf 20 40 Td (I) Tj ET BT /F1 20 Tf -3.44 Tc 0 Tr 20 195 Td (" +
                                      std::string(115, 'l') + ") Tj ET Q", 2, "[0 0 200 400]");
    auto bigClip = [&](double x, double y) { return largeClip.at(static_cast<int>(x * 2), static_cast<int>((400 - y) * 2)); };
    CHECK_EQ(bigClip(75.6, 200), kBlack);
    CHECK_EQ(bigClip(40, 200), kWhite);
    CHECK_EQ(bigClip(110, 200), kWhite);
}

TEST(script_prints_glyphs) {
    const std::string path = tempPath("text_glyphs.pdf");
    std::ofstream(path, std::ios::binary) << onePagePdf("BT /F1 10 Tf 72 700 Td 1 Tc (AV) Tj [(fi) 50 (\\351)] TJ ET");
    ScriptResult r = script("open " + path + "; glyphs");
    std::remove(path.c_str());
    CHECK(r.ok);
    CHECK(contains(r.out, "         x         y  advance    size  font  code  text\n"));
    CHECK(contains(r.out, "    72.000   700.000    7.670   10.00  /F1     65  \"A\"\n"));    // 6.67 and the spacing
    CHECK(contains(r.out, "    79.670   700.000    7.670   10.00  /F1     86  \"V\"\n"));
    CHECK(contains(r.out, "    87.340   700.000    3.780   10.00  /F1    102  \"f\"\n"));
    CHECK(contains(r.out, "    93.840   700.000    6.560   10.00  /F1    233  \"\xC3\xA9\"\n"));   // moved back by the 50
}
