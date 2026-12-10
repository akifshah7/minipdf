#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "app/script.h"
#include "base/utf8.h"
#include "check.h"
#include "helpers.h"
#include "pdf/search.h"
#include "pdf/text.h"

using namespace minipdf;
using namespace minipdf::pdf;
using pdfwriter::RawPdf;

namespace {

std::string utf8(const std::u32string& text) {
    std::string out;
    for (char32_t c : text) appendUtf8(out, c);
    return out;
}

// The hits for a needle on a page with the given content.
std::vector<TextHit> hitsIn(const std::string& content, const std::u32string& needle, const std::string& fonts = "") {
    const PageContent c = contentOf(content, fonts);
    return findText(c.list, pageText(c.list), needle);
}

// A file with one page for each content stream given, in Helvetica as /F1.
// The last `missing` of them name content that is not in the file.
std::string pagesPdf(const std::vector<std::string>& contents, size_t missing = 0) {
    RawPdf pdf;
    const int catalog = pdf.reserve();
    const int pages = pdf.reserve();
    std::string kids;
    for (size_t i = 0; i < contents.size(); ++i) {
        const int page = pdf.reserve();
        const int content = i + missing >= contents.size() ? 999 : pdf.addStream("", contents[i]);
        pdf.define(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [0 0 612 792] /Contents " +
                             std::to_string(content) + " 0 R /Resources << /Font << " + standardFonts() + ">> >> >>");
        kids += std::to_string(page) + " 0 R ";
    }
    pdf.define(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R >>");
    pdf.define(pages, "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(contents.size()) + " >>");
    return pdf.build(catalog);
}

struct ScriptResult {
    bool ok;
    std::string out, error;
};

// Runs script commands on a file with the given bytes.
ScriptResult scriptOn(const std::string& name, const std::string& bytes, const std::string& commands) {
    const std::string path = tempPath(name);
    std::ofstream(path, std::ios::binary) << bytes;
    Session session;
    session.useWindow = false;
    std::ostringstream out;
    ScriptResult result;
    result.ok = runScript(session, "open " + path + "; " + commands, out, &result.error);
    result.out = out.str();
    std::remove(path.c_str());
    return result;
}

// Helvetica, in thousandths of an em: F 611, i 222, n d e h o a u p b 556,
// t 278, w 722, r 333, W 944, and 278 for a space and for a comma.
const char* const kSentence = "BT /F1 10 Tf 72 700 Td (Find the word, and the Word.) Tj ET";

}  // namespace

TEST(utf8_is_decoded) {
    CHECK(decodeUtf8("a\xC3\xA9\xE2\x82\xAC\xF0\x9D\x84\x9Ez") == U"a\u00E9\u20AC\U0001D11Ez");
    // Bytes that are no UTF-8: one that continues nothing, a character cut
    // short, a longer form than needed, half a surrogate pair.
    CHECK(decodeUtf8("a\x80z") == U"a\uFFFDz");
    CHECK(decodeUtf8("a\xE2\x82") == U"a\uFFFD\uFFFD");
    CHECK(decodeUtf8("\xC0\xAFz") == U"\uFFFD\uFFFDz");
    CHECK(decodeUtf8("\xED\xA0\x80") == U"\uFFFD\uFFFD\uFFFD");
    CHECK(decodeUtf8("").empty());
}

TEST(page_text_says_which_glyph_each_character_is) {
    // Two letters with a space of the file's own between them, a third
    // further along the line, which is a space that the text has put back
    // in, and a fourth on the next line.
    const PageContent c = contentOf("BT /F1 10 Tf 72 700 Td (A V) Tj 40 0 Td (B) Tj 0 -14 Td (C) Tj ET");
    const PageText page = pageText(c.list);
    CHECK(page.text == U"A V B\nC\n");
    CHECK_EQ(utf8(page.text), extractText(c.list));
    CHECK_EQ(page.source.size(), page.text.size());
    const int runs[] = {0, 0, 0, -1, 1, -1, 2, -1};
    const int glyphs[] = {0, 1, 2, -1, 0, -1, 0, -1};   // the file's own space is a glyph, the others are not
    for (size_t i = 0; i < page.source.size() && i < 8; ++i) {
        CHECK_EQ(page.source[i].run, runs[i]);
        CHECK_EQ(page.source[i].glyph, glyphs[i]);
    }

    // A code that stands for two letters is the source of both.
    const char* const map =
        "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
        "1 begincodespacerange <00> <FF> endcodespacerange\n"
        "2 beginbfchar <41> <00660069> <42> <0078> endbfchar\n"
        "endcmap end end\n";
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << /FX 5 0 R >> >> >>");
    pdf.addStream("", "BT /FX 10 Tf 72 700 Td (BAB) Tj ET");
    pdf.add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding /ToUnicode 6 0 R >>");
    pdf.addStream("", map);
    auto doc = Document::fromBytes(pdf.build(catalog));
    const PageContent ligature = interpretPage(*doc, 0);
    const PageText text = pageText(ligature.list);
    CHECK(text.text == U"xfix\n");
    CHECK_EQ(text.source[1].glyph, 1);
    CHECK_EQ(text.source[2].glyph, 1);
    CHECK_EQ(text.source[3].glyph, 2);
    // Part of it is found as the whole glyph: from the A, 6.67 wide.
    const std::vector<TextHit> hits = findText(ligature.list, text, U"ix");
    CHECK_EQ(hits.size(), size_t(1));
    CHECK_EQ(hits[0].begin, size_t(2));
    CHECK_EQ(hits[0].end, size_t(4));
    CHECK_NEAR(hits[0].lines[0].x, 72 + 6.67, 1e-6);
    CHECK_NEAR(hits[0].lines[0].dx, 6.67 + 6.67, 1e-6);
}

TEST(text_is_compared_without_case_and_with_spaces_alike) {
    CHECK(foldForSearch(U"Hello, WORLD") == U"hello, world");
    CHECK(foldForSearch(U"  two \n\t words\u00A0\n") == U"two words");
    CHECK(foldForSearch(U" \n ").empty());
    // Latin-1, where the multiplication sign sits among the capitals and the
    // sharp s and the y with a diaeresis have no capital there.
    CHECK(foldForSearch(U"\u00C0\u00C9\u00D6\u00D7\u00DE\u00DF\u00FF\u0178") == U"\u00E0\u00E9\u00F6\u00D7\u00FE\u00DF\u00FF\u00FF");
    // Central and eastern Europe: the pairs lie side by side, the capital
    // first, at even numbers in some stretches and at odd ones in others.
    CHECK(foldForSearch(U"\u0141\u00F3d\u017A \u0158\u0159 \u0150\u0151 \u0139\u013A \u0147\u0148 \u014A\u014B \u017D\u017E") ==
          U"\u0142\u00F3d\u017A \u0159\u0159 \u0151\u0151 \u013A\u013A \u0148\u0148 \u014B\u014B \u017E\u017E");
    CHECK(foldForSearch(U"\u0130\u0131\u0138\u0149\u017F\u0218\u021A") == U"i\u0131\u0138\u0149s\u0219\u021B");
    // Greek, with the sigma that ends a word, the accented capitals and the
    // signs that are Greek letters; Cyrillic.
    CHECK(foldForSearch(U"\u039B\u039F\u0393\u039F\u03A3 \u03BB\u03BF\u03B3\u03BF\u03C2") ==
          U"\u03BB\u03BF\u03B3\u03BF\u03C3 \u03BB\u03BF\u03B3\u03BF\u03C3");
    CHECK(foldForSearch(U"\u0386\u0388\u038A\u038C\u038E\u038F\u03AB\u00B5\u2126") ==
          U"\u03AC\u03AD\u03AF\u03CC\u03CD\u03CE\u03CB\u03BC\u03C9");
    CHECK(foldForSearch(U"\u041F\u0420\u0418\u0412\u0415\u0422 \u0401\u0436 \u042F") ==
          U"\u043F\u0440\u0438\u0432\u0435\u0442 \u0451\u0436 \u044F");
    // The ligature characters are their letters.
    CHECK(foldForSearch(U"\uFB01rst \uFB02oor o\uFB00 \uFB03 \uFB04 \uFB06") == U"first floor off ffi ffl st");
    // What has no case stays.
    CHECK(foldForSearch(U"123 \u65E5\u672C \U0001D11E") == U"123 \u65E5\u672C \U0001D11E");
}

TEST(find_text_gives_where_each_hit_starts_and_how_long_it_is) {
    std::vector<TextHit> hits = hitsIn(kSentence, U"word");
    CHECK_EQ(hits.size(), size_t(2));
    if (hits.size() != 2) return;
    // "Find the " is 38.91 wide, "word" 21.67, ", and the " 41.70, "Word" 23.89.
    CHECK_EQ(hits[0].begin, size_t(9));
    CHECK_EQ(hits[0].end, size_t(13));
    CHECK_EQ(hits[0].lines.size(), size_t(1));
    CHECK_NEAR(hits[0].lines[0].x, 110.91, 1e-6);
    CHECK_NEAR(hits[0].lines[0].y, 700, 1e-9);
    CHECK_NEAR(hits[0].lines[0].dx, 21.67, 1e-6);
    CHECK_NEAR(hits[0].lines[0].dy, 0, 1e-9);
    CHECK_NEAR(hits[0].lines[0].size, 10, 1e-9);
    CHECK_EQ(hits[1].begin, size_t(23));
    CHECK_NEAR(hits[1].lines[0].x, 174.28, 1e-6);
    CHECK_NEAR(hits[1].lines[0].dx, 23.89, 1e-6);

    // Whichever case the needle is in, and inside a word as well.
    CHECK_EQ(hitsIn(kSentence, U"WORD").size(), size_t(2));
    CHECK_EQ(hitsIn(kSentence, U"or").size(), size_t(2));
    CHECK_EQ(hitsIn(kSentence, U"the w").size(), size_t(2));
    CHECK_EQ(hitsIn(kSentence, U"find").size(), size_t(1));
    CHECK_EQ(hitsIn(kSentence, U"Word.").size(), size_t(1));
    CHECK(hitsIn(kSentence, U"sword").empty());
    CHECK(hitsIn(kSentence, U"").empty());
    CHECK(hitsIn(kSentence, U"  ").empty());
    CHECK(hitsIn("", U"word").empty());

    // A hit starts where the one before it ended, at the earliest.
    hits = hitsIn("BT /F1 10 Tf 72 700 Td (aaaaa) Tj ET", U"aa");
    CHECK_EQ(hits.size(), size_t(2));
    if (hits.size() == 2) CHECK_NEAR(hits[1].lines[0].x, 72 + 2 * 5.56, 1e-6);
}

TEST(find_text_follows_a_word_through_operators_spacing_and_turns) {
    // One word from two operators, and from a TJ array that draws its
    // halves 0.8 points together: it is as long as from its first letter to
    // the end of its last.
    std::vector<TextHit> hits = hitsIn("BT /F1 10 Tf 72 700 Td (a wo) Tj (rd) Tj ET", U"word");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) {
        CHECK_EQ(hits[0].lines.size(), size_t(1));
        CHECK_NEAR(hits[0].lines[0].x, 72 + 8.34, 1e-6);
        CHECK_NEAR(hits[0].lines[0].dx, 21.67, 1e-6);
    }
    hits = hitsIn("BT /F1 10 Tf 72 700 Td [(wo) 80 (rd)] TJ ET", U"word");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) CHECK_NEAR(hits[0].lines[0].dx, 21.67 - 0.8, 1e-6);

