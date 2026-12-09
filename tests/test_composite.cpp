// Composite (Type0) fonts: two-byte codes, /W widths and ToUnicode maps, and
// what is said when a font cannot name its characters; CMaps in the file with
// codes of several lengths, CMaps built on others, and vertical writing.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "app/script.h"
#include "base/utf8.h"
#include "check.h"
#include "helpers.h"
#include "pdf/cmap.h"
#include "pdf/text.h"
#include "render/glyphcache.h"
#include "render/renderer.h"
#include "view/viewer.h"

using namespace minipdf;
using namespace minipdf::pdf;
using pdfwriter::RawPdf;

namespace {

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

bool anyWarning(const PageContent& c, const std::string& needle) {
    for (const std::string& w : c.warnings) {
        if (contains(w, needle)) return true;
    }
    return false;
}

std::string utf8(const std::u32string& text) {
    std::string out;
    for (char32_t c : text) appendUtf8(out, c);
    return out;
}

// The parts of a composite font, each of which a test may change or leave out.
struct Parts {
    std::string encoding = "/Encoding /Identity-H";
    std::string descendants = "/DescendantFonts [6 0 R]";
    std::string cidEntries = "/DW 750 /W [3 [278] 36 [667 667 722] 100 110 500 65535 [123]]";
    std::string descriptor = "/Flags 4";
    // What the font has for /ToUnicode: the text of a CMap, written as a
    // stream; or with `mapObject` the object itself.
    std::string map = "1 begincodespacerange <0000> <FFFF> endcodespacerange\n"
                      "2 beginbfchar\n<0003> <0020>\n<FFFF> <2603>\nendbfchar\n"
                      "2 beginbfrange\n<0024> <0026> <0041>\n<0064> <006E> <0061>\nendbfrange\n";
    std::string mapObject;
    bool flateMap = false;
    // A CMap of the font's own: its text becomes object 9, which /Encoding
    // then names, with `cmapEntries` in the stream's dictionary. `baseCMap`
    // becomes object 10, for /UseCMap 10 0 R among those entries.
    std::string cmap, cmapEntries, baseCMap, baseEntries;
    bool flateCMap = false;
};

// A one-page file whose font /FC is a composite font made of the parts.
std::string compositePdf(const std::string& content, const Parts& parts = Parts()) {
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add(std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << ") +
            standardFonts() + "/FC 5 0 R >> >> >>");
    pdf.addStream("", content);
    const bool mapped = !parts.map.empty() || !parts.mapObject.empty();
    pdf.add("<< /Type /Font /Subtype /Type0 /BaseFont /ABCDEF+Sample " +
            (parts.cmap.empty() ? parts.encoding : std::string("/Encoding 9 0 R")) + " " + parts.descendants +
            (mapped ? " /ToUnicode 8 0 R" : "") + " >>");
    pdf.add("<< /Type /Font /Subtype /CIDFontType2 /BaseFont /ABCDEF+Sample /CIDSystemInfo << /Registry (Adobe) /Ordering "
            "(Identity) /Supplement 0 >> /FontDescriptor 7 0 R " + parts.cidEntries + " >>");
    pdf.add("<< /Type /FontDescriptor /FontName /ABCDEF+Sample " + parts.descriptor + " >>");
    if (!parts.mapObject.empty()) pdf.add(parts.mapObject);
    else if (!parts.map.empty()) pdf.addStream("", parts.map, parts.flateMap);
    else pdf.add("null");
    if (!parts.cmap.empty()) pdf.addStream("/Type /CMap " + parts.cmapEntries, parts.cmap, parts.flateCMap);
    if (!parts.baseCMap.empty()) pdf.addStream("/Type /CMap " + parts.baseEntries, parts.baseCMap);
    return pdf.build(catalog);
}

PageContent compositeContent(const std::string& content, const Parts& parts = Parts()) {
    return interpretPage(*Document::fromBytes(compositePdf(content, parts)), 0);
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

Pixmap drawn(const std::string& pdf, double scale) {
    auto doc = Document::fromBytes(pdf);
    PageContent c = interpretPage(*doc, 0);
    int w, h;
    const Matrix m = pageToDevice(doc->page(0), scale, &w, &h);
    Pixmap page(w, h, 0xFFFFFFFF);
    GlyphCache cache;
    drawDisplayList(c.list, m, page, cache);
    return page;
}

const char* const kMissing = "does not say what its characters are (it has no /ToUnicode map)";

}  // namespace

TEST(composite_fonts_read_two_bytes_to_a_code) {
    // A B space C, then a (CID 100, in a /W range), CID 65535, and CID 512,
    // which neither /W nor the map knows.
    PageContent c = compositeContent("BT /FC 10 Tf 100 700 Td <0024002500030026> Tj <0064FFFF0200> Tj ET");
    CHECK(c.error.empty());
    CHECK_EQ(c.list.runs.size(), size_t(2));
    CHECK_EQ(c.glyphs, size_t(7));
    const TextRun& first = c.list.runs[0];
    const TextRun& second = c.list.runs[1];
    CHECK_EQ(first.glyphs.size(), size_t(4));
    CHECK_EQ(first.glyphs[0].code, 0x24u);
    CHECK_EQ(first.glyphs[3].code, 0x26u);
    CHECK_EQ(second.glyphs[1].code, 0xFFFFu);
    CHECK_EQ(first.glyphs[0].unicode, U'A');
    CHECK_EQ(first.glyphs[2].unicode, U' ');
    // The widths: /W by list and by range, the last CID there is, and /DW.
    CHECK_NEAR(first.glyphs[0].x, 100, 1e-9);
    CHECK_NEAR(first.glyphs[1].x, 106.67, 1e-9);
    CHECK_NEAR(first.glyphs[2].x, 113.34, 1e-9);
    CHECK_NEAR(first.glyphs[3].x, 116.12, 1e-9);
    CHECK_NEAR(second.glyphs[0].x, 123.34, 1e-9);
    CHECK_NEAR(second.glyphs[1].x, 128.34, 1e-9);
    CHECK_NEAR(second.glyphs[2].x, 129.57, 1e-9);
    CHECK_NEAR(second.glyphs[2].width, 750, 1e-9);
    CHECK_EQ(runText(first), std::string("AB C"));
    CHECK_EQ(runText(second), utf8(U"a\u2603\uFFFD"));
    CHECK_EQ(extractText(c.list), utf8(U"AB Ca\u2603\uFFFD\n"));
    // The snowman is not in the built-in font and CID 512 is not in the map.
    CHECK_EQ(c.glyphsWithoutShape, size_t(2));
    CHECK_EQ(c.glyphsLeftOut, size_t(0));

    const Font& font = *first.font;
    CHECK(font.supported && font.composite && font.toUnicode && !font.embedded);
    CHECK_EQ(font.cmap->codeLengths(), std::string("2"));
    CHECK_EQ(font.baseFont, std::string("Sample"));
    CHECK_EQ(font.describe(), std::string("Sample, Type0 (CIDFontType2), Identity-H, text from its /ToUnicode map, widths "
                                          "from the file, not embedded, drawn with built-in sans"));
    CHECK(font.problems.empty());
    // Only the code the map does not have is worth a warning.
    CHECK_EQ(c.warnings.size(), size_t(1));
    CHECK(anyWarning(c, "font /FC (Sample): 1 character on this page is not in its /ToUnicode map"));
    CHECK(contains(c.fontTrouble, "1 character on this page is not in its /ToUnicode map"));

    // A page whose codes are all known has nothing to say.
    PageContent clean = compositeContent("BT /FC 10 Tf 100 700 Td <00240025> Tj ET");
    CHECK(clean.warnings.empty());
    CHECK(clean.fontTrouble.empty());

    // A literal string is the same bytes, escapes and all: "\000$" is CID 36.
    PageContent literal = compositeContent("BT /FC 10 Tf 0 0 Td (\\000$\\000%\\000\\003\\000&) Tj ET");
    CHECK_EQ(extractText(literal.list), std::string("AB C\n"));
}

TEST(composite_fonts_take_their_style_from_the_descendant) {
    Parts parts;
    parts.descriptor = "/Flags 65 /ItalicAngle -12 /FontWeight 700 /FontFile2 9 0 R";
    PageContent c = compositeContent("BT /FC 10 Tf 0 0 Td <0024> Tj ET", parts);
    const Font& font = *c.fonts.at("FC");
    CHECK(font.style.bold && font.style.italic && font.style.mono);
    CHECK(font.embedded);
    // The descriptor names a font program that is not in the file.
    CHECK(contains(font.describe(), "embedded program cannot be read (its /FontFile2 is not a stream in the file), drawn with "
                                    "built-in mono bold italic"));
}

TEST(composite_fonts_do_not_take_word_spacing) {
    // Tw is for the one-byte code 32. In a composite font no code is that,
    // neither CID 32 nor the code that stands for a space.
    PageContent c = compositeContent("BT /FC 10 Tf 0 0 Td 5 Tw 1 Tc <000300200024> Tj ET");
    const TextRun& run = c.list.runs[0];
    CHECK_NEAR(run.glyphs[0].spacing, 100, 1e-6);   // the character spacing alone
    CHECK_NEAR(run.glyphs[1].spacing, 100, 1e-6);
    CHECK_NEAR(run.glyphs[1].x, 2.78 + 1, 1e-9);
    CHECK_NEAR(run.glyphs[2].x, 2.78 + 1 + 7.5 + 1, 1e-9);
    // The same operators in a simple font, where the space is widened.
    PageContent simple = contentOf("BT /F1 10 Tf 0 0 Td 5 Tw 1 Tc ( A) Tj ET");
    CHECK_NEAR(simple.list.runs[0].glyphs[0].spacing, 600, 1e-6);

    // TJ numbers move two-byte text as they move any other.
    PageContent tj = compositeContent("BT /FC 10 Tf 0 0 Td [<0024> -1000 <0025> 200 <00260024>] TJ ET");
    const TextRun& moved = tj.list.runs[0];
    CHECK_EQ(moved.glyphs.size(), size_t(4));
    CHECK_NEAR(moved.glyphs[1].x, 6.67 + 10, 1e-9);
    CHECK_NEAR(moved.glyphs[2].x, 6.67 + 10 + 6.67 - 2, 1e-9);
    CHECK_NEAR(moved.glyphs[3].x, 6.67 + 10 + 6.67 - 2 + 7.22, 1e-9);
    CHECK_EQ(extractText(tj.list), std::string("A BCA\n"));
}

TEST(composite_strings_that_end_in_half_a_code) {
    PageContent c = compositeContent("BT /FC 10 Tf 0 0 Td <002400> Tj <25> Tj <00250026> Tj ET");
    CHECK_EQ(c.glyphs, size_t(3));
    CHECK_EQ(extractText(c.list), std::string("ABC\n"));
    CHECK(anyWarning(c, "font /FC (Sample): 2 codes on this page are not in its CMap (the first is <00>); skipped"));
    // The odd byte takes no room: B follows A at once.
    CHECK_NEAR(c.list.runs[1].glyphs[0].x, 6.67, 1e-9);
}

TEST(composite_widths_come_from_w_and_dw) {
    auto font = [](const std::string& cidEntries) {
        Parts parts;
        parts.cidEntries = cidEntries;
        return compositeContent("BT /FC 10 Tf 0 0 Td <0024> Tj ET", parts).fonts.at("FC");
    };
    // No /W and no /DW: every CID is 1000 wide.
    auto bare = font("");
    CHECK_NEAR(bare->widthOf(0), 1000, 0);
    CHECK_NEAR(bare->widthOf(65535), 1000, 0);
    CHECK(bare->problems.empty());
    // /DW alone.
    CHECK_NEAR(font("/DW 600")->widthOf(1234), 600, 0);
    // Both forms mixed, a real number and a range of one.
    auto mixed = font("/DW 500 /W [1 [100 200.5 300] 10 12 400 20 20 450 30 [700]]");
    CHECK(mixed->problems.empty());
    CHECK_NEAR(mixed->widthOf(0), 500, 0);
    CHECK_NEAR(mixed->widthOf(1), 100, 0);
    CHECK_NEAR(mixed->widthOf(2), 200.5, 0);
    CHECK_NEAR(mixed->widthOf(3), 300, 0);
    CHECK_NEAR(mixed->widthOf(4), 500, 0);
    CHECK_NEAR(mixed->widthOf(10), 400, 0);
    CHECK_NEAR(mixed->widthOf(12), 400, 0);
    CHECK_NEAR(mixed->widthOf(13), 500, 0);
    CHECK_NEAR(mixed->widthOf(20), 450, 0);
    CHECK_NEAR(mixed->widthOf(21), 500, 0);
    CHECK_NEAR(mixed->widthOf(30), 700, 0);
    CHECK_NEAR(mixed->widthOf(31), 500, 0);
    // A range over every CID there is, then one CID changed.
    auto all = font("/W [0 65535 250 65535 [900]]");
    CHECK(all->problems.empty());
    CHECK_NEAR(all->widthOf(0), 250, 0);
    CHECK_NEAR(all->widthOf(65534), 250, 0);
    CHECK_NEAR(all->widthOf(65535), 900, 0);
    // CIDs beyond two bytes and below zero are passed over.
    auto beyond = font("/W [65534 [1 2 3 4] -2 [5 6 7] 70000 70010 8]");
    CHECK(beyond->problems.empty());
    CHECK_NEAR(beyond->widthOf(65534), 1, 0);
    CHECK_NEAR(beyond->widthOf(65535), 2, 0);
    CHECK_NEAR(beyond->widthOf(0), 7, 0);

    // What is wrong with a /W array is said, and what could be read counts.
    const char* const damaged[] = {
        "/DW 500 /W [1 [100 200] 5 /Name 300]",        // not a number where a CID or a width belongs
        "/DW 500 /W [1 [100 200] 5 6]",                // a range without its width
        "/DW 500 /W [1 [100 200] 5]",                  // a CID and nothing after it
        "/DW 500 /W [1 [100 200] 9 7 300]",            // a range that runs backwards
        "/DW 500 /W [1 [100 200 (x) -5 1e9]]",         // widths that are not widths
        "/DW 500 /W [1 [100 200] (text) [1 2]]",
    };
    for (const char* entries : damaged) {
        auto f = font(entries);
        CHECK_EQ(f->problems.size(), size_t(1));
        CHECK(contains(f->problems.front(), "has a /W array of widths that is damaged"));
        CHECK_NEAR(f->widthOf(1), 100, 0);
        CHECK_NEAR(f->widthOf(2), 200, 0);
        CHECK_NEAR(f->widthOf(3), 500, 0);
        CHECK_NEAR(f->widthOf(5), 500, 0);
        CHECK_NEAR(f->widthOf(9), 500, 0);
    }
    CHECK_EQ(font("/W 12")->problems.size(), size_t(1));
    // Absurd values for the default.
    CHECK_NEAR(font("/DW -3")->widthOf(1), 1000, 0);
    CHECK_NEAR(font("/DW 1e30")->widthOf(1), 1000, 0);
    CHECK_NEAR(font("/DW /Wide")->widthOf(1), 1000, 0);

    // An array that sets every width again and again is given up on, quickly.
    std::string again = "/W [";
    for (int i = 0; i < 5000; ++i) again += "0 65535 " + std::to_string(i) + " ";
    auto tired = font(again + "]");
    CHECK_EQ(tired->problems.size(), size_t(1));
}

TEST(composite_fonts_that_cannot_be_read_say_why) {
    struct Case {
        const char* encoding;
        const char* descendants;
        const char* why;
    };
    const Case cases[] = {
        {"/Encoding /UniJIS-UCS2-H", "/DescendantFonts [6 0 R]",
         "its codes are read by the CMap /UniJIS-UCS2-H, which minipdf does not have"},
        {"/Encoding 4 0 R", "/DescendantFonts [6 0 R]", "its CMap cannot be read: it has no code ranges"},
        {"", "/DescendantFonts [6 0 R]", "it has no /Encoding to read its codes by"},
        {"/Encoding 12", "/DescendantFonts [6 0 R]", "it has no /Encoding to read its codes by"},
        {"/Encoding /Identity-H", "", "it has no descendant font to take its widths from"},
        {"/Encoding /Identity-H", "/DescendantFonts []", "it has no descendant font to take its widths from"},
        {"/Encoding /Identity-H", "/DescendantFonts [99 0 R]", "it has no descendant font to take its widths from"},
        {"/Encoding /Identity-H", "/DescendantFonts 6 0 R", "it has no descendant font to take its widths from"},
    };
    for (const Case& c : cases) {
        Parts parts;
        parts.encoding = c.encoding;
        parts.descendants = c.descendants;
        PageContent page = compositeContent("BT /FC 10 Tf 0 0 Td <00240025> Tj /F1 10 Tf (ok) Tj ET", parts);
        const Font& font = *page.fonts.at("FC");
        CHECK(!font.supported);
        CHECK(!font.composite);
        CHECK_EQ(font.whyNot, std::string(c.why));
        CHECK_EQ(font.describe(), std::string("Sample, Type0, not supported yet (") + c.why + "): its text is left out");
        // The rest of the page is there, and the page is not a failure.
        CHECK(page.error.empty());
        CHECK_EQ(extractText(page.list), std::string("ok\n"));
        CHECK_EQ(page.glyphsLeftOut, size_t(4));
    }
}

TEST(composite_fonts_without_a_map_are_placed_and_say_so) {
    Parts parts;
    parts.map.clear();
    PageContent c = compositeContent("BT /FC 10 Tf 100 700 Td <002400250026> Tj ET", parts);
    CHECK(c.error.empty());
    const TextRun& run = c.list.runs[0];
    CHECK(!run.font->toUnicode);
    // The widths do not need the map: every glyph is where it belongs.
    CHECK_NEAR(run.glyphs[1].x, 106.67, 1e-9);
    CHECK_NEAR(run.glyphs[2].x, 113.34, 1e-9);
    for (const Glyph& g : run.glyphs) CHECK_EQ(g.unicode, char32_t(0));
    CHECK_EQ(c.glyphsWithoutShape, size_t(3));
    // The text is three characters nobody can name, not the codes read as letters.
    CHECK_EQ(extractText(c.list), utf8(U"\uFFFD\uFFFD\uFFFD\n"));
    CHECK_EQ(c.warnings.size(), size_t(1));
    CHECK_EQ(c.warnings[0], std::string("font /FC (Sample) ") + kMissing +
                                ": they are placed but shown as boxes, and their text cannot be read");
    CHECK_EQ(c.fontTrouble, c.warnings[0]);
    CHECK(contains(run.font->describe(), "Identity-H, no /ToUnicode map, widths from the file"));

    // Three boxes are drawn where the letters would be.
    const Pixmap page = drawn(compositePdf("BT /FC 40 Tf 20 700 Td <002400250026> Tj ET", parts), 1);
    const InkBox box = inkBox(page);
    CHECK(box.pixels > 200);
    CHECK(box.x0 >= 20 && box.x0 < 30);
    CHECK(box.x1 > 20 + 70 && box.x1 <= 20 + 84);
}

TEST(composite_fonts_with_a_broken_map_say_so) {
    const std::string content = "BT /FC 10 Tf 100 700 Td <002400250064> Tj ET";
    const Parts sound;

    // Cut off inside a list: what came before the cut still counts.
    Parts cut;
    cut.map = sound.map.substr(0, sound.map.find("<0064>") + 3);
    PageContent c = compositeContent(content, cut);
    CHECK(c.error.empty());
    CHECK_EQ(extractText(c.list), utf8(U"AB\uFFFD\n"));
    CHECK(anyWarning(c, "font /FC (Sample) has a damaged /ToUnicode map (it stops before its end): the characters it "
                        "does not give are placed but shown as boxes, and their text cannot be read"));
    CHECK(anyWarning(c, "font /FC (Sample): 1 character on this page is not in its /ToUnicode map"));
    CHECK(contains(c.fontTrouble, "has a damaged /ToUnicode map"));
    CHECK_NEAR(c.list.runs[0].glyphs[2].x, 113.34, 1e-9);

    // Entries that cannot be read, in a map that is otherwise whole.
    Parts odd;
    odd.map = "begincmap 3 beginbfchar <0024> <0041> <0025> 12 <0064> (\\000a) endbfchar "
              "1 beginbfrange <0030> <002F> <0041> endbfrange endcmap";
    c = compositeContent(content, odd);
    CHECK_EQ(extractText(c.list), utf8(U"A\uFFFDa\n"));
    CHECK(anyWarning(c, "has a damaged /ToUnicode map (2 of its entries cannot be read)"));

    // Nothing in it, noise, an object that is not a stream, one that is not there.
    struct Case {
        std::string map, object, why;
    };
    const Case cases[] = {
        {"begincmap endcmap", "", "there is nothing in it"},
        {" ", "", "there is nothing in it"},
        {noise(400, 7), "", "there is nothing in it"},
        {"begincmap 1 beginbfchar <0024>", "", "it stops before its end"},
        {"", "/Identity-H", "it is not a stream"},
        {"", "<< /Length 12 >>", "it is not a stream"},
    };
    for (const Case& k : cases) {
        Parts parts;
        parts.map = k.map;
        parts.mapObject = k.object;
        c = compositeContent(content, parts);
        CHECK(c.error.empty());
        CHECK_EQ(c.glyphs, size_t(3));
        CHECK_EQ(extractText(c.list), utf8(U"\uFFFD\uFFFD\uFFFD\n"));
        CHECK_EQ(c.warnings.size(), size_t(1));
        CHECK_EQ(c.warnings[0], "font /FC (Sample) has a /ToUnicode map that cannot be read (" + k.why +
                                    "): its characters are placed but shown as boxes, and their text cannot be read");
        CHECK(contains(c.fonts.at("FC")->describe(), "Identity-H, /ToUnicode map unreadable, widths from the file"));
    }

    // A compressed map reads like a plain one; overwritten, it is said to be damaged.
    Parts packed;
    packed.flateMap = true;
    const std::string good = compositePdf(content, packed);
    CHECK_EQ(extractText(interpretPage(*Document::fromBytes(good), 0).list), std::string("ABa\n"));
    c = interpretPage(*Document::fromBytes(pdfwriter::corruptStream(good, 8)), 0);
    CHECK(c.error.empty());
    CHECK_EQ(c.glyphs, size_t(3));
    CHECK(anyWarning(c, "font /FC (Sample) has a"));
    CHECK(anyWarning(c, "/ToUnicode map"));
    CHECK(anyWarning(c, "its compressed data"));

    // A filter minipdf cannot undo.
    std::string unknown = compositePdf(content);
    const size_t at = unknown.find("8 0 obj\n<< /Length");
    CHECK(at != std::string::npos);
    unknown.insert(at + 11, "/Filter /JBIG2Decode ");
    c = interpretPage(*Document::fromBytes(unknown), 0);
    CHECK(c.error.empty());
    CHECK_EQ(c.glyphs, size_t(3));
    CHECK(anyWarning(c, "has a /ToUnicode map that cannot be read ("));
    CHECK(anyWarning(c, "JBIG2Decode"));
}

TEST(simple_fonts_with_a_broken_map_say_so) {
    // The glyph names still give the text, so nothing is lost on the page.
    PageContent c = contentOf("BT /FM 10 Tf 0 0 Td (AB) Tj ET",
                              "/FM << /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding "
                              "/ToUnicode /Nothing >> ");
    CHECK_EQ(extractText(c.list), std::string("AB\n"));
    CHECK_EQ(c.warnings.size(), size_t(1));
    CHECK_EQ(c.warnings[0], std::string("font /FM (Helvetica) has a damaged /ToUnicode map (it is not a stream): where the "
                                        "map does not give the text, it is taken from the names of the glyphs"));
    CHECK(c.fontTrouble.empty());
}

TEST(to_unicode_maps_say_what_is_wrong_with_them) {
    const std::string head = "/CIDInit /ProcSet findresource begin 12 dict begin begincmap /CMapType 2 def\n"
                             "1 begincodespacerange <0000> <FFFF> endcodespacerange\n";
    const std::string tail = "endcmap CMapName currentdict /CMap defineresource pop end end";
    CHECK(parseToUnicode(head + "1 beginbfchar <0001> <0041> endbfchar 1 beginbfrange <0002> <0003> <0042> endbfrange " + tail)
              .problem.empty());
    // Lists without the wrapping, as some programs write them.
    CHECK(parseToUnicode("1 beginbfchar <0001> <0041> endbfchar").problem.empty());
    CHECK(parseToUnicode("").problem.empty());

    // Cut off: inside a list, between a code and its text, inside a range, and after the lists.
    const char* const cut[] = {
        "1 beginbfchar <0001> <0041>",
        "1 beginbfchar <0001>",
        "1 beginbfchar <0001> <0041> <00",
        "1 beginbfrange <0001> <0002>",
        "1 beginbfrange <0001> <0002> [<0041>",
        "1 beginbfchar <0001> <0041> endbfchar",
    };
    for (const char* body : cut) {
        const ToUnicode map = parseToUnicode(head + body);
        CHECK_EQ(map.problem, std::string("it stops before its end"));
    }
    CHECK(parseToUnicode(head + "1 beginbfchar <0001> <0041>").find(1, 2) != nullptr);
    // A list that runs into the next keyword.
    CHECK_EQ(parseToUnicode(head + "1 beginbfchar <0001> <0041> beginbfrange endbfrange " + tail).problem,
             std::string("it stops before its end"));

    // Entries that cannot be read are counted.
    CHECK_EQ(parseToUnicode(head + "2 beginbfchar <0001> 5 <0002> <0041> endbfchar " + tail).problem,
             std::string("one of its entries cannot be read"));
    CHECK_EQ(parseToUnicode(head + "1 beginbfchar <0102030405> <0041> endbfchar 3 beginbfrange <0005> <0004> <0041> "
                                   "<0010> <0012> [<0041> <0042>] <0000> <FFFFFFFF> <0041> endbfrange " + tail)
                 .problem,
             std::string("4 of its entries cannot be read"));
    CHECK_EQ(parseToUnicode(head + "1 beginbfchar <0001> /nosuchglyph").problem,
             std::string("it stops before its end, and one of its entries cannot be read"));

    // A range that counts out of Unicode gives the replacement character.
    const ToUnicode over = parseToUnicode("1 beginbfrange <0001> <0003> <D7FF> endbfrange");
    CHECK(*over.find(1, 2) == U"\uD7FF" && *over.find(2, 2) == U"\uFFFD" && *over.find(3, 2) == U"\uFFFD");
}

TEST(composite_text_is_drawn_like_the_same_text_in_a_simple_font) {
    // The same word with the same widths: the picture must be the same,
    // pixel for pixel, whichever kind of font the file used.
    Parts parts;
    parts.descriptor = "/Flags 32";
    parts.cidEntries = "/DW 556 /W [1 [722] 3 4 222 6 [278]]";   // H e l l o ,
    parts.map = "begincmap 6 beginbfchar <0001> <0048> <0002> <0065> <0003> <006C> <0004> <006C> <0005> <006F> "
                "<0006> <002C> endbfchar endcmap";
    const Pixmap composite = drawn(compositePdf("BT /FC 36 Tf 20 700 Td <000100020003000400050006> Tj ET", parts), 2);
    const Pixmap simple = drawn(onePagePdf("BT /F1 36 Tf 20 700 Td (Hello,) Tj ET"), 2);
    CHECK(inkBox(simple).pixels > 1000);
    CHECK_EQ(composite.w, simple.w);
    CHECK_EQ(composite.h, simple.h);
    long different = 0;
    for (int y = 0; y < simple.h; ++y) {
        for (int x = 0; x < simple.w; ++x) different += composite.at(x, y) != simple.at(x, y) ? 1 : 0;
    }
    CHECK_EQ(different, 0L);
}

TEST(composite_ligatures_are_drawn_as_one_shape_and_read_as_letters) {
    Parts parts;
    parts.cidEntries = "/DW 500";
    parts.map = "begincmap 4 beginbfchar <0001> <00660069> <0002> <0066006C> <0003> <006600660069> <0004> <D834DD1E> "
                "endbfchar endcmap";
    PageContent c = compositeContent("BT /FC 10 Tf 0 0 Td <0001000200030004> Tj ET", parts);
    const TextRun& run = c.list.runs[0];
    CHECK_EQ(run.glyphs[0].unicode, char32_t(0xFB01));
    CHECK_EQ(run.glyphs[1].unicode, char32_t(0xFB02));
    CHECK_EQ(run.glyphs[2].unicode, U'f');             // no shape for ffi: its first letter
    CHECK_EQ(run.glyphs[3].unicode, char32_t(0x1D11E));
    CHECK_EQ(extractText(c.list), utf8(U"fiflffi\U0001D11E\n"));
    CHECK(c.warnings.empty());
}

TEST(viewer_marks_a_page_whose_font_cannot_name_its_characters) {
    Parts parts;
    parts.map.clear();
    TempFile file("composite_nomap.pdf", compositePdf("BT /FC 20 Tf 100 700 Td <002400250026> Tj ET", parts));
    Viewer v;
    std::string error;
    CHECK(v.open(file.path, &error));
    v.setViewport(400, 500);
    const Pixmap& frame = v.frame();
    CHECK_EQ(frame.at(0, 499), 0xFF9A2A2Au);     // the strip
    CHECK(inkBox(v.pageImage()).pixels > 20);    // and the boxes
    // The page is not damaged: the file is as its writer made it.
    CHECK_EQ(v.title(), std::string("composite_nomap.pdf - page 1 of 1 - minipdf"));

    // Script mode: the page is given out, with the warning in the dump.
    ScriptResult r = script("open " + file.path + "; dump; text; glyphs");
    CHECK(r.ok);
    CHECK(contains(r.out, std::string("  warnings   font /FC (Sample) ") + kMissing));
    CHECK(contains(r.out, "  not drawn  3 glyphs with no shape in the built-in font (shown as boxes)"));
    CHECK(contains(r.out, "   113.340   700.000   13.340   20.00  /FC     37  \"\xEF\xBF\xBD\"\n"));

    // With its map the same page has no strip, and two-byte codes in the list of glyphs.
    TempFile good("composite_map.pdf", compositePdf("BT /FC 20 Tf 100 700 Td <00240025FFFF> Tj ET"));
    Viewer sound;
    CHECK(sound.open(good.path, &error));
    sound.setViewport(400, 500);
    CHECK(sound.frame().at(0, 499) != 0xFF9A2A2Au);
    r = script("open " + good.path + "; dump; glyphs");
    CHECK(r.ok);
    CHECK(contains(r.out, "  warnings   none\n"));
    CHECK(contains(r.out, "   113.340   700.000   13.340   20.00  /FC     37  \"B\"\n"));
    CHECK(contains(r.out, "   126.680   700.000    2.460   20.00  /FC   65535  \"\xE2\x98\x83\"\n"));
}

namespace {

// A CMap as files have it: one-byte codes <00> to <80>, of which <20> to
// <7E> are CIDs 1 to 95, and two-byte codes <8140> to <9FFC>, of which the
// first 63 are CIDs 200 and up.
const char* const kMixed =
    "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
    "/CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> def\n"
    "/CMapName /Mixed-H def /CMapType 1 def /WMode 0 def\n"
    "2 begincodespacerange <00> <80> <8140> <9FFC> endcodespacerange\n"
    "2 begincidrange <20> <7E> 1 <8140> <817E> 200 endcidrange\n"
    "endcmap CMapName currentdict /CMap defineresource pop end end\n";

// A is 500 wide, B 600, the two-byte codes 1000; the text of each.
Parts mixedParts() {
    Parts parts;
    parts.cmap = kMixed;
    parts.cidEntries = "/DW 1000 /W [1 [250] 34 [500 600] 36 94 400]";
    parts.map = "begincmap 2 begincodespacerange <00> <80> <8140> <9FFC> endcodespacerange\n"
                "1 beginbfrange <20> <7E> <0020> endbfrange 2 beginbfchar <8140> <03B1> <8141> <03B2> endbfchar endcmap";
    return parts;
}

// The bytes that hexadecimal digits stand for; spaces are there to be read by.
std::string bytesOf(const char* hex) {
    std::string out;
    int have = 0, value = 0;
    for (const char* p = hex; *p; ++p) {
        if (*p == ' ') continue;
        value = value * 16 + (*p <= '9' ? *p - '0' : (*p | 0x20) - 'a' + 10);
        if (++have == 2) {
            out += static_cast<char>(value);
            have = value = 0;
        }
    }
    return out;
}

CMap cmapOf(const std::string& text) {
    CMap cmap;
    cmap.add(parseCMap(text));
    return cmap;
}

// How a CMap cuts a string: each code as its bytes in hexadecimal, a '!'
// after one that is not valid, and the CID after a valid one.
std::string cut(const CMap& cmap, const std::string& bytes) {
    std::string out;
    for (size_t at = 0; at < bytes.size();) {
        const CMap::Code code = cmap.read(bytes, at);
        char buf[16];
        std::snprintf(buf, sizeof buf, code.bytes == 1 ? "%02X" : code.bytes == 2 ? "%04X" : code.bytes == 3 ? "%06X" : "%08X",
                      static_cast<unsigned>(code.code));
        out += (out.empty() ? "" : " ") + std::string(buf);
        uint32_t cid = 0;
        if (!code.valid) out += "!";
        else if (cmap.cidOf(code.code, code.bytes, cid)) out += "=" + std::to_string(cid);
        else out += "?";
        if (code.bytes < 1) break;
        at += static_cast<size_t>(code.bytes);
    }
    return out;
}

}  // namespace

TEST(cmaps_are_read) {
    CMapSource source = parseCMap(std::string(kMixed));
    CHECK(source.problem.empty());
    CHECK_EQ(source.name, std::string("Mixed-H"));
    CHECK_EQ(source.wmode, 0);
    CHECK(source.useCMap.empty());
    CHECK_EQ(source.spaces.size(), size_t(2));
    CHECK_EQ(source.spaces[1].bytes, 2);
    CHECK_EQ(source.spaces[1].lo, 0x8140u);
    CHECK_EQ(source.spaces[1].hi, 0x9FFCu);
    CHECK_EQ(source.cids.size(), size_t(2));
    CHECK_EQ(source.cids[0].bytes, 1);
    CHECK_EQ(source.cids[1].cid, 200u);

    source = parseCMap("/Base-H usecmap /WMode 1 def 1 begincidchar <41> 7 endcidchar 2 beginnotdefrange <00> <1F> 1 <80> <80> 2 "
                       "endnotdefrange 1 beginnotdefchar <7F> 3 endnotdefchar");
    CHECK(source.problem.empty());
    CHECK_EQ(source.useCMap, std::string("Base-H"));
    CHECK_EQ(source.wmode, 1);
    CHECK_EQ(source.cids.size(), size_t(1));
    CHECK_EQ(source.notdefs.size(), size_t(3));
    CHECK_EQ(parseCMap("").wmode, -1);

    // What is wrong with one: cut off, and entries that make no sense.
    CHECK_EQ(parseCMap("begincmap 1 begincodespacerange <00> <80> endcodespacerange 1 begincidrange <20> <7E>").problem,
             std::string("it stops before its end"));
    CHECK_EQ(parseCMap("begincmap 1 begincodespacerange <00> <80> endcodespacerange").problem,
             std::string("it stops before its end"));
    CHECK_EQ(parseCMap("1 begincodespacerange <00> <8000> <0102030405> <0102030406> <50> <40> endcodespacerange").problem,
             std::string("3 of its entries cannot be read"));
    source = parseCMap("3 begincidrange <20> <7E> 70000 <20> <7E> /One <20> <7E> -1 <30> <39> 5 endcidrange");
    CHECK_EQ(source.problem, std::string("3 of its entries cannot be read"));
    CHECK_EQ(source.cids.size(), size_t(1));
}

TEST(cmaps_cut_strings_into_codes_of_different_lengths) {
    const CMap mixed = cmapOf(kMixed);
    CHECK(mixed.readsAnything());
    CHECK(!mixed.vertical);
    CHECK_EQ(mixed.codeLengths(), std::string("1 or 2"));
    // A <8140> B <8141>: the lengths change from code to code.
    CHECK_EQ(cut(mixed, bytesOf("41814042 8141")), std::string("41=34 8140=200 42=35 8141=201"));
    // A code in a range that the CMap gives no CID.
    CHECK_EQ(cut(mixed, bytesOf("4105 8190")), std::string("41=34 05? 8190?"));
    // Bytes in no range. <FF> starts no code: the shortest range says to
    // pass over one byte. <8120> starts like a two-byte code and is none:
    // two bytes go, and the <20> is not taken for a space. A string that
    // ends inside a code loses what is left.
    CHECK_EQ(cut(mixed, bytesOf("41FF42")), std::string("41=34 FF! 42=35"));
    CHECK_EQ(cut(mixed, bytesOf("41812042")), std::string("41=34 8120! 42=35"));
    CHECK_EQ(cut(mixed, bytesOf("4181")), std::string("41=34 81!"));
    CHECK_EQ(cut(mixed, bytesOf("FFFFFF")), std::string("FF! FF! FF!"));

    // One, two, three and four bytes, the ranges by each byte and not by number.
    const CMap long4 = cmapOf("4 begincodespacerange <00> <7F> <A1A1> <FEFE> <8FA1A1> <8FFEFE> <8EA1A1A1> <8EA2FEFE> "
                              "endcodespacerange 4 begincidrange <00> <7F> 0 <A1A1> <A1FE> 1000 <8FA1A1> <8FA1FE> 2000 "
                              "<8EA1A1A1> <8EA1A1FE> 3000 endcidrange");
    CHECK_EQ(long4.codeLengths(), std::string("1 or 2 or 3 or 4"));
    CHECK_EQ(cut(long4, bytesOf("41 A1A2 8FA1A3 8EA1A1A4 42")), std::string("41=65 A1A2=1001 8FA1A3=2002 8EA1A1A4=3003 42=66"));
    // <A1FF>: 0xA1FF lies between 0xA1A1 and 0xFEFE as a number, but its
    // second byte is outside A1 to FE, so it is no code.
    CHECK_EQ(cut(long4, bytesOf("A1FF41")), std::string("A1FF! 41=65"));
    // The range that fits furthest decides how much to pass over: <8EA1> fits
    // two bytes of the four-byte range, so four bytes go.
    CHECK_EQ(cut(long4, bytesOf("8EA10041 42")), std::string("8EA10041! 42=66"));
    CHECK_EQ(cut(long4, bytesOf("8F0041")), std::string("8F0041!"));
    CHECK_EQ(cut(long4, bytesOf("80 41")), std::string("80! 41=65"));

    // No code ranges at all: nothing is a code, a byte at a time.
    const CMap none = cmapOf("1 begincidrange <20> <7E> 1 endcidrange");
    CHECK(!none.readsAnything());
    CHECK_EQ(cut(none, "AB"), std::string("41! 42!"));

    // Identity: two bytes, the code is the CID.
    CHECK_EQ(cut(*CMap::identity(false), bytesOf("0041FFFF00")), std::string("0041=65 FFFF=65535 00!"));
    CHECK(CMap::identity(true)->vertical && !CMap::identity(false)->vertical);
}

TEST(cmaps_give_each_code_its_cid) {
    // Later entries win where they overlap earlier ones, and what sticks
    // out on either side keeps counting as before.
    const CMap cmap = cmapOf("1 begincodespacerange <00> <FF> endcodespacerange\n"
                             "3 begincidrange <10> <4F> 100 <20> <2F> 500 <28> <28> 900 endcidrange\n"
                             "1 begincidchar <4F> 7 endcidchar\n"
                             "2 beginnotdefrange <00> <0F> 1 <10> <1F> 2 endnotdefrange");
    auto cid = [&](uint32_t code) {
        uint32_t out = 0;
        return cmap.cidOf(code, 1, out) ? static_cast<int>(out) : -1;
    };
    CHECK_EQ(cid(0x10), 100);
    CHECK_EQ(cid(0x1F), 115);
    CHECK_EQ(cid(0x20), 500);
    CHECK_EQ(cid(0x27), 507);
    CHECK_EQ(cid(0x28), 900);
    CHECK_EQ(cid(0x29), 509);
    CHECK_EQ(cid(0x2F), 515);
    CHECK_EQ(cid(0x30), 132);
    CHECK_EQ(cid(0x4E), 162);
    CHECK_EQ(cid(0x4F), 7);
    // A notdef range gives every code in it the same CID, where there is
    // no other; a code with neither has none.
    CHECK_EQ(cid(0x00), 1);
    CHECK_EQ(cid(0x0F), 1);
    CHECK_EQ(cid(0x50), -1);
    uint32_t out = 0;
    CHECK(!cmap.cidOf(0x10, 2, out));   // the same number as a two-byte code is another code
}

TEST(composite_fonts_read_the_cmap_in_the_file) {
    // A, alpha, B, a space, beta: one byte, two, one, one, two.
    PageContent c = compositeContent("BT /FC 10 Tf 100 700 Td <41 8140 42 20 8141> Tj ET", mixedParts());
    CHECK(c.error.empty());
    CHECK(c.warnings.empty());
    const TextRun& run = c.list.runs[0];
    CHECK_EQ(run.glyphs.size(), size_t(5));
    CHECK_EQ(run.glyphs[1].code, 0x8140u);
    CHECK_EQ(int(run.glyphs[1].codeBytes), 2);
    CHECK_EQ(int(run.glyphs[2].codeBytes), 1);
    CHECK_NEAR(run.glyphs[1].x, 105, 1e-9);     // after A, CID 34
    CHECK_NEAR(run.glyphs[2].x, 115, 1e-9);     // after CID 200, the default width
    CHECK_NEAR(run.glyphs[3].x, 121, 1e-9);     // after B, CID 35
    CHECK_NEAR(run.glyphs[4].x, 123.5, 1e-9);   // after the space, CID 1
    CHECK_EQ(extractText(c.list), utf8(U"A\u03B1B \u03B2\n"));
    const Font& font = *run.font;
    CHECK(font.composite && !font.vertical);
    CHECK_EQ(font.describe(), std::string("Sample, Type0 (CIDFontType2), the CMap /Mixed-H in the file (codes of 1 or 2 "
                                          "bytes), text from its /ToUnicode map, widths from the file, not embedded, drawn "
                                          "with built-in sans"));

    // Word spacing is for the one-byte code <20>, here as in a simple font;
    // a two-byte code is passed by, whatever its number.
    PageContent spaced = compositeContent("BT /FC 10 Tf 0 0 Td 5 Tw <41 20 8140 20 42> Tj ET", mixedParts());
    const TextRun& s = spaced.list.runs[0];
    CHECK_NEAR(s.glyphs[1].spacing, 500, 1e-6);
    CHECK_NEAR(s.glyphs[2].spacing, 0, 1e-6);
    CHECK_NEAR(s.glyphs[2].x, 5 + 2.5 + 5, 1e-9);
    CHECK_NEAR(s.glyphs[4].x, 5 + 7.5 + 10 + 7.5, 1e-9);

    // <41> and <0041> are two codes where both lengths are codes, and the
    // map keeps their text apart.
    Parts both;
    both.cmap = "1 begincmap 2 begincodespacerange <20> <7E> <0000> <1FFF> endcodespacerange "
                "2 begincidrange <20> <7E> 1 <0000> <1FFF> 1000 endcidrange endcmap";
    both.cidEntries = "/DW 500";
    both.map = "begincmap 2 beginbfchar <41> <0041> <0041> <03A9> endbfchar endcmap";
    PageContent two = compositeContent("BT /FC 10 Tf 0 0 Td <41 0041 41> Tj ET", both);
    CHECK_EQ(extractText(two.list), utf8(U"A\u03A9" "A\n"));
    CHECK(two.warnings.empty());

    // A compressed CMap reads like a plain one.
    Parts packed = mixedParts();
    packed.flateCMap = true;
    CHECK_EQ(extractText(compositeContent("BT /FC 10 Tf 0 0 Td <41 8140 42> Tj ET", packed).list), utf8(U"A\u03B1B\n"));
}

TEST(composite_codes_outside_the_cmap_are_skipped) {
    const char* const clean = "BT /FC 10 Tf 100 700 Td <41 8140 42 8141 41> Tj ET";
    // The same string with bytes in no code range, a two-byte start with a
    // wrong second byte, a code without a CID, and half a code at the end.
    const char* const spoiled = "BT /FC 10 Tf 100 700 Td <41 FF 8140 8120 42 05 8141 41 81> Tj ET";
    PageContent good = compositeContent(clean, mixedParts());
    PageContent bad = compositeContent(spoiled, mixedParts());
    CHECK(bad.error.empty());
    // Every glyph of the sound string is there, where it was: nothing after
    // a skipped code is thrown off by it.
    CHECK_EQ(bad.glyphs, good.glyphs);
    CHECK_EQ(extractText(bad.list), extractText(good.list));
    CHECK_EQ(extractText(bad.list), utf8(U"A\u03B1B\u03B2" "A\n"));
    for (size_t i = 0; i < good.list.runs[0].glyphs.size(); ++i) {
        CHECK_NEAR(bad.list.runs[0].glyphs[i].x, good.list.runs[0].glyphs[i].x, 1e-9);
        CHECK_EQ(bad.list.runs[0].glyphs[i].code, good.list.runs[0].glyphs[i].code);
    }
    CHECK_EQ(bad.warnings.size(), size_t(1));
    CHECK_EQ(bad.warnings[0], std::string("font /FC (Sample): 4 codes on this page are not in its CMap (the first is <FF>); "
                                          "skipped"));
    CHECK_EQ(bad.fontTrouble, bad.warnings[0]);
    CHECK(good.warnings.empty());

    // A string of nothing but such bytes shows nothing and is not a failure.
    PageContent nothing = compositeContent("BT /FC 10 Tf 0 0 Td <FFFE8120> Tj /F1 10 Tf (ok) Tj ET", mixedParts());
    CHECK(nothing.error.empty());
    CHECK_EQ(extractText(nothing.list), std::string("ok\n"));
    CHECK(anyWarning(nothing, "3 codes on this page are not in its CMap (the first is <FF>); skipped"));

    // A page with nothing else on it is not passed off as a blank one.
    PageContent only = compositeContent("BT /FC 10 Tf 0 0 Td <FFFE8120> Tj ET", mixedParts());
    CHECK(only.list.runs.empty());
    CHECK_EQ(only.error, std::string("nothing in its content could be read (font /FC (Sample): 3 codes on this page are "
                                     "not in its CMap (the first is <FF>); skipped)"));
}

TEST(cmaps_build_on_other_cmaps) {
    const std::string content = "BT /FC 10 Tf 100 700 Td <41 8140 42> Tj ET";
    // The one-byte codes are in a second CMap, which the font's CMap names.
    const std::string base = "begincmap /CMapName /Base-H def 1 begincodespacerange <00> <80> endcodespacerange "
                             "1 begincidrange <20> <7E> 1 endcidrange endcmap";
    const std::string derived = "begincmap /Base-H usecmap /CMapName /Derived-H def 1 begincodespacerange <8140> <9FFC> "
                                "endcodespacerange 1 begincidrange <8140> <817E> 200 endcidrange endcmap";
    Parts parts = mixedParts();
    parts.cmap = derived;
    parts.cmapEntries = "/UseCMap 10 0 R";
    parts.baseCMap = base;
    PageContent c = compositeContent(content, parts);
    CHECK(c.warnings.empty());
    CHECK_EQ(extractText(c.list), utf8(U"A\u03B1B\n"));
    CHECK_NEAR(c.list.runs[0].glyphs[2].x, 115, 1e-9);
    CHECK(contains(c.fonts.at("FC")->describe(), "the CMap /Derived-H in the file (codes of 1 or 2 bytes)"));

    // What the CMap says itself wins over what it builds on: B moves to
    // CID 34, which is 500 wide where B's own CID is 600.
    parts.cmap = derived + " begincmap 1 begincidchar <42> 34 endcidchar endcmap";
    c = compositeContent("BT /FC 10 Tf 100 700 Td <42 42 41> Tj ET", parts);
    CHECK_NEAR(c.list.runs[0].glyphs[1].x, 105, 1e-9);
    CHECK_NEAR(c.list.runs[0].glyphs[2].x, 110, 1e-9);

    // On Identity-H, named in the stream's dictionary or only in the CMap.
    for (const char* entries : {"/UseCMap /Identity-H", ""}) {
        Parts moved;
        moved.cmap = "begincmap /Identity-H usecmap /CMapName /Moved-H def 1 begincidchar <0024> 100 endcidchar endcmap";
        moved.cmapEntries = entries;
        c = compositeContent("BT /FC 10 Tf 100 700 Td <002400250024> Tj ET", moved);
        CHECK(c.warnings.empty());
        CHECK_EQ(c.glyphs, size_t(3));
        CHECK_NEAR(c.list.runs[0].glyphs[1].x, 105, 1e-9);      // CID 100 is 500 wide, where CID 36 is 667
        CHECK_NEAR(c.list.runs[0].glyphs[2].x, 111.67, 1e-9);
        CHECK_EQ(extractText(c.list), std::string("ABA\n"));    // the text goes by the code, which has not changed
    }

    // On a CMap minipdf does not have: what the font's own CMap covers is
    // read, the rest is skipped, and the warning says why.
    Parts unknown = mixedParts();
    unknown.cmap = "begincmap /90ms-RKSJ-H usecmap 1 begincodespacerange <8140> <9FFC> endcodespacerange "
                   "1 begincidrange <8140> <817E> 200 endcidrange endcmap";
    // With only two-byte ranges left, the two bytes after the alpha are
    // passed over as one code that is none.
    c = compositeContent("BT /FC 10 Tf 100 700 Td <8140 41 42 8141> Tj ET", unknown);
    CHECK(c.error.empty());
    CHECK_EQ(extractText(c.list), utf8(U"\u03B1\u03B2\n"));
    CHECK(anyWarning(c, "font /FC (Sample) has a damaged CMap (it builds on the CMap /90ms-RKSJ-H, which minipdf does not "
                        "have): codes that it no longer covers are skipped"));
    CHECK(anyWarning(c, "1 code on this page is not in its CMap (the first is <4142>); skipped"));

    // CMaps that build on each other in a circle come to an end.
    Parts circle = mixedParts();
    circle.cmapEntries = "/UseCMap 10 0 R";
    circle.baseCMap = base;
    circle.baseEntries = "/UseCMap 9 0 R";
    c = compositeContent(content, circle);
    CHECK(c.error.empty());
    CHECK_EQ(extractText(c.list), utf8(U"A\u03B1B\n"));
    CHECK(anyWarning(c, "it builds on other CMaps more than 8 deep"));
}

TEST(damaged_cmaps_say_so) {
    const std::string content = "BT /FC 10 Tf 100 700 Td <41 8140 42> Tj /F1 10 Tf ( ok) Tj ET";
    // Cut off after the code ranges and the first range of CIDs: the
    // two-byte codes have lost their CIDs, the rest reads as before.
    Parts cut = mixedParts();
    cut.cmap = std::string(kMixed).substr(0, std::string(kMixed).find("<8140> <817E> 200"));
    PageContent c = compositeContent(content, cut);
    CHECK(c.error.empty());
    CHECK_EQ(extractText(c.list), std::string("AB ok\n"));
    CHECK_NEAR(c.list.runs[0].glyphs[1].x, 105, 1e-9);   // B straight after A
    CHECK_EQ(c.warnings.size(), size_t(2));
    CHECK_EQ(c.warnings[0], std::string("font /FC (Sample) has a damaged CMap (it stops before its end): codes that it no "
                                        "longer covers are skipped"));
    CHECK_EQ(c.warnings[1], std::string("font /FC (Sample): 1 code on this page is not in its CMap (the first is <8140>); "
                                        "skipped"));
    CHECK_EQ(c.fontTrouble, c.warnings[0]);

    // Nothing that can be read: the font's text is left out, the rest of
    // the page is there, and the page is not a failure.
    struct Case {
        std::string cmap, why;
    };
    const Case cases[] = {
        {"begincmap endcmap", "it has no code ranges"},
        {noise(300, 3), "it has no code ranges"},
        {std::string(kMixed).substr(0, 150), "it stops before its end"},
        {"1 begincodespacerange <00> <8000> endcodespacerange", "one of its entries cannot be read"},
    };
    for (const Case& k : cases) {
        Parts parts = mixedParts();
        parts.cmap = k.cmap;
        c = compositeContent(content, parts);
        CHECK(c.error.empty());
        CHECK_EQ(extractText(c.list), std::string("ok\n"));
        CHECK_EQ(c.glyphsLeftOut, size_t(4));
        const Font& font = *c.fonts.at("FC");
        CHECK(!font.supported);
        CHECK_EQ(font.whyNot, "its CMap cannot be read: " + k.why);
        CHECK_EQ(c.warnings.size(), size_t(1));
        CHECK_EQ(c.warnings[0], "font /FC (Sample) has a CMap that cannot be read (" + k.why + "): its text is left out");
        CHECK_EQ(c.fontTrouble, c.warnings[0]);
    }

    // Compressed and overwritten.
    Parts packed = mixedParts();
    packed.flateCMap = true;
    c = interpretPage(*Document::fromBytes(pdfwriter::corruptStream(compositePdf(content, packed), 9)), 0);
    CHECK(c.error.empty());
    CHECK(anyWarning(c, "font /FC (Sample) has a"));
    CHECK(anyWarning(c, "its compressed data"));
    CHECK(contains(extractText(c.list), "ok"));
}

TEST(vertical_writing_runs_down_the_page) {
    // CIDs 36 to 38 are 667, 667 and 722 wide; the rest 750.
    Parts parts;
    parts.encoding = "/Encoding /Identity-V";
    PageContent c = compositeContent("BT /FC 10 Tf 100 700 Td <002400260064> Tj ET", parts);
    CHECK(c.error.empty());
    CHECK(c.warnings.empty());
    const TextRun& run = c.list.runs[0];
    CHECK(run.vertical);
    CHECK(run.font->vertical);
    CHECK(contains(run.font->describe(), "Identity-V, written top to bottom, text from its /ToUnicode map"));
    // Each glyph hangs from the text position by the middle of its top,
    // 880 above its baseline, and the next one starts 1000 further down.
    CHECK_NEAR(run.glyphs[0].x, 100 - 3.335, 1e-9);
    CHECK_NEAR(run.glyphs[0].y, 700 - 8.8, 1e-9);
    CHECK_NEAR(run.glyphs[1].x, 100 - 3.61, 1e-9);
    CHECK_NEAR(run.glyphs[1].y, 690 - 8.8, 1e-9);
    CHECK_NEAR(run.glyphs[2].x, 100 - 2.5, 1e-9);     // CID 100 is 500 wide
    CHECK_NEAR(run.glyphs[2].y, 680 - 8.8, 1e-9);
    CHECK_NEAR(run.glyphs[0].advance, -1000, 0);
    CHECK_NEAR(run.glyphs[0].vx, 333.5, 1e-4);
    CHECK_NEAR(run.glyphs[0].vy, 880, 0);
    CHECK_NEAR(run.glyphs[0].width, 667, 0);          // the room its shape is drawn in
    CHECK_EQ(extractText(c.list), std::string("ACa\n"));

    // /DW2 for every glyph, /W2 in both its forms for some.
    parts.cidEntries += " /DW2 [800 -1200] /W2 [36 [-500 100 700] 100 101 -2000 0 900]";
    c = compositeContent("BT /FC 10 Tf 100 700 Td <0024002600640025> Tj ET", parts);
    CHECK(c.warnings.empty());
    const TextRun& placed = c.list.runs[0];
    CHECK_NEAR(placed.glyphs[0].x, 100 - 1, 1e-9);            // /W2: hung from (100, 700) of its own
    CHECK_NEAR(placed.glyphs[0].y, 700 - 7, 1e-9);
    CHECK_NEAR(placed.glyphs[1].x, 100 - 3.61, 1e-9);         // /DW2: the middle, 800 up
    CHECK_NEAR(placed.glyphs[1].y, 700 - 5 - 8, 1e-9);
    CHECK_NEAR(placed.glyphs[2].x, 100, 1e-9);                // the range of /W2
    CHECK_NEAR(placed.glyphs[2].y, 700 - 5 - 12 - 9, 1e-9);
    CHECK_NEAR(placed.glyphs[3].y, 700 - 5 - 12 - 20 - 8, 1e-9);

    // The text state. Tc is added to the advance, so a positive one draws
    // the glyphs together; Tw has no code to act on; Tz narrows the glyph
    // and what lies across, and leaves the way down alone; Ts raises; a
    // number in TJ is taken off the position along the line.
    parts = Parts();
    parts.encoding = "/Encoding /Identity-V";
    c = compositeContent("BT /FC 10 Tf 100 700 Td 2 Tc 9 Tw <00240024> Tj 0 Tc 50 Tz <0024> Tj 100 Tz 3 Ts <0024> Tj 0 Ts "
                         "[<0024> 500 <0024> -250 <0024>] TJ ET", parts);
    CHECK_EQ(c.list.runs.size(), size_t(4));
    CHECK_NEAR(c.list.runs[0].glyphs[1].y, 700 - 8 - 8.8, 1e-9);
    CHECK_NEAR(c.list.runs[0].glyphs[0].spacing, 200, 1e-4);
    const Glyph& narrow = c.list.runs[1].glyphs[0];
    CHECK_NEAR(narrow.y, 700 - 16 - 8.8, 1e-9);
    CHECK_NEAR(narrow.x, 100 - 3.335 / 2, 1e-9);
    CHECK_NEAR(c.list.runs[1].a, 5, 1e-9);
    const Glyph& raised = c.list.runs[2].glyphs[0];
    CHECK_NEAR(raised.y, 700 - 26 - 8.8 + 3, 1e-9);
    const TextRun& kerned = c.list.runs[3];
    CHECK_NEAR(kerned.glyphs[0].y, 700 - 36 - 8.8, 1e-9);
    CHECK_NEAR(kerned.glyphs[1].y, 700 - 46 - 5 - 8.8, 1e-9);
    CHECK_NEAR(kerned.glyphs[2].y, 700 - 61 + 2.5 - 8.8, 1e-9);
    for (const TextRun& r : c.list.runs) {
        for (const Glyph& g : r.glyphs) CHECK(std::fabs(g.x + g.vx / 1000.0 * r.a - 100) < 1e-9);   // all in one column
    }

    // Turned by the text matrix: down the text's y axis is then to the right.
    c = compositeContent("BT /FC 10 Tf 0 1 -1 0 100 700 Tm <00240024> Tj ET", parts);
    CHECK_NEAR(c.list.runs[0].glyphs[1].x - c.list.runs[0].glyphs[0].x, 10, 1e-9);
    CHECK_NEAR(c.list.runs[0].glyphs[1].y, c.list.runs[0].glyphs[0].y, 1e-9);

    // A CMap of the file's own says so with /WMode 1, in the CMap or in
    // its dictionary; what the CMap says itself counts.
    Parts own = mixedParts();
    own.cmap = std::string(kMixed);
    own.cmap.replace(own.cmap.find("/WMode 0"), 8, "/WMode 1");
    CHECK(compositeContent("BT /FC 10 Tf 0 0 Td <41> Tj ET", own).list.runs[0].vertical);
    own.cmap.replace(own.cmap.find("/WMode 1 def"), 12, "");
    CHECK(!compositeContent("BT /FC 10 Tf 0 0 Td <41> Tj ET", own).list.runs[0].vertical);
    own.cmapEntries = "/WMode 1";
    CHECK(compositeContent("BT /FC 10 Tf 0 0 Td <41> Tj ET", own).list.runs[0].vertical);
    own.cmap = kMixed;
    CHECK(!compositeContent("BT /FC 10 Tf 0 0 Td <41> Tj ET", own).list.runs[0].vertical);

    // A damaged /W2 is said, where the font is written down the page.
    Parts damaged;
    damaged.encoding = "/Encoding /Identity-V";
    damaged.cidEntries += " /W2 [36 [-500 100] 40 41 -900 0]";
    c = compositeContent("BT /FC 10 Tf 100 700 Td <00240024> Tj ET", damaged);
    CHECK(anyWarning(c, "font /FC (Sample) has a /W2 array of vertical metrics that is damaged"));
    CHECK_NEAR(c.list.runs[0].glyphs[1].y, 690 - 8.8, 1e-9);
    damaged.encoding = "/Encoding /Identity-H";
    CHECK(compositeContent("BT /FC 10 Tf 100 700 Td <00240024> Tj ET", damaged).warnings.empty());
}

TEST(vertical_text_is_extracted_column_by_column) {
    Parts parts;
    parts.encoding = "/Encoding /Identity-V";
    // Two columns, the second to the left of the first as in a Japanese
    // book, and a gap in the second that is a space.
    PageContent c = compositeContent("BT /FC 10 Tf 300 700 Td <002400250026> Tj -20 0 Td [<00260025> 600 <0024>] TJ ET", parts);
    CHECK_EQ(extractText(c.list), std::string("ABC\nCB A\n"));

    TempFile file("composite_vertical.pdf", compositePdf("BT /FC 20 Tf 300 700 Td <00240025> Tj ET", parts));
    ScriptResult r = script("open " + file.path + "; dump; glyphs");
    CHECK(r.ok);
    CHECK(contains(r.out, "            300.00    700.00   20.00    0.0  /FC    #000000  \"AB\"  (top to bottom)\n"));
    // The text position, and how far down the next glyph starts.
    CHECK(contains(r.out, "   300.000   700.000   20.000   20.00  /FC     36  \"A\"  down\n"));
    CHECK(contains(r.out, "   300.000   680.000   20.000   20.00  /FC     37  \"B\"  down\n"));

    // The ink: an I in a 400 wide room, hung from (100, 150) at 100 points.
    // It is centred on x = 100 and lies below y = 150.
    Parts narrow;
    narrow.encoding = "/Encoding /Identity-V";
    narrow.cidEntries = "/DW 400";
    narrow.map = "begincmap 1 beginbfchar <0001> <0049> endbfchar endcmap";
    const std::string pdf = compositePdf("BT /FC 100 Tf 100 150 Td <0001> Tj ET", narrow);
    auto doc = Document::fromBytes(pdf);
    PageContent page = interpretPage(*doc, 0);
    Pixmap picture(200, 200, 0xFFFFFFFF);
    GlyphCache cache;
    drawDisplayList(page.list, Matrix{1, 0, 0, -1, 0, 200}, picture, cache);
    const InkBox box = inkBox(picture);
    CHECK(box.pixels > 100);
    CHECK(std::abs((box.x0 + box.x1) / 2 - 100) <= 2);
    CHECK(box.y0 >= 50 && box.y0 < 80);          // the top of the letter, below the text position
    CHECK(box.y1 > 130 && box.y1 <= 140);        // its foot on the baseline, 88 below
}