    // Character spacing lies between the letters and not after the last.
    hits = hitsIn("BT /F1 10 Tf 2 Tc 72 700 Td (abu) Tj ET", U"ab");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) CHECK_NEAR(hits[0].lines[0].dx, 5.56 + 2 + 5.56, 1e-6);

    // Text turned a quarter turn runs up the page, at twice the size.
    hits = hitsIn("BT /F1 10 Tf 0 2 -2 0 100 100 Tm (up) Tj ET", U"UP");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) {
        CHECK_NEAR(hits[0].lines[0].x, 100, 1e-9);
        CHECK_NEAR(hits[0].lines[0].y, 100, 1e-9);
        CHECK_NEAR(hits[0].lines[0].dx, 0, 1e-6);
        CHECK_NEAR(hits[0].lines[0].dy, 2 * 11.12, 1e-6);
        CHECK_NEAR(hits[0].lines[0].size, 20, 1e-9);
    }

    // Two words with a line break between them: a space in the needle is
    // the break, and the hit has a stretch on each line.
    const char* const twoLines = "BT /F1 10 Tf 72 700 Td (and two) Tj 0 -14 Td (words here) Tj ET";
    hits = hitsIn(twoLines, U"two  words");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) {
        CHECK_EQ(hits[0].lines.size(), size_t(2));
        if (hits[0].lines.size() == 2) {
            CHECK_NEAR(hits[0].lines[0].x, 72 + 19.46, 1e-6);   // after "and "
            CHECK_NEAR(hits[0].lines[0].y, 700, 1e-9);
            CHECK_NEAR(hits[0].lines[0].dx, 15.56, 1e-6);       // "two"
            CHECK_NEAR(hits[0].lines[1].x, 72, 1e-9);
            CHECK_NEAR(hits[0].lines[1].y, 686, 1e-9);
            CHECK_NEAR(hits[0].lines[1].dx, 26.67, 1e-6);       // "words"
        }
    }
    // A word is not put together across the break.
    CHECK(hitsIn(twoLines, U"twowords").empty());

    // A ligature that the font names as one character is found by its letters.
    hits = hitsIn("BT /FL 10 Tf 72 700 Td (\\256rst) Tj ET", U"FIRST",
                  "/FL << /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding << /BaseEncoding /WinAnsiEncoding "
                  "/Differences [174 /fi] >> >> ");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) CHECK_NEAR(hits[0].lines[0].x, 72, 1e-9);
}

TEST(script_finds_a_word_on_every_page) {
    const std::string file = pagesPdf({kSentence, "BT /F1 10 Tf 72 700 Td (No such thing here.) Tj ET",
                                       "BT /F1 20 Tf 100 500 Td (SWORD) Tj 0 -30 Td (wo) Tj 0 -30 Td (rd) Tj ET"});
    ScriptResult r = scriptOn("search_find.pdf", file, "page 2; find word; text");
    CHECK(r.ok);
    CHECK_EQ(r.out, std::string("  page          x         y    width    size  text\n"
                                "     1    110.910   700.000   21.670   10.00  \"word\"\n"
                                "     1    174.280   700.000   23.890   10.00  \"Word\"\n"
                                "     3    113.340   500.000   63.320   20.00  \"WORD\"\n"
                                "3 hits on 2 pages (3 pages searched)\n"
                                "No such thing here.\n"));   // the current page is still page 2

    r = scriptOn("search_find.pdf", file, "find \"SUCH thing\"; find \"sword wo\"");
    CHECK(r.ok);
    CHECK_EQ(r.out, std::string("  page          x         y    width    size  text\n"
                                "     2     87.560   700.000   45.580   10.00  \"such thing\"\n"
                                "1 hit on 1 page (3 pages searched)\n"
                                "  page          x         y    width    size  text\n"
                                "     3    100.000   500.000   76.660   20.00  \"SWORD wo\"  (over 2 lines)\n"
                                "1 hit on 1 page (3 pages searched)\n"));

    r = scriptOn("search_find.pdf", file, "find absent");
    CHECK(r.ok);
    CHECK_EQ(r.out, std::string("no hits (3 pages searched)\n"));

    for (const char* wrong : {"find", "find two words", "find \"\"", "find \"  \""}) {
        r = scriptOn("search_find.pdf", file, wrong);
        CHECK(!r.ok);
        CHECK_EQ(r.error, std::string("find: expected \"find WORD\""));
    }
}

TEST(script_find_says_what_it_could_not_search) {
    // A page that cannot be shown: the hits of the others are printed, and
    // the command fails.
    const std::string lost = "BT /F1 10 Tf 72 700 Td (A word that is lost.) Tj ET";
    const std::string why = " cannot be shown: its content (object 999) is missing from the file or damaged";
    ScriptResult r = scriptOn("search_bad_page.pdf", pagesPdf({kSentence, lost}, 1), "find word; text");
    CHECK(!r.ok);
    CHECK_EQ(r.out, std::string("  page          x         y    width    size  text\n"
                                "     1    110.910   700.000   21.670   10.00  \"word\"\n"
                                "     1    174.280   700.000   23.890   10.00  \"Word\"\n"
                                "2 hits on 1 page (1 page searched, 1 page could not be)\n"
                                "page 2 was not searched: it" + why + "\n"));   // and stopped there, before `text`
    CHECK_EQ(r.error, "find: page 2" + why);

    r = scriptOn("search_bad_pages.pdf", pagesPdf({kSentence, lost, lost}, 2), "find absent");
    CHECK(!r.ok);
    CHECK_EQ(r.out, std::string("no hits (1 page searched, 2 pages could not be)\n"
                                "page 2 was not searched: it" + why + "\n"
                                "page 3 was not searched: it" + why + "\n"));
    CHECK_EQ(r.error, "find: 2 pages cannot be shown and were not searched; the first: page 2" + why);

    // Text in a composite font without a map has no characters to compare:
    // not a failure, but said.
    const std::string noMap =
        "/FC << /Type /Font /Subtype /Type0 /BaseFont /Nameless /Encoding /Identity-H /DescendantFonts [<< /Type /Font "
        "/Subtype /CIDFontType2 /BaseFont /Nameless /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) "
        "/Supplement 0 >> /DW 500 >>] >> ";
    r = scriptOn("search_no_map.pdf",
                 onePagePdf("BT /F1 10 Tf 72 700 Td (word) Tj /FC 10 Tf <000100020003> Tj ET", "[0 0 612 792]", "", noMap),
                 "find word");
    CHECK(r.ok);
    CHECK_EQ(r.out, std::string("  page          x         y    width    size  text\n"
                                "     1     72.000   700.000   21.670   10.00  \"word\"\n"
                                "1 hit on 1 page (1 page searched)\n"
                                "3 characters on page 1 are in a font that does not say what they are, and were not searched\n"));
}

// In Helvetica at 10 points "word" has its letters at 72, 79.22, 84.78 and
// 88.11 and ends at 93.67.
TEST(a_line_drawn_in_pieces_out_of_order_reads_in_order) {
    auto textOf = [](const std::string& content) { return extractText(contentOf(content).list); };

    // The letters from the last to the first, each put in its place.
    const char* const backwards = "BT /F1 10 Tf 1 0 0 1 88.11 700 Tm (d) Tj 1 0 0 1 84.78 700 Tm (r) Tj "
                                  "1 0 0 1 79.22 700 Tm (o) Tj 1 0 0 1 72 700 Tm (w) Tj ET";
    CHECK_EQ(textOf(backwards), std::string("word\n"));
    const PageContent c = contentOf(backwards);
    const PageText page = pageText(c.list);
    CHECK_EQ(page.source[0].run, 3);   // the w was drawn last
    CHECK_EQ(page.source[3].run, 0);
    std::vector<TextHit> hits = findText(c.list, page, U"word");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) {
        CHECK_NEAR(hits[0].lines[0].x, 72, 1e-9);
        CHECK_NEAR(hits[0].lines[0].dx, 21.67, 1e-6);
    }

    // The second half of a word before the first, also in text that runs
    // up the page at an angle.
    CHECK_EQ(textOf("BT /F1 10 Tf 1 0 0 1 84.78 700 Tm (rd) Tj 1 0 0 1 72 700 Tm (wo) Tj ET"), std::string("word\n"));
    CHECK_EQ(textOf("BT /F1 10 Tf 0.866 0.5 -0.5 0.866 111.07 206.39 Tm (rd) Tj 0.866 0.5 -0.5 0.866 100 200 Tm (wo) Tj ET"),
             std::string("word\n"));
    // Words from right to left, with the room of a space between them.
    CHECK_EQ(textOf("BT /F1 10 Tf 1 0 0 1 106.45 700 Tm (here) Tj 1 0 0 1 96.45 700 Tm (is) Tj 1 0 0 1 72 700 Tm (word) Tj ET"),
             std::string("word is here\n"));
    // A word set afterwards into the room left for it: "the " ends at 88.68.
    const char* const filledIn = "BT /F1 10 Tf 72 700 Td (the ) Tj 41.13 0 Td (is here) Tj ET BT /F1 10 Tf 88.68 700 Td (word) Tj ET";
    CHECK_EQ(textOf(filledIn), std::string("the word is here\n"));
    hits = hitsIn(filledIn, U"the word is");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) CHECK_NEAR(hits[0].lines[0].dx, 48.35, 1e-6);
    // Letters set apart and drawn backwards are still one word.
    CHECK_EQ(textOf("BT /F1 10 Tf 1 0 0 1 126.25 700 Tm (r) Tj 1 0 0 1 116.69 700 Tm (e) Tj 1 0 0 1 109.91 700 Tm (t) Tj "
                    "1 0 0 1 100.35 700 Tm (p) Tj 1 0 0 1 90.79 700 Tm (a) Tj 1 0 0 1 81.23 700 Tm (h) Tj "
                    "1 0 0 1 72.23 700 Tm (c) Tj ET"),
             std::string("chapter\n"));
    // The mended line stands where the first of its pieces was drawn.
    CHECK_EQ(textOf("BT /F1 10 Tf 1 0 0 1 84.78 700 Tm (rd) Tj 1 0 0 1 72 600 Tm (below) Tj 1 0 0 1 72 700 Tm (wo) Tj ET"),
             std::string("word\nbelow\n"));

    // A line whose matrix has numbers too large to work with stays as it
    // is, and the lines around it are mended all the same.
    const std::string huge(320, '9');
    const std::string wild = textOf("BT /F1 10 Tf " + huge + " 0 0 " + huge + " 72 700 Tm (x) Tj " + huge + " 0 0 1 " + huge +
                                    " 700 Tm (y) Tj 1 0 0 1 84.78 700 Tm (rd) Tj 1 0 0 1 72 700 Tm (wo) Tj ET");
    CHECK(wild.find("word\n") != std::string::npos);

    // Text drawn twice a hair apart, as for bold, is there once.
    const char* const twice = "BT /F1 10 Tf 72 700 Td (a word) Tj ET BT /F1 10 Tf 72.3 700 Td (a word) Tj ET";
    CHECK_EQ(textOf(twice), std::string("a word\n"));
    hits = hitsIn(twice, U"word");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) CHECK_NEAR(hits[0].lines[0].x, 80.34, 1e-6);
    // The same letter twice in a word is two letters.
    CHECK_EQ(textOf("BT /F1 10 Tf 1 0 0 1 77.56 700 Tm (ll) Tj 1 0 0 1 72 700 Tm (a) Tj ET"), std::string("all\n"));

    // Pieces further apart than a line is mended over ("left" ends at
    // 85.34) are put in order all the same where they are a row by
    // themselves.
    CHECK_EQ(textOf("BT /F1 10 Tf 1 0 0 1 92 700 Tm (right) Tj 1 0 0 1 72 700 Tm (left) Tj ET"), std::string("left right\n"));
    CHECK_EQ(textOf("BT /F1 10 Tf 1 0 0 1 102 700 Tm (right) Tj 1 0 0 1 72 700 Tm (left) Tj ET"), std::string("left right\n"));

    // What stays as it was drawn: text over other text,
    CHECK_EQ(textOf("BT /F1 10 Tf 72 700 Td (a word) Tj ET BT /F1 10 Tf 72 700 Td (______) Tj ET"), std::string("a word\n______\n"));
    // pieces on other baselines, such as a small raised figure,
    CHECK_EQ(textOf("BT /F1 10 Tf 72 700 Td (word) Tj 30 0 Td (next) Tj ET BT /F1 6 Tf 94 704 Td (2) Tj ET"),
             std::string("word next\n2\n"));
    // and two columns drawn one after the other, line by line.
    CHECK_EQ(textOf("BT /F1 10 Tf 72 700 Td (left one) Tj 0 -12 Td (left two) Tj 46.46 12 Td (right one) Tj 0 -12 Td (right two) Tj ET"),
             std::string("left one\nleft two\nright one\nright two\n"));
}

TEST(find_text_finds_a_short_word_set_with_its_letters_apart) {
    // Four letters 5 points apart: too few for the text to call it a word.
    const char* const apart = "BT /F1 10 Tf 72 700 Td [(w) -500 (o) -500 (r) -500 (d)] TJ ET";
    const PageContent c = contentOf(apart);
    CHECK_EQ(extractText(c.list), std::string("w o r d\n"));
    std::vector<TextHit> hits = findText(c.list, pageText(c.list), U"Word");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) {
        CHECK_EQ(hits[0].begin, size_t(0));
        CHECK_EQ(hits[0].end, size_t(7));
        CHECK_NEAR(hits[0].lines[0].x, 72, 1e-9);
        CHECK_NEAR(hits[0].lines[0].dx, 21.67 + 15, 1e-6);
    }
    CHECK_EQ(hitsIn(apart, U"w o r d").size(), size_t(1));   // and as the text has it
    CHECK_EQ(hitsIn(apart, U"or").size(), size_t(1));        // part of it, as in any word
    CHECK(hitsIn(apart, U"wo rd").empty());

    // Among other text, once plain and once apart, in the order of the page.
    hits = hitsIn("BT /F1 10 Tf 72 700 Td (a word, ) Tj [(w) -500 (o) -500 (r) -500 (d)] TJ ET", U"word");
    CHECK_EQ(hits.size(), size_t(2));
    if (hits.size() == 2) {
        CHECK_NEAR(hits[0].lines[0].dx, 21.67, 1e-6);
        CHECK_NEAR(hits[1].lines[0].dx, 36.67, 1e-6);
        CHECK(hits[0].begin < hits[1].begin);
    }

    // Letters with spaces of the file's own between them are single letters,
    CHECK(hitsIn("BT /F1 10 Tf 72 700 Td (w o r d) Tj ET", U"word").empty());
    // and so are the first letters of words that only stand apart.
    const char* const words = "BT /F1 10 Tf 72 700 Td (a) Tj 9 0 Td (top) Tj 22 0 Td (I) Tj 7 0 Td (am) Tj ET";
    CHECK_EQ(extractText(contentOf(words).list), std::string("a top I am\n"));
    CHECK(hitsIn(words, U"at").empty());
    CHECK(hitsIn(words, U"ia").empty());
    CHECK_EQ(hitsIn(words, U"top I").size(), size_t(1));

    // Seven letters apart are a word in the text already.
    const char* const longer = "BT /F1 10 Tf 72 700 Td [(c) -500 (h) -500 (a) -500 (p) -500 (t) -500 (e) -500 (r)] TJ ET";
    CHECK_EQ(extractText(contentOf(longer).list), std::string("chapter\n"));
    CHECK_EQ(hitsIn(longer, U"chapter").size(), size_t(1));
}

TEST(find_text_finds_a_word_divided_at_the_end_of_a_line) {
    // Helvetica: "a " is 8.34 wide, "compres" 38.34, the hyphen 3.33, "sion" 18.34.
    const char* const divided = "BT /F1 10 Tf 72 700 Td (a compres-) Tj 0 -14 Td (sion here) Tj ET";
    const PageContent c = contentOf(divided);
    CHECK_EQ(extractText(c.list), std::string("a compres-\nsion here\n"));   // the text is as the page has it
    std::vector<TextHit> hits = findText(c.list, pageText(c.list), U"Compression");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) {
        // From the c to the n, the hyphen and the line break included, with
        // a stretch on each line: the first has the hyphen in it.
        CHECK_EQ(hits[0].begin, size_t(2));
        CHECK_EQ(hits[0].end, size_t(15));
        CHECK_EQ(hits[0].lines.size(), size_t(2));
        if (hits[0].lines.size() == 2) {
            CHECK_NEAR(hits[0].lines[0].x, 72 + 8.34, 1e-6);
            CHECK_NEAR(hits[0].lines[0].y, 700, 1e-9);
            CHECK_NEAR(hits[0].lines[0].dx, 38.34 + 3.33, 1e-6);
            CHECK_NEAR(hits[0].lines[1].x, 72, 1e-9);
            CHECK_NEAR(hits[0].lines[1].y, 686, 1e-9);
            CHECK_NEAR(hits[0].lines[1].dx, 18.34, 1e-6);
        }
    }
    // Part of the word across the division, and words around it.
    CHECK_EQ(hitsIn(divided, U"press").size(), size_t(1));
    CHECK_EQ(hitsIn(divided, U"a compression here").size(), size_t(1));
    // With the hyphen, as the page has it, with or without the line break.
    CHECK_EQ(hitsIn(divided, U"compres-sion").size(), size_t(1));
    CHECK_EQ(hitsIn(divided, U"compres- sion").size(), size_t(1));
    CHECK_EQ(hitsIn(divided, U"compres-").size(), size_t(1));
    CHECK_EQ(hitsIn(divided, U"-sion").size(), size_t(1));
    // Either half by itself is one hit on one line, as it was.
    hits = hitsIn(divided, U"compres");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) CHECK_EQ(hits[0].lines.size(), size_t(1));
    CHECK_EQ(hitsIn(divided, U"sion").size(), size_t(1));
    // The halves are not two words, and nothing else is put in between them.
    CHECK(hitsIn(divided, U"compres sion").empty());
    CHECK(hitsIn(divided, U"compresssion").empty());
    CHECK(hitsIn(divided, U"compresion").empty());

    // Whole and divided on one page, in the order of the page; a hit starts
    // no earlier than where the one before it ended.
    hits = hitsIn("BT /F1 10 Tf 72 700 Td (No compression. Compres-) Tj 0 -14 Td (sion, compres-) Tj 0 -14 Td (sion.) Tj ET",
                  U"compression");
    CHECK_EQ(hits.size(), size_t(3));
    if (hits.size() == 3) {
        CHECK_EQ(hits[0].lines.size(), size_t(1));
        CHECK_EQ(hits[1].lines.size(), size_t(2));
        CHECK_EQ(hits[2].lines.size(), size_t(2));
        CHECK(hits[0].end <= hits[1].begin && hits[1].end <= hits[2].begin);
        CHECK_NEAR(hits[2].lines[0].y, 686, 1e-9);
    }
    // In capitals, where the next line starts with one.
    CHECK_EQ(hitsIn("BT /F1 10 Tf 72 700 Td (COMPRES-) Tj 0 -14 Td (SION) Tj ET", U"compression").size(), size_t(1));

    // A word that is written with a hyphen is found as it is written when
    // the line ends at its hyphen, and, since nothing on the page tells
    // that hyphen from a division, without it as well.
    const char* const joined = "BT /F1 10 Tf 72 700 Td (a well-) Tj 0 -14 Td (known compres-) Tj 0 -14 Td (sion) Tj ET";
    CHECK_EQ(hitsIn(joined, U"well-known").size(), size_t(1));
    CHECK_EQ(hitsIn(joined, U"wellknown").size(), size_t(1));
    // One hit can pass two line ends, each in its own way.
    hits = hitsIn(joined, U"a well-known compression");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) CHECK_EQ(hits[0].lines.size(), size_t(3));

    // Figures either side of the hyphen are a range, which keeps its hyphen.
    const char* const range = "BT /F1 10 Tf 72 700 Td (pages 3-) Tj 0 -14 Td (5 and 12) Tj ET";
    CHECK_EQ(hitsIn(range, U"3-5").size(), size_t(1));
    CHECK(hitsIn(range, U"35").empty());
    CHECK(hitsIn(range, U"pages 35").empty());

    // What is no division: a hyphen and a space within a line, a dash that
    // stands by itself at the end of a line, a hyphen that starts the next
    // line, and a line that ends without one.
    CHECK(hitsIn("BT /F1 10 Tf 72 700 Td (re- enter) Tj ET", U"reenter").empty());
    CHECK(hitsIn("BT /F1 10 Tf 72 700 Td (re- enter) Tj ET", U"re-enter").empty());
    const char* const dash = "BT /F1 10 Tf 72 700 Td (the end -) Tj 0 -14 Td (start again) Tj ET";
    CHECK(hitsIn(dash, U"endstart").empty());
    CHECK(hitsIn(dash, U"end-start").empty());
    CHECK_EQ(hitsIn(dash, U"end - start").size(), size_t(1));
    CHECK(hitsIn("BT /F1 10 Tf 72 700 Td (the end) Tj 0 -14 Td (-start again) Tj ET", U"endstart").empty());
    CHECK(hitsIn("BT /F1 10 Tf 72 700 Td (compres) Tj 0 -14 Td (sion) Tj ET", U"compression").empty());

    // The soft hyphen and the hyphen proper divide a word like the hyphen
    // of the keyboard, and a needle's hyphen finds either at a line end.
    const char* const fonts =
        "/FH << /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding << /BaseEncoding /WinAnsiEncoding "
        "/Differences [174 /sfthyphen /uni2010] >> >> ";
    const char* const soft = "BT /FH 10 Tf 72 700 Td (compres\\256) Tj 0 -14 Td (sion or compres\\257) Tj 0 -14 Td (sion) Tj ET";
    const PageText softText = pageText(contentOf(soft, fonts).list);
    CHECK(softText.text.find(U'\u00AD') != std::u32string::npos);
    CHECK(softText.text.find(U'\u2010') != std::u32string::npos);
    CHECK_EQ(hitsIn(soft, U"compression", fonts).size(), size_t(2));
    CHECK_EQ(hitsIn(soft, U"compres-sion", fonts).size(), size_t(2));
}

TEST(script_finds_a_word_divided_at_the_end_of_a_line) {
    const ScriptResult r = scriptOn("search_divided.pdf",
                                    pagesPdf({"BT /F1 10 Tf 72 700 Td (Under compression, or after compres-) Tj "
                                              "0 -14 Td (sion, the file is small.) Tj ET"}),
                                    "find compression");
    CHECK(r.ok);
    CHECK(r.out.find("\"compression\"\n") != std::string::npos);
    // The hit's text is the page's: the hyphen, and the line break as a space.
    CHECK(r.out.find("\"compres- sion\"  (over 2 lines)\n") != std::string::npos);
    CHECK(r.out.find("2 hits on 1 page") != std::string::npos);
}
