// Writes sample PDF files for trying and testing the viewer.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

#include "font/builtin.h"
#include "font/metrics.h"
#include "pdf/encoding.h"
#include "pdf/document.h"
#include "pdfwriter.h"
#include "samplefont.h"
#include "ttfwriter.h"

using pdfwriter::num;
using pdfwriter::Page;
using pdfwriter::Writer;

namespace {

const char* const kUsage =
    "mkpdf - writes sample PDF files for minipdf\n"
    "\n"
    "  mkpdf [OPTIONS] hello OUT.pdf\n"
    "                           one page with a few lines of text\n"
    "  mkpdf [OPTIONS] tour OUT.pdf\n"
    "                           four pages: fonts, sizes, colours, text operators,\n"
    "                           a rotated page with a crop box, and an A4 page\n"
    "  mkpdf [OPTIONS] book N OUT.pdf\n"
    "                           N pages of running text\n"
    "  mkpdf [OPTIONS] columns OUT.pdf\n"
    "                           ten pages of an article set in columns, to try the\n"
    "                           reading order on: the same page drawn as it is read, line\n"
    "                           by line across the columns, from the bottom up, with the\n"
    "                           right column first and with its lines in no order; then\n"
    "                           set ragged, in three columns, with a short last column,\n"
    "                           and with a figure across both columns halfway down, drawn\n"
    "                           across the columns and with each column whole\n"
    "  mkpdf [OPTIONS] text OUT.pdf\n"
    "                           one page of everything text can do: character and word\n"
    "                           spacing, scaling, rise, kerning, the eight render modes,\n"
    "                           the 14 standard fonts, three encodings and ToUnicode maps\n"
    "  mkpdf [OPTIONS] composite OUT.pdf\n"
    "                           one page set in composite (Type0) fonts: two-byte codes read\n"
    "                           by Identity-H, widths from /W and /DW, ToUnicode maps of\n"
    "                           every form, and running text justified with TJ\n"
    "  mkpdf [OPTIONS] cmaps OUT.pdf\n"
    "                           one page of the rest of composite fonts: CMaps in the file\n"
    "                           with codes of one, two and four bytes in one string, CMaps\n"
    "                           that build on another (usecmap), and text from top to\n"
    "                           bottom with Identity-V, /WMode 1, /DW2 and /W2\n"
    "  mkpdf [OPTIONS] truetype OUT.pdf\n"
    "                           one page set in TrueType fonts that the file embeds: simple\n"
    "                           fonts matched to their glyphs by a Unicode, a symbol and a\n"
    "                           Macintosh code map and by glyph names, and composite fonts\n"
    "                           with and without a /CIDToGIDMap\n"
    "  mkpdf [OPTIONS] sizes OUT.pdf\n"
    "                           one page in one embedded TrueType font at mixed sizes:\n"
    "                           headings from 72 points down, body text with raised\n"
    "                           footnote marks, and footnotes down to 4 points\n"
    "  mkpdf [OPTIONS] shapes OUT.pdf\n"
    "                           one page of filled paths: lines, rectangles and curves,\n"
    "                           holes and overlaps by the winding number, colours, paint\n"
    "                           order, shapes turned by cm and clipped by text, and fine\n"
    "                           detail\n"
    "  mkpdf [OPTIONS] evenodd OUT.pdf\n"
    "                           one small page of PDF's two fill rules: a star and rings of\n"
    "                           circles, each filled by the non-zero rule (f) and by the\n"
    "                           even-odd rule (f*)\n"
    "  mkpdf [OPTIONS] lines OUT.pdf\n"
    "                           one page of lines along paths (S, s) and outlines of filled\n"
    "                           shapes (B, b, B*): widths from the thinnest there is to 8\n"
    "                           points, open and closed paths, corners down to 8 degrees,\n"
    "                           curves, colours, lines through cm, and fine lines\n"
    "  mkpdf [OPTIONS] joins OUT.pdf\n"
    "                           one small page of PDF's three kinds of corner for a line:\n"
    "                           the same paths drawn with a miter join (0 j), a round join\n"
    "                           (1 j) and a bevel join (2 j), side by side\n"
    "  mkpdf [OPTIONS] images OUT.pdf\n"
    "                           one page of images in grey and in red, green and blue:\n"
    "                           1 to 16 bits to a sample, shown smaller, larger and turned,\n"
    "                           packed with each filter, cut into strips, written into the\n"
    "                           content, clipped by text, and turned round by /Decode\n"
    "  mkpdf font OUT.ttf       the font those files embed, as a TrueType font file\n"
    "  mkpdf [OPTIONS] glyphs OUT.pdf\n"
    "                           every character the viewer's built-in font can draw, in\n"
    "                           its regular, bold, slanted and fixed-pitch forms\n"
    "  mkpdf [OPTIONS] broken KIND OUT.pdf\n"
    "                           the tour file with one KIND of damage:\n"
    "      shifted              every offset in the cross-reference data is 7 too high\n"
    "      truncated            the file ends half way through the content of page 3\n"
    "      notrailer            the cross-reference data, trailer and startxref are gone\n"
    "      badpage              the content of page 2 is overwritten with zero bytes\n"
    "      stub                 only the first 200 bytes are left: no page survives\n"
    "      badflate             the second half of page 2's compressed content is\n"
    "                           overwritten (implies --flate)\n"
    "      baddata              the same for content packed with any --filters (Flate\n"
    "                           when none are given)\n"
    "      shortdata            the second half of page 2's packed content is missing,\n"
    "                           with the file around it sound (Flate when no --filters)\n"
    "      nodata               all of page 2's packed content is overwritten, so that\n"
    "                           nothing of the page is left (Flate when no --filters)\n"
    "      badobjects           the same for the object stream that holds pages 3 and 4\n"
    "                           (implies --packed)\n"
    "      badxref              the same for the cross-reference stream (implies --packed)\n"
    "                           and the composite page with one KIND of damage to its fonts:\n"
    "      nomap                none of its fonts has a /ToUnicode map\n"
    "      badmap               the second half of the bold font's /ToUnicode map is\n"
    "                           overwritten: some of its codes are left, or with --flate\n"
    "                           none\n"
    "                           and the page of TrueType fonts with one KIND of damage:\n"
    "      badfont              the second half of the glyph data in its first font's\n"
    "                           program is overwritten\n"
    "                           and the page of CMaps with one KIND of damage:\n"
    "      badcode              bytes that are no code of the font's CMap are put into the\n"
    "                           strings of its first font, and of the one with /WMode 1\n"
    "      badcmap              the first font's CMap is overwritten from its list of CIDs\n"
    "                           on: its two-byte codes are lost, or with --flate all of it\n"
    "\n"
    "Without an option the file is plain PDF 1.4 that can be read in a text editor.\n"
    "  --flate    compress the pages' content with Flate\n"
    "  --packed   what newer programs write (PDF 1.5): the content compressed, and the\n"
    "             objects and the cross-reference data packed into compressed streams\n"
    "  --filters LIST\n"
    "             pack the pages' content with the filters in LIST, separated by commas,\n"
    "             in the order a reader undoes them (the order of /Filter):\n"
    "               flate   FlateDecode        a85   ASCII85Decode\n"
    "               lzw     LZWDecode          hex   ASCIIHexDecode\n"
    "                                          rl    RunLengthDecode\n"
    "             flate and lzw take a predictor, as flate:png or lzw:tiff, and lzw\n"
    "             takes lzw:late for /EarlyChange 0. For example --filters a85,flate:png\n"
    "             compresses the content with a PNG predictor and writes that as text.\n"
    "             With --packed, the objects and the cross-reference data stay in\n"
    "             Flate streams.\n"
    "  --lock BITS\n"
    "             lock the file as programs did up to PDF 1.5: every string and every\n"
    "             stream encrypted with RC4, with a key of 40 bits (the first form of\n"
    "             PDF's standard security handler) or 128 bits (the second). The user\n"
    "             password is empty, so the file opens without one; the owner password\n"
    "             is \"owner\". Not for the broken kinds or the font file.\n"
    "  --password WORD\n"
    "             the user password of a locked file (implies --lock 40): the file then\n"
    "             does not open without it\n";

const char* const kSentences[] = {
    "The reader opens the manual and expects the first page at once.",
    "Every page is described by a short program that places text and shapes.",
    "A cross-reference table at the end of the file says where each object starts.",
    "Pages hang from a tree, and a page inherits what its parents define.",
    "Text is positioned by a matrix, so it can be scaled, slanted and turned.",
    "Fonts give every character a width, measured in thousandths of the type size.",
    "Turning to the next page should never take longer than a key press.",
    "Searching reads the same text that drawing does.",
};
const int kSentenceCount = sizeof kSentences / sizeof kSentences[0];

std::string filler(int seed, int sentences) {
    std::string out;
    for (int i = 0; i < sentences; ++i) {
        if (i) out += ' ';
        out += kSentences[(seed * 7 + i * 3) % kSentenceCount];
    }
    return out;
}

void hello(Writer& w) {
    w.setInfo("Hello", "mkpdf");
    Page& p = w.addPage();
    p.font("Helvetica-Bold", 28).text(72, 700, "Hello from minipdf");
    p.font("Helvetica", 12).text(72, 670, "This file was written by the project's own test writer.");
    p.font("Times-Roman", 12).text(72, 650, "It has one page, three fonts and no compression.");
    p.font("Courier", 10).text(72, 630, "72 points from the left edge, 630 points up from the bottom.");
}

void tour(Writer& w) {
    w.setInfo("minipdf sample document", "mkpdf");

    // Page 1: fonts, sizes, alignment, colour, rotation.
    {
        Page& p = w.addPage();
        p.font("Helvetica-Bold", 26).text(72, 716, "minipdf sample document");
        p.font("Helvetica", 11);
        double y = p.paragraph(72, 692, 468, 14,
                               "Every letter on this page is drawn by the font built into the viewer. The file names "
                               "the standard PDF fonts and gives no shapes, so the viewer supplies its own and fits "
                               "each one to the width the named font would have.");
        y -= 10;
        const char* const fonts[] = {"Helvetica",  "Helvetica-Bold", "Helvetica-Oblique", "Times-Roman",
                                     "Times-Bold", "Times-Italic",   "Courier",           "Courier-Bold"};
        for (const char* name : fonts) {
            p.font(name, 13).text(72, y, std::string(name) + ": The quick brown fox jumps over the lazy dog.");
            y -= 19;
        }
        y -= 8;
        p.font("Helvetica", 17);
        p.text(72, y, "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
        p.text(72, y - 24, "abcdefghijklmnopqrstuvwxyz 0123456789");
        p.text(72, y - 48, "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~");
        y -= 80;

        double x = 72;
        for (double size : {6.0, 8.0, 10.0, 12.0, 16.0, 24.0, 36.0}) {
            p.font("Helvetica", size);
            const std::string label = num(size) + " pt";
            p.text(x, y, label);
            x += p.textWidth(label) + 12;
        }
        y -= 36;

        p.font("Helvetica", 12);
        p.text(72, y, "Left aligned at 72");
        p.textCentered(306, y - 18, "Centred on 306");
        p.textRight(540, y - 36, "Right aligned at 540");
        y -= 66;

        p.color(0.8, 0.1, 0.1).text(72, y, "Red");
        p.color(0.1, 0.55, 0.15).text(120, y, "Green");
        p.color(0.1, 0.2, 0.8).text(180, y, "Blue");
        p.color(0.5, 0.5, 0.5).text(230, y, "Grey");
        p.color(0, 0, 0);

        p.font("Helvetica-Bold", 14);
        // A fan of lines around (430, 150), each starting 12 points out from it.
        for (int degrees = 0; degrees < 360; degrees += 45) {
            const double a = degrees * 3.14159265358979323846 / 180;
            p.textRotated(430 + 12 * std::cos(a), 150 + 12 * std::sin(a), degrees, "turned " + std::to_string(degrees));
        }
        p.font("Helvetica", 9).textCentered(306, 40, "page 1");
    }

    // Page 2: the text operators, written by hand.
    {
        Page& p = w.addPage();
        p.font("Helvetica-Bold", 20).text(72, 720, "Text operators");
        p.font("Helvetica", 12);
        const std::string f = p.fontName();
        p.raw("BT /" + f + " 12 Tf 72 680 Td (Kerned with TJ: ) Tj [(A) 80 (V) 80 (A) 80 (T) 110 (A) 80 (R)] TJ ET");
        p.raw("BT /" + f + " 12 Tf 72 660 Td 2 Tc (Character spacing of 2 points) Tj 0 Tc ET");
        p.raw("BT /" + f + " 12 Tf 72 640 Td 8 Tw (Word spacing of 8 points) Tj 0 Tw ET");
        p.raw("BT /" + f + " 12 Tf 72 620 Td 150 Tz (Stretched to 150%) Tj 100 Tz ( and back to 100%) Tj ET");
        p.raw("BT /" + f + " 12 Tf 72 600 Td (E = mc) Tj 5 Ts /" + f + " 8 Tf (2) Tj 0 Ts /" + f +
              " 12 Tf (  and H) Tj -3 Ts /" + f + " 8 Tf (2) Tj 0 Ts /" + f + " 12 Tf (O with Ts) Tj ET");
        p.raw("BT /" + f + " 12 Tf 16 TL 72 570 Td (First line, then T* three times:) Tj T* (second line) Tj T* "
              "(third line) Tj T* (fourth line) Tj ET");
        p.raw("BT /" + f + " 12 Tf 16 TL 72 490 Td (The ' operator starts) Tj (a new line) ' 4 1 (and \" sets spacing "
              "too) \" 0 Tc 0 Tw ET");
        p.raw("q 2 0 0 2 72 400 cm BT /" + f + " 12 Tf 0 0 Td (Doubled by cm) Tj ET Q");
        p.raw("BT /" + f + " 12 Tf 72 370 Td (Back to normal after Q) Tj ET");
        p.raw("BT /" + f + " 12 Tf 1 0 0.3 1 72 340 Tm (Slanted by the text matrix) Tj ET");
        p.raw("BT /" + f + " 1 Tf 18 0 0 18 72 305 Tm (Size from Tm: font size 1, matrix scale 18) Tj ET");
        p.raw("BT /" + f + " 12 Tf 72 280 Td <48657820737472696e67> Tj ( and \\(escaped\\) \\101\\102\\103) Tj ET");
        p.raw("0.2 0.4 0.9 rg 72 200 200 40 re f 0 0 0 rg");
        p.raw("BT /" + f + " 10 Tf 72 185 Td (The blue rectangle above this line is a path that the viewer fills.) Tj ET");
        p.font("Helvetica", 9).textCentered(306, 40, "page 2");
    }

    // Page 3: stored upright, shown turned 90 degrees, cropped.
    {
        Page& p = w.addPage();
        p.rotate(90).cropBox(36, 36, 576, 756);
        p.font("Helvetica-Bold", 20).text(72, 700, "A page shown turned 90 degrees");
        p.font("Helvetica", 12);
        p.paragraph(72, 670, 440, 16,
                    "The page is stored upright and asks to be turned a quarter turn clockwise, so this text runs "
                    "down the screen. A crop box trims 36 points from every edge.");
        p.font("Helvetica", 9).text(40, 40, "bottom-left corner of the crop box");
        p.textRight(572, 746, "top-right corner");
    }

    // Page 4: A4 with small running text.
    {
        Page& p = w.addPage(595, 842);
        p.font("Times-Bold", 18).text(72, 770, "An A4 page of running text");
        double y = 744;
        for (int i = 0; i < 9; ++i) {
            p.font("Times-Roman", 10.5);
            y = p.paragraph(72, y, 451, 13.5, filler(i, 6)) - 8;
        }
        p.font("Helvetica", 9).textCentered(297.5, 40, "page 4");
    }
}

void book(Writer& w, int pages) {
    w.setInfo("A book of " + std::to_string(pages) + " pages", "mkpdf");
    w.pagesPerNode = 16;
    for (int n = 1; n <= pages; ++n) {
        Page& p = w.addPage();
        p.font("Helvetica-Bold", 18).text(72, 720, "Chapter " + std::to_string(n));
        double y = 690;
        for (int i = 0; y > 90; ++i) {
            p.font("Times-Roman", 11);
            y = p.paragraph(72, y, 468, 14, filler(n + i, 5)) - 9;
        }
        p.font("Helvetica", 9).textCentered(306, 40, std::to_string(n));
    }
}

// An article in columns, a page for each order a file may draw its lines in.
// Pages 1 to 5 are the same page: their text has to come out the same,
// whatever the order, but for the head and the foot, which say which page
// it is. Pages 6 to 9 are other settings, each drawn across the columns,
// which is the order that says least about them. Pages 9 and 10 have a
// figure as wide as the page halfway down: both columns above it are read
// first, then the figure, then both columns under it. Page 10 is page 9
// drawn with each column whole, past the figure, and the figure last.
void columnsSample(Writer& w) {
    using pdfwriter::Article;
    using pdfwriter::DrawOrder;
    using pdfwriter::Line;
    w.setInfo("Text in columns", "mkpdf");
    static const char* const headings[] = {"1 Introduction", "2 Columns", "3 Lines and Words", "4 Method",
                                           "5 Results",      "6 Discussion", "7 Related Work",   "8 Conclusion"};
    struct Spec {
        int columns;
        bool flush;
        int lastColumnLines;   // so many lines in the last column, or -1 for as many as fit
        DrawOrder order;
        const char* how;
        bool figure = false;
    };
    const Spec specs[] = {
        {2, true, -1, DrawOrder::AsRead, "This page is drawn in the order it is read in."},
        {2, true, -1, DrawOrder::AcrossColumns, "This page is drawn line by line across both columns."},
        {2, true, -1, DrawOrder::BottomUp, "This page is drawn from its last line to its first."},
        {2, true, -1, DrawOrder::LastColumnFirst, "This page is drawn with the right column first and the title last."},
        {2, true, -1, DrawOrder::Shuffled, "This page is drawn with its lines in no order at all."},
        {2, false, -1, DrawOrder::AcrossColumns, "This page is set ragged and drawn line by line across both columns."},
        {3, true, -1, DrawOrder::AcrossColumns, "This page is in three columns and drawn line by line across them."},
        {2, true, 3, DrawOrder::AcrossColumns, "This page ends three lines into its last column and is drawn across both."},
        {2, true, -1, DrawOrder::AcrossColumns, "This page has a figure across both columns and is drawn line by line across them.", true},
        {2, true, -1, DrawOrder::LastColumnFirst, "This page has a figure across both columns and is drawn with each column whole.", true},
    };
    int number = 0;
    for (const Spec& spec : specs) {
        Page& p = w.addPage();
        Article a;
        a.head = "minipdf sample: text in columns";
        a.headRight = "page " + std::to_string(++number);
        a.title = "Reading a Page in the Order It Is Meant";
        a.authors = "A. Writer, B. Reader and C. Viewer";
        a.abstract = filler(3, 6);
        a.columns = spec.columns;
        a.flush = spec.flush;
        a.foot = spec.how;
        for (int s = 0; s < 8; ++s) {
            Article::Section section;
            section.heading = headings[s];
            for (int k = 0; k < 3; ++k) section.paragraphs.push_back(filler(s * 5 + k + 1, 4 + (s + k) % 3));
            a.sections.push_back(section);
        }
        if (spec.figure) {
            a.figureTop = 440;
            a.figureHeight = 96;
            a.panelLeft = "(a) as this page is read";
            a.panelRight = "(b) down each column";
            a.caption = "Figure 1. Two ways through a page in two columns. The text is read in both columns above the figure, "
                        "then this caption, and then in both columns under the figure, whatever order the file draws "
                        "its lines in.";
            // The picture: a page in each half, with the way through it.
            const double width = (Article::kRight - Article::kLeft - Article::kGutter) / 2, y0 = a.figureTop - a.figureHeight;
            std::string picture = "q 0.6 w 0.45 G ";
            for (int half = 0; half < 2; ++half) {
                const double x0 = Article::kLeft + half * (width + Article::kGutter) + width / 2 - 36;
                picture += num(x0) + " " + num(y0) + " 72 " + num(a.figureHeight) + " re S ";
                picture += num(x0 + 6) + " " + num(y0 + 40) + " 60 16 re S ";
                const double xs[] = {x0 + 20, x0 + 52}, top = y0 + a.figureHeight - 8, mid[] = {y0 + 62, y0 + 34}, low = y0 + 8;
                picture += "q 1.2 w 0.16 0.38 0.75 RG ";
                if (half == 0) {
                    picture += num(xs[0]) + " " + num(top) + " m " + num(xs[0]) + " " + num(mid[0]) + " l " + num(xs[1]) + " " + num(top) +
                               " l " + num(xs[1]) + " " + num(mid[0]) + " l " + num(xs[0]) + " " + num(mid[1]) + " l " + num(xs[0]) + " " +
                               num(low) + " l " + num(xs[1]) + " " + num(mid[1]) + " l " + num(xs[1]) + " " + num(low) + " l S ";
                } else {
                    picture += num(xs[0]) + " " + num(top) + " m " + num(xs[0]) + " " + num(low) + " l " + num(xs[1]) + " " + num(top) +
                               " l " + num(xs[1]) + " " + num(low) + " l S ";
                }
                picture += "Q ";
            }
            p.raw(picture + "Q");
        }
        std::vector<Line> lines = pdfwriter::setArticle(p, a);
        if (spec.lastColumnLines >= 0) {
            int inLast = 0;
            std::vector<Line> kept;
            for (const Line& l : lines) {
                if (l.column != spec.columns || inLast++ < spec.lastColumnLines) kept.push_back(l);
            }
            lines = kept;
        }
        for (const Line& l : pdfwriter::inDrawOrder(lines, spec.order)) p.line(l);
    }
}

std::string hex4(char32_t c) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%04X", static_cast<unsigned>(c));
    return buf;
}

// Every character of the built-in font. The file names them through
// /Differences as "uniXXXX" and gives each the width its shape was drawn
// for, so the page shows the shapes as they are.
void glyphs(Writer& w) {
    w.setInfo("The built-in font", "mkpdf");
    const std::vector<char32_t> all = minipdf::font::builtinCharacters();
    struct Form {
        const char* label;
        const char* baseFont;
        int flags;
    };
    const Form forms[] = {{"Regular", "Builtin", 32}, {"Bold", "Builtin-Bold", 32}, {"Slanted", "Builtin-Italic", 96},
                          {"Fixed pitch", "BuiltinMono", 33}};
    const size_t perFont = 224;   // codes 32 to 255
    const size_t perLine = 28;
    const double size = 13, leading = 21;
    Page* p = nullptr;
    double y = 0;
    for (const Form& form : forms) {
        for (size_t start = 0; start < all.size(); start += perFont) {
            const size_t count = std::min(perFont, all.size() - start);
            std::string differences = "32", widths;
            for (size_t i = 0; i < count; ++i) {
                const char32_t c = all[start + i];
                differences += " /" + std::string(c > 0xFFFF ? "u" : "uni") + hex4(c);
                widths += num(minipdf::font::builtinAdvance(c)) + " ";
            }
            const std::string font = w.addFont(std::string("/Subtype /Type1 /BaseFont /") + form.baseFont +
                                               " /FirstChar 32 /LastChar " + std::to_string(31 + count) + " /Widths [" + widths +
                                               "] /FontDescriptor << /Type /FontDescriptor /FontName /" + form.baseFont +
                                               " /Flags " + std::to_string(form.flags) + " >> /Encoding << /Type /Encoding "
                                               "/Differences [" + differences + "] >>");
            for (size_t line = 0; line < count; line += perLine) {
                if (!p || y < 60) {
                    p = &w.addPage();
                    y = 740;
                }
                if (start == 0 && line == 0) {
                    p->font("Helvetica-Bold", 11).text(54, y, form.label);
                    y -= leading;
                }
                // Each character in a cell of its own, so that wide and narrow ones line up.
                std::string row = "BT /" + font + " " + num(size) + " Tf ";
                for (size_t i = line; i < std::min(count, line + perLine); ++i) {
                    row += "1 0 0 1 " + num(54 + 18.0 * static_cast<double>(i - line)) + " " + num(y) + " Tm <" +
                           hex4(static_cast<char32_t>(32 + i)).substr(2) + "> Tj ";
                }
                p->raw(row + "ET");
                y -= leading;
            }
        }
        y -= 8;
    }
}

// The characters of UTF-8 text. The samples are written in the source as
// they should read; this is where they become character codes.
std::u32string characters(const std::string& utf8) {
    std::u32string out;
    for (size_t i = 0; i < utf8.size();) {
        const unsigned char lead = static_cast<unsigned char>(utf8[i]);
        const int more = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC0 ? 1 : 0;
        char32_t c = more == 0 ? lead : lead & (0x3F >> more);
        for (int k = 1; k <= more && i + static_cast<size_t>(k) < utf8.size(); ++k) {
            c = (c << 6) | (static_cast<unsigned char>(utf8[i + static_cast<size_t>(k)]) & 0x3F);
        }
        out += c;
        i += static_cast<size_t>(more) + 1;
    }
    return out;
}

// A simple font's 256 glyph names, to write text in and to describe to a file.
struct Codes {
    std::string names[256];
    std::string differences;   // what /Differences has to say, when the font was added to

    explicit Codes(const char* const* base) {
        for (int c = 0; c < 256; ++c) names[c] = base && base[c] ? base[c] : "";
    }

    // The code of a character, giving it a free code when it has none.
    int codeOf(char32_t character) {
        for (int c = 32; c < 256; ++c) {
            if (!names[c].empty() && minipdf::pdf::glyphNameToUnicode(names[c]) == character) return c;
        }
        const char* name = minipdf::font::standardGlyphName(character);
        for (int c = 128; c < 256 && name; ++c) {
            if (!names[c].empty()) continue;
            names[c] = name;
            differences += " " + std::to_string(c) + " /" + name;
            return c;
        }
        return '?';
    }

    std::string bytes(const std::string& utf8) {
        std::string out;
        for (char32_t c : characters(utf8)) out += static_cast<char>(codeOf(c));
        return out;
    }
};

std::string hex2(int v) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "%02X", v & 0xFF);
    return buf;
}

// One page that uses everything a simple font's text can use.
void textSample(Writer& w) {
    using minipdf::pdf::baseEncoding;
    w.setInfo("minipdf text sample", "mkpdf");
    Page& p = w.addPage();
    const double left = 54, sample = 168;
    auto heading = [&](double y, const std::string& title) {
        p.color(0, 0, 0).font("Helvetica-Bold", 10).text(left, y, title);
    };
    auto label = [&](double y, const std::string& text) {
        p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(left, y, text);
        p.color(0, 0, 0);
    };
    Codes win(baseEncoding("WinAnsiEncoding"));

    p.font("Helvetica-Bold", 19).text(left, 744, "Text: spacing, render modes, fonts and encodings");

    // The text state. Each line is written with the operators its label names.
    heading(718, "Spacing and position");
    p.font("Helvetica", 11);
    const std::string f = p.fontName();
    double y = 702;
    auto line = [&](const std::string& what, const std::string& operators) {
        label(y, what);
        p.raw("q 0 g BT /" + f + " 11 Tf " + num(sample) + " " + num(y) + " Td " + operators + " ET Q");
        y -= 15;
    };
    line("Tc  character spacing", "(Normal, ) Tj 1.5 Tc (spread by 1.5 points, ) Tj -0.4 Tc (drawn together by 0.4) Tj 0 Tc");
    line("Tw  word spacing", "5 Tw (Five points more between the words) Tj 0 Tw");
    line("Tz  horizontal scaling", "60 Tz (Narrow at 60%, ) Tj 100 Tz (normal, ) Tj 150 Tz (wide at 150%) Tj 100 Tz");
    line("Ts  rise", "(E = mc) Tj 4 Ts /" + f + " 7 Tf (2) Tj 0 Ts /" + f + " 11 Tf ( and H) Tj -2.5 Ts /" + f +
                         " 7 Tf (2) Tj 0 Ts /" + f + " 11 Tf (O, set with rise) Tj");
    line("TJ  kerning", "[(A) 120 (W) 120 (A) 95 (Y) 60 (, ) (T) 110 (o) 20 (, ) (V) 90 (A) 60 (, kerned by TJ; ) (AWAY, To, VA, not)] TJ");
    line("Tc  a letter-spaced heading", "3 Tc (LETTER-SPACED WITH TC) Tj 0 Tc");
    line("TJ  the same, letter by letter",
         "[(L) -280 (E) -280 (T) -280 (T) -280 (E) -280 (R) -280 (S) -900 (M) -280 (O) -280 (V) -280 (E) -280 (D) -900 "
         "(B) -280 (Y) -900 (T) -280 (J)] TJ");

    // The eight render modes.
    heading(y - 8, "Render modes");
    y -= 42;
    const std::string bold = p.font("Helvetica-Bold", 30).fontName();
    const char* const paints[] = {"Fill", "Line", "Both", "None"};
    const char* const says[] = {"0  fill", "1  outline", "2  fill and outline", "3  neither (invisible)",
                                "4  fill, and clip", "5  outline, and clip", "6  both, and clip", "7  clip only"};
    std::string row = "0.16 0.38 0.75 rg 0.8 0.15 0.1 RG 0.9 w BT /" + bold + " 30 Tf " + num(left) + " " + num(y) + " Td";
    for (int mode = 0; mode < 4; ++mode) row += " " + std::to_string(mode) + " Tr (" + paints[mode] + ") Tj 132 0 Td";
    p.raw("q " + row + " ET Q");
    for (int mode = 0; mode < 4; ++mode) {
        p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(left + 132 * mode, y - 12, says[mode]);
    }
    p.color(0, 0, 0);
    y -= 58;
    // The clipping modes: the four words are the shape, and the small text
    // drawn across them afterwards shows only where it falls inside it.
    row = "q 0.78 0.86 0.97 rg 0.8 0.15 0.1 RG 0.9 w BT /" + bold + " 30 Tf " + num(left) + " " + num(y) + " Td";
    for (int mode = 4; mode < 8; ++mode) row += " " + std::to_string(mode) + " Tr (Clip) Tj 132 0 Td";
    const std::string small = p.font("Helvetica", 6).fontName();
    const char* const filler[] = {
        "This small text is drawn across the whole row after the four words. It is clipped to their letters, so it shows "
        "only where it falls inside a letter and nowhere else.",
        "The first word is filled as well, the second outlined, the third both, and the fourth is neither: there the "
        "small text is all there is to see of the letters.",
        "Render modes four to seven add the glyphs to the clipping path at the end of the text object, and the clip "
        "lasts until the graphics state is restored.",
        "A viewer that ignored the clip would print these five lines in full, straight across the page from the left "
        "margin to the right, and through the gaps between the words.",
        "The descenders need a line of their own down here: the p of each word reaches below the baseline, and this is "
        "the text that shows inside it.",
    };
    // The mode goes back to filling between the text objects: inside one, it
    // may not leave the clipping modes once it is in them.
    row += " ET 0 Tr 0.1 0.3 0.12 rg BT /" + small + " 6 Tf";
    for (int i = 0; i < 5; ++i) {
        // Word spacing stretches each line to the width of the row.
        const std::string text = filler[i];
        const double spaces = static_cast<double>(std::count(text.begin(), text.end(), ' '));
        row += " " + num((3 * 132 + 68 - p.textWidth(text)) / spaces) + " Tw 1 0 0 1 " + num(left - 2) + " " +
               num(y + 18.5 - 6.2 * i) + " Tm (" + text + ") Tj";
    }
    p.raw(row + " 0 Tw ET Q");
    for (int mode = 4; mode < 8; ++mode) {
        p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(left + 132 * (mode - 4), y - 14, says[mode]);
    }
    p.color(0, 0, 0);
    y -= 38;

    // The 14 standard fonts, with nothing but their names in the file.
    heading(y, "The 14 standard fonts");
    y -= 15;
    const char* const fonts[] = {"Helvetica", "Helvetica-Bold", "Helvetica-Oblique", "Helvetica-BoldOblique",
                                 "Times-Roman", "Times-Bold", "Times-Italic", "Times-BoldItalic",
                                 "Courier", "Courier-Bold", "Courier-Oblique", "Courier-BoldOblique"};
    for (const char* name : fonts) {
        label(y, name);
        p.font(name, 10).text(sample, y, win.bytes("Sphinx of black quartz, judge my vow: 0123456789 “fjord” – ½ €"));
        y -= 13;
    }
    label(y, "Symbol");
    p.font("Symbol", 10).text(sample, y, "abgdezhqiklmnxoprstufcyw  ABGDEZHQIKLMNXOPRSTUFCYW  \256 \245 \271 \243 \345");
    y -= 13;
    label(y, "ZapfDingbats");
    p.font("ZapfDingbats", 10).text(sample, y, "!\"#$%&'()*+,-./0123456789");
    y -= 24;

    // The same sentence in three encodings: different bytes, the same text.
    heading(y, "Encodings");
    y -= 15;
    const std::string sentence = "Crème brûlée, façade, Ærøskøbing, Zürich, ¿Señor?, “quoted” – ‰ ƒ";
    label(y, "WinAnsiEncoding");
    p.font("Times-Roman", 11).text(sample, y, win.bytes(sentence));
    y -= 14;
    Codes mac(baseEncoding("MacRomanEncoding"));
    label(y, "MacRomanEncoding");
    p.fontResource(w.addFont("/Subtype /Type1 /BaseFont /Times-Roman /Encoding /MacRomanEncoding"), 11)
        .text(sample, y, mac.bytes(sentence));
    y -= 14;
    // The font's own encoding has no accented letters; /Differences puts
    // the ones the sentence needs on free codes.
    Codes own(baseEncoding("StandardEncoding"));
    const std::string ownBytes = own.bytes(sentence);
    label(y, "its own, with /Differences");
    p.fontResource(w.addFont("/Subtype /Type1 /BaseFont /Times-Roman /Encoding << /Type /Encoding /Differences [" +
                             own.differences + " ] >>"), 11)
        .text(sample, y, ownBytes);
    y -= 14;
    Codes more(baseEncoding("WinAnsiEncoding"));
    more.names[128] = more.names[130] = more.names[131] = "";   // free codes for letters WinAnsi lacks
    for (int c = 132; c < 160; ++c) more.names[c] = "";
    const std::string moreBytes = more.bytes("Łódź, Dvořák, Čapek, Győr, İstanbul, Gdańsk, Kroměříž");
    label(y, "WinAnsi, with /Differences");
    p.fontResource(w.addFont("/Subtype /Type1 /BaseFont /Times-Roman /Encoding << /Type /Encoding /BaseEncoding "
                             "/WinAnsiEncoding /Differences [" + more.differences + " ] >>"), 11)
        .text(sample, y, moreBytes);
    y -= 24;

    // ToUnicode maps say what text the codes stand for when the glyph names do not.
    heading(y, "ToUnicode maps");
    y -= 15;
    const std::string cmapHead = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n/CMapName /Sample def\n"
                                 "/CMapType 2 def\n1 begincodespacerange\n<00> <FF>\nendcodespacerange\n";
    const std::string cmapTail = "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
    {
        // Ligatures: the glyphs are fi and fl, the text is the letters.
        Codes ligatures(baseEncoding("WinAnsiEncoding"));
        ligatures.names[1] = "fi";
        ligatures.names[2] = "fl";
        const std::string map = cmapHead + "2 beginbfchar\n<01> <00660069>\n<02> <0066006C>\nendbfchar\n"
                                           "1 beginbfrange\n<20> <7E> <0020>\nendbfrange\n" + cmapTail;
        label(y, "fi and fl ligatures as letters");
        p.fontResource(w.addFont("/Subtype /Type1 /BaseFont /Times-Roman /Encoding << /Type /Encoding /BaseEncoding "
                                 "/WinAnsiEncoding /Differences [1 /fi /fl] >>", map), 11)
            .text(sample, y, "The \001rst \002ight: \001ve \002oors, a \001ne \002ourish");
        y -= 14;
    }
    {
        // A font as programs embed them: the glyphs are called g1, g2, ...,
        // which says nothing, and only the map knows the text.
        const std::u32string text = characters("Eĥoŝanĝo ĉiuĵaŭde: glyph names g1, g2, … say nothing");
        std::u32string distinct;
        for (char32_t c : text) {
            if (distinct.find(c) == std::u32string::npos) distinct += c;
        }
        std::string differences = "33", widths, map = cmapHead + std::to_string(distinct.size()) + " beginbfchar\n", bytes;
        for (size_t i = 0; i < distinct.size(); ++i) {
            differences += " /g" + std::to_string(i + 1);
            const char* name = minipdf::font::standardGlyphName(distinct[i]);
            const double width = name ? minipdf::font::standardGlyphWidth(minipdf::font::StandardFont::Helvetica, name) : -1;
            widths += num(width >= 0 ? width : 556) + " ";
            map += "<" + hex2(static_cast<int>(33 + i)) + "> <" + hex4(distinct[i]) + ">\n";
        }
        map += "endbfchar\n" + cmapTail;
        for (char32_t c : text) bytes += static_cast<char>(33 + distinct.find(c));
        label(y, "glyphs named g1, g2, ...");
        p.fontResource(w.addFont("/Subtype /Type1 /BaseFont /ABCDEF+Sample-Regular /FirstChar 33 /LastChar " +
                                 std::to_string(32 + distinct.size()) + " /Widths [" + widths +
                                 "] /FontDescriptor << /Type /FontDescriptor /FontName /ABCDEF+Sample-Regular /Flags 4 >> "
                                 "/Encoding << /Type /Encoding /Differences [" + differences + "] >>", map), 11)
            .text(sample, y, bytes);
        y -= 14;
    }
    p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).textCentered(306, 36, "written by mkpdf text");
}

// A composite font in the making. Text is turned into two-byte codes for it;
// each character gets a CID by the font's way of numbering, and the font
// keeps the width and the text of each CID, to write its /W array and its
// /ToUnicode map from at the end.
class CidFont {
public:
    // How the CIDs are given out.
    enum class Numbering {
        Glyphs,    // as a TrueType font numbers its glyphs: space is 3, A is 36; others from 200
        InOrder,   // from `start`, in the order the text first uses them
        Unicode,   // the character's own number
    };
    // How the /ToUnicode map is written.
    enum class Map {
        Chars,     // every code in a bfchar list
        Ranges,    // runs of codes whose characters count up as bfrange, the rest as bfchar
        Arrays,    // runs of codes as bfrange with an array of destinations
        None,      // the font has no map
    };

    CidFont(std::string baseFont, Numbering numbering, minipdf::font::StandardFont metrics, int start = 1)
        : baseFont_(std::move(baseFont)), numbering_(numbering), metrics_(metrics), next_(start) {}

    int flags = 4;
    bool fixedPitch = false;       // every character 600 wide, given by /DW alone
    bool lettersForLigatures = false;   // the map gives fi and fl as their letters
    Map map = Map::Ranges;
    std::string encoding = "/Identity-H";   // or /Identity-V
    std::string moreCidEntries;             // /DW2, /W2
    // Codes whose CID is not their own number: the font then gets a CMap
    // named `cmapName` that builds on Identity-H and moves them.
    std::map<int, int> moved;
    std::string cmapName;

    int cidOf(char32_t character) {
        for (const auto& [cid, entry] : used_) {
            if (entry.character == character) return cid;
        }
        int cid;
        if (numbering_ == Numbering::Unicode && character <= 0xFFFF) {
            cid = static_cast<int>(character);
        } else if (numbering_ == Numbering::Glyphs && character >= 32 && character < 127) {
            cid = static_cast<int>(character) - 29;
        } else {
            if (numbering_ == Numbering::Glyphs && next_ < 200) next_ = 200;
            while (used_.count(next_)) ++next_;
            cid = next_++;
        }
        Entry entry;
        entry.character = character;
        entry.text = std::u32string(1, character);
        if (lettersForLigatures && character == 0xFB01) entry.text = U"fi";
        if (lettersForLigatures && character == 0xFB02) entry.text = U"fl";
        const char* name = minipdf::font::standardGlyphName(character);
        const double known = name ? minipdf::font::standardGlyphWidth(metrics_, name) : -1;
        const double drawn = minipdf::font::builtinAdvance(character);
        entry.width = fixedPitch ? 600 : known >= 0 ? known : drawn > 0 ? drawn : 1000;
        used_[cid] = entry;
        return cid;
    }

    // The codes of a text as a hexadecimal string operand.
    std::string hex(const std::string& utf8) {
        std::string out = "<";
        for (char32_t c : characters(utf8)) out += hex4(static_cast<char32_t>(cidOf(c)));
        return out + ">";
    }

    // Gives characters another width than their metrics say.
    void setWidth(const std::u32string& text, double width) {
        for (char32_t c : text) used_[cidOf(c)].width = width;
    }

    // Changes how the CIDs of characters not seen yet are given out.
    void setNumbering(Numbering numbering, int start) {
        numbering_ = numbering;
        next_ = start;
    }

    // The same as a literal string, with the bytes that need it escaped.
    std::string literal(const std::string& utf8) {
        std::string bytes;
        for (char32_t c : characters(utf8)) {
            const int cid = cidOf(c);
            bytes += static_cast<char>(cid >> 8);
            bytes += static_cast<char>(cid & 0xFF);
        }
        std::string out = "(";
        for (char ch : bytes) {
            const unsigned char b = static_cast<unsigned char>(ch);
            char buf[8];
            if (b == '(' || b == ')' || b == '\\') out += std::string("\\") + ch;
            else if (b < 32 || b > 126) out += (std::snprintf(buf, sizeof buf, "\\%03o", b), buf);
            else out += ch;
        }
        return out + ")";
    }

    // Width of a text in thousandths of an em.
    double width(const std::string& utf8) {
        double total = 0;
        for (char32_t c : characters(utf8)) total += used_[cidOf(c)].width;
        return total;
    }

    // /DW and /W. The default is the width most CIDs have; the others are
    // listed, a run of three or more alike as "first last width" and the
    // rest as "first [widths]".
    std::string widthEntries() const {
        std::map<double, int> count;
        std::map<int, double> widthOfCid;   // by the CID each code ends up as
        for (const auto& [code, entry] : used_) {
            const auto to = moved.find(code);
            widthOfCid[to == moved.end() ? code : to->second] = entry.width;
            ++count[entry.width];
        }
        double usual = 1000;
        int most = 0;
        for (const auto& [width, n] : count) {
            if (n > most) {
                most = n;
                usual = width;
            }
        }
        std::vector<std::pair<int, double>> listed;
        for (const auto& [cid, width] : widthOfCid) {
            if (width != usual) listed.push_back({cid, width});
        }
        std::string w;
        for (size_t i = 0; i < listed.size();) {
            size_t alike = i + 1;
            while (alike < listed.size() && listed[alike].first == listed[alike - 1].first + 1 &&
                   listed[alike].second == listed[i].second) {
                ++alike;
            }
            if (alike - i >= 3) {
                w += std::to_string(listed[i].first) + " " + std::to_string(listed[alike - 1].first) + " " +
                     num(listed[i].second) + " ";
                i = alike;
                continue;
            }
            w += std::to_string(listed[i].first) + " [";
            size_t j = i;
            for (; j < listed.size() && (j == i || listed[j].first == listed[j - 1].first + 1); ++j) {
                // A run of equal widths further on is left for the other form.
                if (j > i && j + 2 < listed.size() && listed[j + 1].first == listed[j].first + 1 &&
                    listed[j + 2].first == listed[j].first + 2 && listed[j + 1].second == listed[j].second &&
                    listed[j + 2].second == listed[j].second) {
                    break;
                }
                w += (j == i ? "" : " ") + num(listed[j].second);
            }
            w += "] ";
            i = j;
        }
        return "/DW " + num(usual) + (w.empty() ? "" : " /W [" + w + "]");
    }

    // The text of the /ToUnicode CMap.
    std::string toUnicode() const {
        if (map == Map::None) return "";
        std::vector<std::pair<int, std::u32string>> all;
        for (const auto& [cid, entry] : used_) all.push_back({cid, entry.text});
        auto utf16 = [](const std::u32string& text) {
            std::string out;
            for (char32_t c : text) {
                if (c > 0xFFFF) out += hex4(0xD800 + ((c - 0x10000) >> 10)) + hex4(0xDC00 + ((c - 0x10000) & 0x3FF));
                else out += hex4(c);
            }
            return out;
        };
        std::vector<std::string> chars, ranges;
        for (size_t i = 0; i < all.size();) {
            // A run of codes one after another that share their first byte,
            // as a range has to; for Ranges, their characters count up too.
            size_t end = i + 1;
            while (map != Map::Chars && end < all.size() && all[end].first == all[end - 1].first + 1 &&
                   (all[end].first >> 8) == (all[i].first >> 8) && end - i < 100 &&
                   (map == Map::Arrays || (all[end].second.size() == 1 && all[end - 1].second.size() == 1 &&
                                           all[end].second[0] == all[end - 1].second[0] + 1 && all[end].second[0] <= 0xFFFF))) {
                ++end;
            }
            if (end - i < 2) {
                chars.push_back("<" + hex4(static_cast<char32_t>(all[i].first)) + "> <" + utf16(all[i].second) + ">");
                ++i;
                continue;
            }
            std::string range = "<" + hex4(static_cast<char32_t>(all[i].first)) + "> <" +
                                hex4(static_cast<char32_t>(all[end - 1].first)) + "> ";
            if (map == Map::Arrays) {
                range += "[";
                for (size_t j = i; j < end; ++j) range += (j == i ? "<" : " <") + utf16(all[j].second) + ">";
                range += "]";
            } else {
                range += "<" + utf16(all[i].second) + ">";
            }
            ranges.push_back(range);
            i = end;
        }
        std::string out = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n"
                          "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
                          "/CMapName /Adobe-Identity-UCS def\n/CMapType 2 def\n"
                          "1 begincodespacerange\n<0000> <FFFF>\nendcodespacerange\n";
        // A list holds at most 100 entries.
        auto lists = [&](const std::vector<std::string>& entries, const char* kind) {
            for (size_t i = 0; i < entries.size(); i += 100) {
                const size_t n = std::min<size_t>(100, entries.size() - i);
                out += std::to_string(n) + " begin" + kind + "\n";
                for (size_t j = i; j < i + n; ++j) out += entries[j] + "\n";
                out += std::string("end") + kind + "\n";
            }
        };
        lists(chars, "bfchar");
        lists(ranges, "bfrange");
        return out + "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
    }

    // Adds the font to the file as it stands: call it after the last text
    // has been turned into codes. Returns the resource name.
    std::string addTo(Writer& w) const {
        pdfwriter::CompositeFont font;
        font.baseFont = baseFont_;
        font.flags = flags;
        font.encoding = encoding;
        font.cidEntries = widthEntries() + (moreCidEntries.empty() ? "" : " " + moreCidEntries);
        font.toUnicode = toUnicode();
        if (!moved.empty()) {
            font.cmapName = cmapName;
            font.baseCMapName = "Identity-H";
            font.cmap = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n/Identity-H usecmap\n"
                        "/CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> def\n/CMapName /" +
                        cmapName + " def\n/CMapType 1 def\n" + std::to_string(moved.size()) + " begincidchar\n";
            for (const auto& [code, cid] : moved) {
                font.cmap += "<" + hex4(static_cast<char32_t>(code)) + "> " + std::to_string(cid) + "\n";
            }
            font.cmap += "endcidchar\nendcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
        }
        return w.addFont(font);
    }

private:
    struct Entry {
        char32_t character = 0;
        std::u32string text;
        double width = 0;
    };
    std::string baseFont_;
    Numbering numbering_;
    minipdf::font::StandardFont metrics_;
    int next_;
    std::map<int, Entry> used_;
};

// What `mkpdf composite` leaves out of its fonts on purpose.
enum class Maps { Sound, Missing };

// One page set in composite fonts: two-byte codes read by Identity-H, widths
// from /W and /DW, and the text from ToUnicode maps of every form.
void compositeSample(Writer& w, Maps maps = Maps::Sound) {
    using minipdf::font::StandardFont;
    using Numbering = CidFont::Numbering;
    w.setInfo("minipdf composite font sample", "mkpdf");
    Page& p = w.addPage();
    const double left = 54, sample = 196;
    auto heading = [&](double y, const std::string& title) {
        p.color(0, 0, 0).font("Helvetica-Bold", 10).text(left, y, title);
    };
    auto label = [&](double y, const std::string& text) {
        p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(left, y, text);
        p.color(0, 0, 0);
    };
    auto add = [&](CidFont& font) {
        if (maps == Maps::Missing) font.map = CidFont::Map::None;
        return font.addTo(w);
    };
    double y = 0;
    // A line of the page: its label, then the operators that show the sample.
    auto line = [&](const std::string& what, const std::string& font, double size, const std::string& operators) {
        label(y, what);
        p.raw("q 0 g BT /" + font + " " + num(size) + " Tf " + num(sample) + " " + num(y) + " Td " + operators + " ET Q");
        y -= 15;
    };

    p.font("Helvetica-Bold", 19).text(left, 744, "Composite fonts: two-byte codes, /W and ToUnicode");
    p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5)
        .text(left, 730, "The labels on the left are in a standard font. Every sample on the right is in a Type0 font with "
                         "/Identity-H, and no font program in the file.");

    // How the CIDs are numbered, and the two forms of /W.
    heading(706, "Codes and widths");
    y = 690;
    {
        CidFont font("AAAAAA+Sample-Regular", Numbering::Glyphs, StandardFont::Helvetica);
        const std::string text = font.hex("Sphinx of black quartz, judge my vow: 0123456789");
        const std::string escaped = font.literal("The same codes as a (literal) string: A is \\000$");
        const std::string name = add(font);
        line("CIDs as a TrueType font numbers glyphs", name, 11, text + " Tj");
        line("a literal string in place of <hex>", name, 11, escaped + " Tj");
    }
    {
        CidFont font("AAAAAB+Sample-Bold", Numbering::InOrder, StandardFont::HelveticaBold);
        font.map = CidFont::Map::Chars;
        const std::string text = font.hex("Pack my box with five dozen liquor jugs");
        line("a subset: CIDs 1, 2, 3 ... as first used", add(font), 11, text + " Tj");
    }
    {
        CidFont font("AAAAAC+Sample-Italic", Numbering::Unicode, StandardFont::HelveticaOblique);
        font.flags = 4 | 64;
        const std::string text = font.hex("How vexingly quick daft zebras jump!");
        line("each CID its character's number", add(font), 11, text + " Tj");
    }
    {
        CidFont font("AAAAAD+SampleMono-Regular", Numbering::Glyphs, StandardFont::Courier);
        font.flags = 4 | 1;
        font.fixedPitch = true;
        const std::string text = font.hex("/DW 600 and no /W: iiii WWWW 0123");
        line("fixed pitch, from /DW alone", add(font), 11, text + " Tj");
    }

    // The text state, which counts characters and not bytes.
    y -= 9;
    heading(y, "Text state");
    y -= 16;
    {
        CidFont font("AAAAAE+Sample-Regular", Numbering::InOrder, StandardFont::Helvetica, 0x00F0);
        auto t = [&](const std::string& text) { return font.hex(text); };
        const std::string tc = t("Normal, ") + " Tj 1.5 Tc " + t("spread by 1.5 points, ") + " Tj -0.4 Tc " +
                               t("drawn together by 0.4") + " Tj 0 Tc";
        const std::string tw = "5 Tw " + t("Word spacing is for one-byte spaces: these stay put") + " Tj 0 Tw";
        const std::string tz = "60 Tz " + t("Narrow at 60%, ") + " Tj 100 Tz " + t("normal, ") + " Tj 150 Tz " +
                               t("wide at 150%") + " Tj 100 Tz";
        const std::string tj = "[" + t("A") + " 120 " + t("W") + " 120 " + t("A") + " 95 " + t("Y") + " 60 " + t(", ") +
                               t("T") + " 110 " + t("o") + " 20 " + t(", ") + t("V") + " 90 " + t("A") + " 60 " +
                               t(", kerned by TJ; ") + t("AWAY, To, VA, not") + "] TJ";
        const std::string spaced = "[" + t("L") + " -280 " + t("E") + " -280 " + t("T") + " -280 " + t("T") + " -280 " +
                                   t("E") + " -280 " + t("R") + " -280 " + t("S") + " -900 " + t("M") + " -280 " + t("O") +
                                   " -280 " + t("V") + " -280 " + t("E") + " -280 " + t("D") + " -900 " + t("B") + " -280 " +
                                   t("Y") + " -900 " + t("T") + " -280 " + t("J") + "] TJ";
        const std::string e = t("E = mc"), two = t("2"), h = t(" and H"), o = t("O, set with rise");
        const std::string outline = "0.16 0.38 0.75 rg 0.8 0.15 0.1 RG 0.7 w 0 Tr " + t("Fill ") + " Tj 1 Tr " + t("Line ") +
                                    " Tj 2 Tr " + t("Both") + " Tj 0 Tr";
        const std::string name = add(font);
        const std::string ts = e + " Tj 4 Ts /" + name + " 7 Tf " + two + " Tj 0 Ts /" + name + " 11 Tf " + h +
                               " Tj -2.5 Ts /" + name + " 7 Tf " + two + " Tj 0 Ts /" + name + " 11 Tf " + o + " Tj";
        line("Tc  character spacing", name, 11, tc);
        line("Tw  word spacing", name, 11, tw);
        line("Tz  horizontal scaling", name, 11, tz);
        line("Ts  rise", name, 11, ts);
        line("TJ  kerning", name, 11, tj);
        line("TJ  letter by letter", name, 11, spaced);
        y -= 12;
        line("Tr  render modes 0, 1 and 2", name, 24, outline);
        y -= 3;
    }

    // What the codes stand for. Nothing but the map says: the CIDs of these
    // fonts are numbers the samples made up.
    y -= 9;
    heading(y, "ToUnicode maps");
    y -= 16;
    {
        CidFont font("AAAAAF+Sample-Regular", Numbering::InOrder, StandardFont::Helvetica, 0x0101);
        font.map = CidFont::Map::Chars;
        const std::string text = font.hex("Crème brûlée, façade, Ærøskøbing, Zürich, Łódź, Dvořák, Győr");
        line("bfchar: one entry for each code", add(font), 11, text + " Tj");
    }
    {
        // The alphabets get CIDs in their own order, so that one range maps
        // each of them; they are then used in any order.
        CidFont font("AAAAAG+Sample-Regular", Numbering::InOrder, StandardFont::Helvetica, 0x0210);
        font.map = CidFont::Map::Ranges;
        font.hex("αβγδεζηθικλμνξοπρςστυφχψω");
        font.hex("ΑΒΓΔΕΖΗΘΙΚΛΜΝΞΟΠΡ");
        font.hex("ΣΤΥΦΧΨΩ");
        const std::string text = font.hex("ΑΒΓΔΕΖΗΘΙΚΛΜΝΞΟΠΡΣΤΥΦΧΨΩ αβγδεζηθικλμνξοπρστυφχψω, λογος");
        line("bfrange: a run of codes, counting up", add(font), 11, text + " Tj");
    }
    {
        CidFont font("AAAAAH+Sample-Regular", Numbering::InOrder, StandardFont::Helvetica, 0x1FF8);
        font.map = CidFont::Map::Arrays;
        const std::string text = font.hex("∑ ∏ ∫ √ ∞ ≈ ≠ ≤ ≥ ± × ÷ → ← ↑ ↓ ↔");
        line("bfrange with an array of texts", add(font), 11, text + " Tj");
    }
    {
        CidFont font("AAAAAI+Sample-Regular", Numbering::InOrder, StandardFont::Helvetica, 0x0003);
        font.lettersForLigatures = true;
        // Each ligature is kerned a little towards the letter after it.
        std::string tj = "[";
        for (const char* piece : {"The ﬁ", "rst ﬂ", "ight: ﬁ", "ve ﬂ", "oors, a ﬁ", "ne ﬂ"}) tj += font.hex(piece) + " 15 ";
        tj += font.hex("ourish") + "] TJ";
        line("one code, several letters: fi and fl", add(font), 11, tj);
    }
    {
        CidFont font("AAAAAJ+Sample-Regular", Numbering::InOrder, StandardFont::Helvetica, 0x7FF0);
        font.map = CidFont::Map::Chars;
        const std::string tj = "[" + font.hex("Beyond U+FFFF, as two UTF-16 units: 𝄞") + " -278 " + font.hex("𝛑") + " -278 " +
                               font.hex("😀") + "] TJ";
        line("characters outside the first plane", add(font), 11, tj);
    }
    {
        CidFont font("AAAAAK+Sample-Regular", Numbering::InOrder, StandardFont::Helvetica, 0x9FF0);
        const std::string text = font.hex("Привет, мир · 日本語のテキスト · 한국어");
        line("scripts the built-in font cannot draw", add(font), 11, text + " Tj");
        label(y + 3, "(boxes on the page; the text is still read from the map)");
        y -= 8;
    }

    // Running text as word processors write it: word spacing does nothing
    // for two-byte codes, so lines are filled out with numbers in TJ arrays.
    y -= 12;
    heading(y, "Running text");
    y -= 16;
    {
        CidFont font("AAAAAL+Sample-Regular", Numbering::Glyphs, StandardFont::Helvetica);
        const double size = 10, measure = 362;
        // The words of each line, and what has to be added at each gap to
        // fill the measure, in thousandths of an em.
        struct Line {
            std::vector<std::string> words;
            double extra = 0;
        };
        std::vector<Line> lines;
        auto breakLines = [&](const std::string& text) {
            std::vector<Line> out(1);
            double used = 0;
            std::string word;
            auto flush = [&] {
                if (word.empty()) return;
                const double w = font.width(word), space = font.width(" ");
                if (!out.back().words.empty() && (used + space + w) / 1000 * size > measure) {
                    out.back().extra = (measure / size * 1000 - used) / static_cast<double>(out.back().words.size() - 1);
                    out.push_back(Line());
                    used = 0;
                }
                used += (out.back().words.empty() ? 0 : space) + w;
                out.back().words.push_back(word);
                word.clear();
            };
            for (char c : text) {
                if (c == ' ') flush();
                else word += c;
            }
            flush();
            return out;
        };
        const std::vector<Line> spaced = breakLines(filler(1, 5));
        const std::vector<Line> bare = breakLines(filler(4, 5));
        std::vector<std::string> first, second;
        for (const Line& l : spaced) {
            // A space character after each word, and the rest of the gap as a number.
            std::string tj = "[";
            for (size_t i = 0; i < l.words.size(); ++i) {
                tj += font.hex(l.words[i] + (i + 1 < l.words.size() ? " " : ""));
                if (i + 1 < l.words.size() && l.extra != 0) tj += " " + num(-std::round(l.extra)) + " ";
            }
            first.push_back(tj + "] TJ");
        }
        for (const Line& l : bare) {
            // No space characters at all: the whole gap is a number.
            std::string tj = "[";
            for (size_t i = 0; i < l.words.size(); ++i) {
                tj += font.hex(l.words[i]);
                if (i + 1 < l.words.size()) tj += " " + num(-std::round(font.width(" ") + l.extra)) + " ";
            }
            second.push_back(tj + "] TJ");
        }
        const std::string name = add(font);
        auto paragraph = [&](const std::string& what, const std::vector<std::string>& tjs) {
            label(y, what);
            std::string all = num(size + 3) + " TL";
            for (size_t i = 0; i < tjs.size(); ++i) all += (i ? " T* " : " ") + tjs[i];
            p.raw("q 0 g BT /" + name + " " + num(size) + " Tf " + num(sample) + " " + num(y) + " Td " + all + " ET Q");
            y -= (size + 3) * static_cast<double>(tjs.size()) + 8;
        };
        paragraph("justified: a space, then a TJ number", first);
        paragraph("justified: TJ numbers and no spaces", second);
    }
    p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).textCentered(306, 36, "written by mkpdf composite");
}

// A composite font with a CMap of its own in the making, where codes have
// different lengths, as in the encodings of East Asian text: one byte for
// ASCII, two for most other characters and four for some.
//   one byte    <20> to <7E>, the ASCII character itself; CIDs 1 to 95
//   two bytes   from <8140>, in the order first used; CIDs from 200
//   four bytes  from <A0A1A1A1>, for the characters named; CIDs from 400
// Bytes <00> to <1F> are codes too, but the CMap gives them no CID, and the
// rest (<A1> to <FF>, a first byte <81> to <9F> with a second below <40>,
// and so on) are no codes at all.
class MixedFont {
public:
    MixedFont(std::string baseFont, std::string cmapName, minipdf::font::StandardFont metrics)
        : baseFont_(std::move(baseFont)), cmapName_(std::move(cmapName)), metrics_(metrics) {}

    int flags = 4;
    bool vertical = false;            // /WMode 1
    std::u32string fourByte;          // the characters that get four-byte codes
    // Write the one-byte part as a CMap of its own, which the font's CMap
    // builds on with usecmap.
    bool builtOnBase = false;
    // Put bytes that are no code into every string, to see them passed over.
    bool spoiled = false;
    bool withMap = true;
    std::string moreCidEntries;       // /DW2, /W2

    // The codes of a text, as the bytes of a hexadecimal string operand.
    std::string hex(const std::string& utf8) {
        std::string out = "<";
        int count = 0;
        for (char32_t c : characters(utf8)) {
            const Entry& e = entryOf(c);
            char buf[16];
            std::snprintf(buf, sizeof buf, e.bytes == 1 ? "%02X" : e.bytes == 2 ? "%04X" : "%08X", static_cast<unsigned>(e.code));
            out += buf;
            ++count;
            if (!spoiled) continue;
            if (count == 3) out += "FF";      // in no code range
            if (count == 6) out += "8120";    // starts like a two-byte code and is none
            if (count == 9) out += "05";      // a code, but one without a CID
        }
        if (spoiled) out += "81";             // half a code at the end
        return out + ">";
    }

    double width(const std::string& utf8) {
        double total = 0;
        for (char32_t c : characters(utf8)) total += entryOf(c).width;
        return total;
    }

    int cidOf(char32_t character) { return entryOf(character).cid; }

    std::string addTo(Writer& w) const {
        const std::string head = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n";
        const std::string system = "/CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> def\n";
        const std::string tail = "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
        auto code = [](const Entry& e) {
            char buf[16];
            std::snprintf(buf, sizeof buf, e.bytes == 1 ? "<%02X>" : e.bytes == 2 ? "<%04X>" : "<%08X>", static_cast<unsigned>(e.code));
            return std::string(buf);
        };
        const Entry* lastTwo = nullptr;
        const Entry* lastFour = nullptr;
        for (const Entry& e : used_) {
            if (e.bytes == 2) lastTwo = &e;
            if (e.bytes == 4) lastFour = &e;
        }
        const std::string oneSpace = "<00> <80>\n", oneCids = "1 begincidrange\n<20> <7E> 1\nendcidrange\n";
        std::string spaces, cids;
        int spaceCount = 0, cidCount = 0;
        if (!builtOnBase) {
            spaces += oneSpace;
            cids += "<20> <7E> 1\n";
            ++spaceCount;
            ++cidCount;
        }
        spaces += "<8140> <9FFC>\n";
        ++spaceCount;
        if (lastTwo) {
            char buf[40];
            std::snprintf(buf, sizeof buf, "<8140> <%04X> 200\n", static_cast<unsigned>(lastTwo->code));
            cids += buf;
            ++cidCount;
        }
        if (lastFour) {
            spaces += "<A0A1A1A1> <A0A2FEFE>\n";
            ++spaceCount;
            char buf[48];
            std::snprintf(buf, sizeof buf, "<A0A1A1A1> <%08X> 400\n", static_cast<unsigned>(lastFour->code));
            cids += buf;
            ++cidCount;
        }

        pdfwriter::CompositeFont font;
        font.baseFont = baseFont_;
        font.flags = flags;
        font.cmapName = cmapName_;
        font.cmapVertical = vertical;
        font.cmap = head + (builtOnBase ? "/" + cmapName_ + "-Base usecmap\n" : "") + system + "/CMapName /" + cmapName_ +
                    " def\n/CMapType 1 def\n/WMode " + (vertical ? "1" : "0") + " def\n" + std::to_string(spaceCount) +
                    " begincodespacerange\n" + spaces + "endcodespacerange\n" +
                    (cidCount ? std::to_string(cidCount) + " begincidrange\n" + cids + "endcidrange\n" : "") + tail;
        if (builtOnBase) {
            font.baseCMapName = cmapName_ + "-Base";
            font.baseCMap = head + system + "/CMapName /" + font.baseCMapName + " def\n/CMapType 1 def\n/WMode 0 def\n"
                            "1 begincodespacerange\n" + oneSpace + "endcodespacerange\n" + oneCids + tail;
        }

        // The widths by CID: the usual one as /DW, the rest one by one.
        std::map<int, double> widths;
        std::map<double, int> count;
        for (const Entry& e : used_) {
            widths[e.cid] = e.width;
            ++count[e.width];
        }
        double usual = 1000;
        int most = 0;
        for (const auto& [width, n] : count) {
            if (n > most) {
                most = n;
                usual = width;
            }
        }
        std::string wArray;
        for (const auto& [cid, width] : widths) {
            if (width != usual) wArray += std::to_string(cid) + " [" + num(width) + "] ";
        }
        font.cidEntries = "/DW " + num(usual) + (wArray.empty() ? "" : " /W [" + wArray + "]") +
                          (moreCidEntries.empty() ? "" : " " + moreCidEntries);

        // The text of each code, with the code written at its own length.
        if (withMap) {
            std::string map = head + "/CMapName /" + cmapName_ + "-UCS def\n/CMapType 2 def\n" + std::to_string(spaceCount + (builtOnBase ? 1 : 0)) +
                              " begincodespacerange\n" + (builtOnBase ? oneSpace : "") + spaces + "endcodespacerange\n";
            for (size_t i = 0; i < used_.size(); i += 100) {
                const size_t n = std::min<size_t>(100, used_.size() - i);
                map += std::to_string(n) + " beginbfchar\n";
                for (size_t j = i; j < i + n; ++j) {
                    const char32_t c = used_[j].character;
                    map += code(used_[j]) + " <" +
                           (c > 0xFFFF ? hex4(0xD800 + ((c - 0x10000) >> 10)) + hex4(0xDC00 + ((c - 0x10000) & 0x3FF)) : hex4(c)) +
                           ">\n";
                }
                map += "endbfchar\n";
            }
            font.toUnicode = map + tail;
        }
        return w.addFont(font);
    }

private:
    struct Entry {
        char32_t character = 0;
        uint32_t code = 0;
        int bytes = 1;
        int cid = 0;
        double width = 0;
    };

    const Entry& entryOf(char32_t character) {
        for (const Entry& e : used_) {
            if (e.character == character) return e;
        }
        Entry e;
        e.character = character;
        if (character >= 0x20 && character <= 0x7E) {
            e.code = character;
            e.cid = static_cast<int>(character) - 31;
        } else if (fourByte.find(character) != std::u32string::npos) {
            e.bytes = 4;
            e.code = 0xA0A1A1A1u + static_cast<uint32_t>(fours_);
            e.cid = 400 + fours_++;
        } else {
            e.bytes = 2;
            e.code = 0x8140u + static_cast<uint32_t>(twos_);
            e.cid = 200 + twos_++;
        }
        const char* name = minipdf::font::standardGlyphName(character);
        const double known = name ? minipdf::font::standardGlyphWidth(metrics_, name) : -1;
        const double drawn = minipdf::font::builtinAdvance(character);
        e.width = known >= 0 ? known : drawn > 0 ? drawn : 1000;
        used_.push_back(e);
        return used_.back();
    }

    std::string baseFont_, cmapName_;
    minipdf::font::StandardFont metrics_;
    std::vector<Entry> used_;
    int twos_ = 0, fours_ = 0;
};

// What `mkpdf cmaps` does to its fonts on purpose.
enum class CodeFault { None, Spoiled };

// One page of the rest of what composite fonts do: CMaps in the file with
// codes of different lengths, CMaps that build on others, and text that
// runs down the page.
void cmapSample(Writer& w, CodeFault fault = CodeFault::None) {
    using minipdf::font::StandardFont;
    w.setInfo("minipdf CMap and vertical writing sample", "mkpdf");
    Page& p = w.addPage();
    const double left = 54, sample = 206;
    auto heading = [&](double y, const std::string& title) {
        p.color(0, 0, 0).font("Helvetica-Bold", 10).text(left, y, title);
    };
    auto label = [&](double x, double y, const std::string& text) {
        p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(x, y, text);
        p.color(0, 0, 0);
    };
    double y = 0;
    auto line = [&](const std::string& what, const std::string& font, const std::string& operators) {
        label(left, y, what);
        p.raw("q 0 g BT /" + font + " 11 Tf " + num(sample) + " " + num(y) + " Td " + operators + " ET Q");
        y -= 15;
    };

    p.font("Helvetica-Bold", 19).text(left, 744, "CMaps in the file, and text from top to bottom");
    label(left, 730, "Every sample is in a Type0 font with no font program in the file. The labels are in a standard font.");

    // One CMap, three lengths of code. A reader that took two bytes at a
    // time, or one, would lose its place at the first change of length.
    heading(706, "Codes of one, two and four bytes in one string");
    y = 690;
    {
        MixedFont font("BAAAAA+Sample-Regular", "Mixed-H", StandardFont::Helvetica);
        font.spoiled = fault == CodeFault::Spoiled;
        const std::string a = font.hex("ASCII in one byte, αβγ → ΔΕΖ in two: 100 ≤ 200 ≠ 300");
        const std::string b = font.hex("PDF は日本語と English を混ぜる (no shapes for these)");
        const std::string c = font.hex("Five points at each one-byte space: α β γ δ");
        std::string d = "[";
        for (const char* piece : {"A", "W", "A", "Y", ", ", "Τ", "ο", ", ", "V", "Α"}) {
            d += font.hex(piece) + (std::string(piece) == ", " ? " " : " 90 ");
        }
        d += font.hex(", kerned across both lengths") + "] TJ";
        const std::string name = font.addTo(w);
        line("one byte for ASCII, two for the rest", name, a + " Tj");
        line("the same CMap, other scripts", name, b + " Tj");
        line("Tw  word spacing, for code <20> only", name, "5 Tw " + c + " Tj 0 Tw");
        line("TJ  kerning", name, d);
    }
    {
        MixedFont font("BAAAAB+Sample-Bold", "Long-H", StandardFont::HelveticaBold);
        font.fourByte = U"∑∫√∞";
        const std::string a = font.hex("Four bytes for ∑ ∫ √ ∞, two for αβγ, one for the rest");
        line("a third length: four bytes", font.addTo(w), a + " Tj");
    }

    // A CMap that builds on another has only what it adds or changes.
    y -= 9;
    heading(y, "CMaps that build on another (usecmap)");
    y -= 16;
    {
        MixedFont font("BAAAAC+Sample-Regular", "Built-H", StandardFont::Helvetica);
        font.builtOnBase = true;
        const std::string a = font.hex("One-byte codes from the base CMap, αβγδε from this one");
        line("on a second CMap in the file", font.addTo(w), a + " Tj");
    }
    {
        // The codes of W, A, X and Y are sent to CIDs whose widths are a
        // full em; a reader that left them where Identity-H puts them
        // would set the word as narrow as the letters usually are.
        CidFont font("BAAAAD+Sample-Regular", CidFont::Numbering::Glyphs, StandardFont::Helvetica);
        font.cmapName = "Moved-H";
        const std::string a = font.hex("Identity-H, but four codes moved: "), b = font.hex("WAXY");
        int to = 900;
        for (char32_t c : std::u32string(U"WAXY")) font.moved[font.cidOf(c)] = to++;
        font.setWidth(U"WAXY", 1000);
        const std::string c = font.hex(" letters, an em each");
        line("on Identity-H", font.addTo(w), a + " Tj " + b + " Tj " + c + " Tj");
    }

    // Vertical writing: each glyph hangs from the text position by the
    // middle of its top, and the next one starts below it.
    y -= 9;
    heading(y, "Top to bottom (Identity-V, /WMode 1, /DW2 and /W2)");
    y -= 14;
    const double top = y - 26, size = 13, pitch = 63;
    int column = 0;
    // A column: two lines of label above it, then the operators that show it.
    auto down = [&](const std::string& what, const std::string& more, const std::string& font, const std::string& operators) {
        const double x = left + 16 + pitch * column++;
        label(x - 16, y, what);
        label(x - 16, y - 9, more);
        p.raw("q 0 g BT /" + font + " " + num(size) + " Tf " + num(x) + " " + num(top) + " Td " + operators + " ET Q");
    };
    auto vertical = [](const std::string& baseFont) {
        CidFont font(baseFont, CidFont::Numbering::Glyphs, StandardFont::Helvetica);
        font.encoding = "/Identity-V";
        return font;
    };
    {
        CidFont font = vertical("BAAAAE+Sample-Regular");
        const std::string a = font.hex("IDENTITY-V"), b = font.hex("TC:-3:APART"), c = font.hex("TZ:60:NARROW");
        std::string tj = "[";
        for (const char* piece : {"TJ", "MOVES", "DOWN"}) tj += font.hex(piece) + " 600 ";
        tj += "] TJ";
        const std::string name = font.addTo(w);
        down("Identity-V,", "no /DW2", name, a + " Tj");
        down("Tc -3 moves", "them apart", name, "-3 Tc " + b + " Tj 0 Tc");
        down("TJ numbers", "move down", name, tj);
        down("Tz 60 narrows,", "same advance", name, "60 Tz " + c + " Tj 100 Tz");
    }
    {
        CidFont font = vertical("BAAAAF+Sample-Regular");
        font.moreCidEntries = "/DW2 [880 -1350]";
        const std::string a = font.hex("DW2:-1350");
        down("/DW2: a longer", "step for all", font.addTo(w), a + " Tj");
    }
    {
        // Small letters get a shorter step and hang from their own height.
        CidFont font = vertical("BAAAAG+Sample-Regular");
        const std::string a = font.hex("W2:TaLL:smaLL");
        std::string w2;
        for (char32_t c : std::u32string(U"am")) {
            w2 += std::to_string(font.cidOf(c)) + " [-640 " + num(font.width(std::string(1, static_cast<char>(c))) / 2) + " 640] ";
        }
        w2 += std::to_string(font.cidOf(U's')) + " " + std::to_string(font.cidOf(U's')) + " -640 250 640";
        font.moreCidEntries = "/W2 [" + w2 + "]";
        down("/W2: a, m and s", "step less", font.addTo(w), a + " Tj");
    }
    {
        MixedFont font("BAAAAH+Sample-Regular", "Mixed-V", StandardFont::Helvetica);
        font.vertical = true;
        font.spoiled = fault == CodeFault::Spoiled;
        const std::string a = font.hex("ΑΒΓ:abc:ΔΕΖ");
        down("a CMap with", "/WMode 1", font.addTo(w), a + " Tj");
    }
    {
        CidFont font = vertical("BAAAAI+Sample-Regular");
        font.setNumbering(CidFont::Numbering::InOrder, 0x1F00);
        const std::string a = font.hex("縦書きの日本語です");
        down("Japanese", "(no shapes)", font.addTo(w), a + " Tj");
    }

    // A page of vertical text is set in columns from right to left. One
    // text object, moved to the top of the next column by Td.
    y = top - 14.5 * size - 14;
    heading(y, "Columns from right to left");
    y -= 14;
    {
        CidFont font = vertical("BAAAAJ+Sample-Regular");
        const char* const columns[] = {"THE COLUMNS OF A", "PAGE OF VERTICAL", "TEXT RUN FROM THE", "RIGHT TO THE LEFT", "AND EACH IS READ",
                                       "FROM THE TOP DOWN", "AS IN A BOOK SET", "IN JAPANESE: 2024"};
        std::vector<std::string> strings;
        for (const char* text : columns) strings.push_back(font.hex(text));
        const std::string name = font.addTo(w);
        const double step = 22, right = left + 16 + step * 7;
        std::string all = "q 0 g BT /" + name + " 11 Tf " + num(right) + " " + num(y - 6) + " Td";
        for (size_t i = 0; i < strings.size(); ++i) all += (i ? " " + num(-step) + " 0 Td " : " ") + strings[i] + " Tj";
        p.raw(all + " ET Q");
        label(left + 16 + step * 8 + 12, y - 12, "Each column is one string. After it the text position is at the foot");
        label(left + 16 + step * 8 + 12, y - 21, "of the column; Td, which moves from the start of the line, puts it");
        label(left + 16 + step * 8 + 12, y - 30, "back at the top, 22 points further left.");
    }
    p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).textCentered(306, 36, "written by mkpdf cmaps");
}

// A /ToUnicode map with an entry for each code, written with `digits`
// hexadecimal digits to a code.
std::string unicodeMap(const std::map<int, char32_t>& text, int digits) {
    std::string out = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n/CMapName /Sample def\n"
                      "/CMapType 2 def\n1 begincodespacerange\n" +
                      std::string(digits == 2 ? "<00> <FF>" : "<0000> <FFFF>") + "\nendcodespacerange\n";
    auto hex = [](unsigned v, int n) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%0*X", n, v);
        return std::string(buf);
    };
    size_t left = text.size();
    for (auto entry = text.begin(); entry != text.end();) {
        const size_t n = std::min<size_t>(left, 100);
        out += std::to_string(n) + " beginbfchar\n";
        for (size_t i = 0; i < n; ++i, ++entry) {
            out += "<" + hex(static_cast<unsigned>(entry->first), digits) + "> <" + hex(static_cast<unsigned>(entry->second), 4) + ">\n";
        }
        out += "endbfchar\n";
        left -= n;
    }
    return out + "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
}

// A literal string of the given bytes.
std::string literalOf(const std::vector<int>& codes) {
    std::string bytes;
    for (int c : codes) bytes += static_cast<char>(c);
    return pdfwriter::literal(bytes);
}

// The sample font as a simple TrueType font in WinAnsiEncoding, with the
// program (`program`, the bytes of `design` as a font file) in the file.
// Returns its resource name.
std::string addSampleFont(Writer& w, const ttfwriter::Font& design, const std::string& program) {
    const Codes codes(minipdf::pdf::baseEncoding("WinAnsiEncoding"));
    std::string widths;
    for (int c = 32; c < 256; ++c) {
        const int glyph = samplefont::glyphOf(design, minipdf::pdf::glyphNameToUnicode(codes.names[c]));
        widths += std::to_string(design.glyphs[static_cast<size_t>(glyph)].advance) + " ";
    }
    const std::string descriptor = w.addObject("<< /Type /FontDescriptor /FontName /SampleBlock /Flags 32 /FontBBox [0 -150 600 900] "
                                               "/ItalicAngle 0 /Ascent 900 /Descent -150 /CapHeight 700 /StemV 90 /FontFile2 " +
                                               w.addFontFile(program) + " >>");
    return w.addFont("/Subtype /TrueType /BaseFont /SampleBlock /Encoding /WinAnsiEncoding /FirstChar 32 /LastChar 255 "
                     "/Widths [" + widths + "] /FontDescriptor " + descriptor);
}

// One page in one embedded TrueType font (the sample font) at the sizes a
// document mixes: headings from 72 points down, lines of body text, body
// text with raised footnote marks, one line that steps through every size
// on one baseline, and footnotes down to 4 points. Each line says its size.
// Nothing on it is in a standard font, so all of it is drawn from outlines.
void sizesSample(Writer& w) {
    w.setInfo("minipdf type size sample", "mkpdf");
    Page& p = w.addPage();
    const ttfwriter::Font design = samplefont::make();
    const std::string f = addSampleFont(w, design, ttfwriter::write(design));
    Codes codes(minipdf::pdf::baseEncoding("WinAnsiEncoding"));
    const double left = 54;
    auto shown = [&](const std::string& text) { return pdfwriter::literal(codes.bytes(text)) + " Tj"; };
    auto font = [&](double size) { return "/" + f + " " + num(size) + " Tf "; };
    auto line = [&](double size, double y, const std::string& text) {
        p.raw("BT " + font(size) + num(left) + " " + num(y) + " Td " + shown(text) + " ET");
    };

    p.raw("0 g");
    line(72, 690, "Type Sizes");
    line(48, 628, "Heading at 48");
    line(36, 580, "A Section Heading at 36");
    line(24, 544, "A smaller heading, 24 points");
    line(18, 516, "18 pt: The quick brown fox jumps over the lazy dog");
    const char* const kBody = "The quick brown fox jumps over the lazy dog. 0123456789";
    double y = 494;
    for (int size : {14, 12, 11, 10, 9}) {
        line(size, y, std::to_string(size) + " pt: " + kBody);
        y -= size + 6;
    }

    // Body text with footnote marks: 6 point figures raised by 4.
    auto marked = [&](double baseline, const std::string& before, const std::string& mark, const std::string& after) {
        p.raw("BT " + font(10) + num(left) + " " + num(baseline) + " Td " + shown(before) + " " + font(6) + "4 Ts " + shown(mark) +
              " " + font(10) + "0 Ts " + shown(after) + " ET");
    };
    marked(y - 8, "Body text at 10 points carries a footnote mark", "1", " after a word,");
    marked(y - 22, "and a second one", "2", " further on: (1+2=3) <A/B>; ¿QUÉ? ¡ÁNIMO!");

    // Every size on one baseline.
    std::string ladder = "BT " + num(left) + " 336 Td ";
    for (int size : {4, 5, 6, 7, 8, 9, 10, 12, 14, 18, 24, 36, 48}) ladder += font(size) + shown("Ab ") + " ";
    p.raw(ladder + "ET");

    const char* const kNote = "Footnotes are set this small. Sphinx of black quartz, judge my vow: (1+2=3) <A/B>; ÁÉÄÖÜ áéäöü 0123456789";
    y = 300;
    int number = 1;
    for (int size : {8, 7, 6, 5, 4}) {
        line(size, y, std::to_string(number++) + "  " + std::to_string(size) + " pt: " + kNote);
        y -= size + 4;
    }
    p.raw("0.45 g");
    line(6, y - 4, "6 pt in grey, as fine print often is: " + std::string(kBody));
    p.raw("0 g");
}

// What `mkpdf truetype` does to its first font on purpose.
enum class FontFault { None, Damaged };

// One page set in TrueType fonts that the file embeds, each the sample font
// (tools/samplefont) laid out another way, and each matched to its glyphs by
// another of the rules PDF has for that. The viewer draws the lines from
// the programs, so they all look alike where every rule finds the right
// glyphs; `font` and `outlines` print what was read. (The headings are in
// standard fonts, which the file does not embed.)
void trueTypeSample(Writer& w, FontFault fault = FontFault::None) {
    using minipdf::pdf::baseEncoding;
    using minipdf::pdf::glyphNameToUnicode;
    w.setInfo("minipdf TrueType sample", "mkpdf");
    Page& p = w.addPage();
    const double left = 54;
    double y = 744;
    p.font("Helvetica-Bold", 19).text(left, y, "TrueType fonts embedded in the file");
    y -= 30;

    const ttfwriter::Font design = samplefont::make();
    const std::vector<std::string> names = samplefont::glyphNames(design);
    auto advanceOf = [&](int glyph) { return design.glyphs[static_cast<size_t>(glyph)].advance; };
    auto descriptor = [&](const std::string& name, int flags, const std::string& file) {
        return w.addObject("<< /Type /FontDescriptor /FontName /" + name + " /Flags " + std::to_string(flags) +
                           " /FontBBox [0 -150 600 900] /ItalicAngle 0 /Ascent 900 /Descent -150 /CapHeight 700 /StemV 90"
                           " /FontFile2 " + file + " >>");
    };
    auto section = [&](const std::string& title, const std::string& note) {
        p.color(0, 0, 0).font("Helvetica-Bold", 10).text(left, y, title);
        y -= 12;
        p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(left, y, note);
        p.color(0, 0, 0);
        y -= 17;
    };
    auto line = [&](const std::string& resource, const std::string& operand) {
        p.raw("0 g BT /" + resource + " 13 Tf " + num(left) + " " + num(y) + " Td " + operand + " Tj ET");
        y -= 18;
    };
    const char* const kLines[] = {"THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG. 0123456789",
                                  "Small letters are the capitals at three quarters: sphinx of black quartz!",
                                  "ÁÉÄÖÜÅ áéäöüå ¿QUÉ? ¡ÁNIMO! (1+2=3) <A/B> \"ª\" 'º'; A-Z"};

    // A simple font in a named encoding: a code stands for a glyph name, and
    // the name's character is looked up in the program's Unicode code map.
    {
        std::string program = ttfwriter::write(design);
        if (fault == FontFault::Damaged) {
            // The glyphs' data is overwritten from its middle on.
            size_t offset = 0, length = 0;
            ttfwriter::findTable(program, "glyf", offset, length);
            for (size_t i = offset + length / 2; i < offset + length; ++i) program[i] = static_cast<char>(0xA5 ^ (i * 29));
        }
        Codes codes(baseEncoding("WinAnsiEncoding"));
        const std::string f = addSampleFont(w, design, program);
        section("A simple font in WinAnsiEncoding", "The whole font, not symbolic: glyph names, through the program's Unicode code map.");
        for (const char* text : kLines) line(f, pdfwriter::literal(codes.bytes(text)));
    }

    // A subset as most programs write one: flagged symbolic, no encoding,
    // codes handed out in the order the text uses them and found in a symbol
    // code map at U+F000 and up. Only the /ToUnicode map says what they are.
    {
        std::map<char32_t, int> codeOf;
        std::map<int, char32_t> text;
        std::string widths;
        ttfwriter::CodeMap symbol;
        symbol.platform = 3;
        symbol.encoding = 0;
        symbol.format = 4;
        std::vector<std::string> operands;
        for (const char* sample : kLines) {
            std::vector<int> codes;
            for (char32_t c : characters(sample)) {
                if (!codeOf.count(c)) {
                    const int code = 33 + static_cast<int>(codeOf.size());
                    codeOf[c] = code;
                    text[code] = c;
                    symbol.glyphs[0xF000 + static_cast<uint32_t>(code)] = samplefont::glyphOf(design, c);
                    widths += std::to_string(advanceOf(samplefont::glyphOf(design, c))) + " ";
                }
                codes.push_back(codeOf[c]);
            }
            operands.push_back(literalOf(codes));
        }
        ttfwriter::Font subset = design;
        subset.codeMaps = {symbol};
        subset.postFormat = 3;
        const std::string f = w.addFont("/Subtype /TrueType /BaseFont /AAAAAA+SampleBlock /FirstChar 33 /LastChar " +
                                            std::to_string(32 + codeOf.size()) + " /Widths [" + widths + "] /FontDescriptor " +
                                            descriptor("AAAAAA+SampleBlock", 4, w.addFontFile(ttfwriter::write(subset))),
                                        unicodeMap(text, 2));
        section("A subset without an encoding", "Flagged symbolic: the codes themselves, through the program's symbol code map at U+F000.");
        for (const std::string& operand : operands) line(f, operand);
    }

    // MacRomanEncoding and a program with a Macintosh code map alone: the
    // glyph name's code in Mac OS Roman is looked up.
    {
        ttfwriter::Font mac = design;
        ttfwriter::CodeMap map = design.codeMaps[0];
        map.format = 6;
        mac.codeMaps = {map};
        mac.postFormat = 3;
        Codes codes(baseEncoding("MacRomanEncoding"));
        std::string widths;
        for (int c = 32; c < 256; ++c) {
            widths += std::to_string(advanceOf(samplefont::glyphOf(design, glyphNameToUnicode(codes.names[c])))) + " ";
        }
        const std::string f = w.addFont("/Subtype /TrueType /BaseFont /AAAAAB+SampleBlock /Encoding /MacRomanEncoding "
                                        "/FirstChar 32 /LastChar 255 /Widths [" + widths + "] /FontDescriptor " +
                                        descriptor("AAAAAB+SampleBlock", 32, w.addFontFile(ttfwriter::write(mac))));
        section("A simple font in MacRomanEncoding", "The program has a Macintosh code map only: glyph names, through their Mac OS Roman codes.");
        line(f, pdfwriter::literal(codes.bytes(kLines[0])));
        line(f, pdfwriter::literal(codes.bytes(kLines[2])));
    }

    // /Differences and a program without any code map: the glyph names are
    // looked up in the program's post table. The letters are named there by
    // their place in the standard list, the rest by name.
    {
        ttfwriter::Font named = design;
        named.codeMaps.clear();
        for (ttfwriter::Glyph& g : named.glyphs) {
            if (g.name.size() == 1) g.standardName = g.name[0] - 29;
        }
        std::map<char32_t, int> codeOf;
        std::string differences, widths;
        std::vector<std::string> operands;
        for (const char* sample : {kLines[0], kLines[2]}) {
            std::vector<int> codes;
            for (char32_t c : characters(sample)) {
                if (!codeOf.count(c)) {
                    const int code = 1 + static_cast<int>(codeOf.size());
                    const int glyph = samplefont::glyphOf(design, c);
                    codeOf[c] = code;
                    differences += " /" + names[static_cast<size_t>(glyph)];
                    widths += std::to_string(advanceOf(glyph)) + " ";
                }
                codes.push_back(codeOf[c]);
            }
            operands.push_back(literalOf(codes));
        }
        const std::string f = w.addFont("/Subtype /TrueType /BaseFont /AAAAAC+SampleBlock /Encoding << /Type /Encoding "
                                        "/Differences [1" + differences + "] >> /FirstChar 1 /LastChar " +
                                        std::to_string(codeOf.size()) + " /Widths [" + widths + "] /FontDescriptor " +
                                        descriptor("AAAAAC+SampleBlock", 32, w.addFontFile(ttfwriter::write(named))));
        section("A simple font with /Differences", "The program has no code map: glyph names, through the names in its post table.");
        for (const std::string& operand : operands) line(f, operand);
    }

    // Composite fonts. A CID is a glyph number, or /CIDToGIDMap says which
    // glyph it is; the program needs no code map and has none.
    for (int mapped = 0; mapped < 2; ++mapped) {
        ttfwriter::Font program = design;
        program.codeMaps.clear();
        program.postFormat = 3;
        program.longOffsets = mapped == 0;
        program.compactPoints = mapped == 0;
        std::map<int, char32_t> text;
        std::map<int, int> glyphOfCid;
        std::vector<std::string> operands;
        for (const char* sample : kLines) {
            std::string operand = "<";
            for (char32_t c : characters(sample)) {
                // With a map the CIDs are the characters' own numbers.
                const int glyph = samplefont::glyphOf(design, c), cid = mapped ? static_cast<int>(c) : glyph;
                text[cid] = c;
                glyphOfCid[cid] = glyph;
                operand += hex4(static_cast<char32_t>(cid));
            }
            operands.push_back(operand + ">");
        }
        std::string widths, cidToGid;
        for (const auto& [cid, glyph] : glyphOfCid) {
            widths += " " + std::to_string(cid) + " [" + std::to_string(advanceOf(glyph)) + "]";
            if (mapped) {
                cidToGid.resize(2 * static_cast<size_t>(cid) + 2, '\0');
                cidToGid[2 * static_cast<size_t>(cid)] = static_cast<char>(glyph >> 8);
                cidToGid[2 * static_cast<size_t>(cid) + 1] = static_cast<char>(glyph & 0xFF);
            }
        }
        pdfwriter::CompositeFont font;
        font.baseFont = mapped ? "AAAAAE+SampleBlock" : "AAAAAD+SampleBlock";
        font.flags = 4;
        font.descriptorEntries = "/FontFile2 " + w.addFontFile(ttfwriter::write(program));
        font.cidEntries = "/DW 600 /W [" + widths + " ]";
        if (mapped) font.cidEntries += " /CIDToGIDMap " + w.addStream("", cidToGid);
        font.toUnicode = unicodeMap(text, 4);
        const std::string f = w.addFont(font);
        section(mapped ? "A composite font with a /CIDToGIDMap" : "A composite font with Identity-H",
                mapped ? "The CIDs are the characters' numbers, and a stream in the file gives each its glyph."
                       : "The CIDs are the glyph numbers of the program, which has no code map.");
        for (const std::string& operand : operands) line(f, operand);
    }
}

// The numbers of a path operator, then the operator.
std::string path(std::initializer_list<double> numbers, const char* op) {
    std::string out;
    for (double v : numbers) out += num(v) + " ";
    return out + op + " ";
}

// A circle as a closed subpath of four curves, counter-clockwise from its
// right-most point, or clockwise.
std::string circle(double cx, double cy, double r, bool clockwise = false) {
    const double k = 0.5522847498 * r, s = clockwise ? -1 : 1;
    return path({cx + r, cy}, "m") + path({cx + r, cy + s * k, cx + k, cy + s * r, cx, cy + s * r}, "c") +
           path({cx - k, cy + s * r, cx - r, cy + s * k, cx - r, cy}, "c") +
           path({cx - r, cy - s * k, cx - k, cy - s * r, cx, cy - s * r}, "c") +
           path({cx + k, cy - s * r, cx + r, cy - s * k, cx + r, cy}, "c") + "h ";
}

// A square as a closed subpath of lines, counter-clockwise from its
// bottom-left corner, or clockwise.
std::string square(double x, double y, double side, bool clockwise = false) {
    if (clockwise) {
        return path({x, y}, "m") + path({x, y + side}, "l") + path({x + side, y + side}, "l") + path({x + side, y}, "l") + "h ";
    }
    return path({x, y}, "m") + path({x + side, y}, "l") + path({x + side, y + side}, "l") + path({x, y + side}, "l") + "h ";
}

// One page of paths that are filled by the non-zero winding rule: what the
// path operators build, what the rule makes of contours inside and across
// each other, colours and paint order with text, and detail thinner than a
// pixel. Nothing on it is stroked, so a viewer that fills paths draws all
// of it.
void shapesSample(Writer& w) {
    w.setInfo("minipdf shapes sample", "mkpdf");
    Page& p = w.addPage();
    const double left = 54, step = 130, pi = 3.14159265358979323846;
    // Each row has four cells, `step` apart; a cell's shape is about 100
    // wide and 64 high, above its label.
    auto heading = [&](double y, const std::string& title) {
        p.color(0, 0, 0).font("Helvetica-Bold", 10).text(left, y, title);
    };
    auto label = [&](int cell, double y, const std::string& text) {
        p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(left + step * cell, y, text);
        p.color(0, 0, 0);
    };
    // The operators of a shape, kept apart from the colour the writer has set.
    auto draw = [&](const std::string& operators) { p.raw("q " + operators + "Q"); };

    p.font("Helvetica-Bold", 19).text(left, 744, "Shapes: paths of lines and curves, filled");
    p.color(0.45, 0.45, 0.45).font("Helvetica", 8.5).text(
        left, 730, "Every shape on this page is a path filled by the non-zero winding rule. Nothing is stroked.");
    p.color(0, 0, 0);

    // What the path operators build.
    heading(706, "Lines: m, l, h and re");
    double y = 632;
    draw("0.35 g " + path({left, y, 100, 64}, "re") + "f ");
    label(0, y - 12, "re  a rectangle");
    draw("0.8 0.15 0.1 rg " + path({left + step, y}, "m") + path({left + step + 100, y}, "l") +
         path({left + step + 50, y + 64}, "l") + "h f ");
    label(1, y - 12, "m l l h  a triangle");
    // Left open: filling closes it from its last point to its first.
    draw("0.1 0.5 0.2 rg " + path({left + 2 * step, y}, "m") + path({left + 2 * step + 70, y}, "l") +
         path({left + 2 * step + 100, y + 32}, "l") + path({left + 2 * step + 70, y + 64}, "l") +
         path({left + 2 * step, y + 64}, "l") + path({left + 2 * step + 30, y + 32}, "l") + "f ");
    label(2, y - 12, "left open: the fill closes it");
    {
        // A five-pointed star as one line through every second corner of a
        // pentagon. The line goes twice around the middle, which is
        // therefore inside.
        const double cx = left + 3 * step + 50, cy = y + 30, r = 36;
        std::string star = "0.16 0.38 0.75 rg ";
        for (int i = 0; i < 5; ++i) {
            const double a = (90 + 144 * i) * pi / 180;
            star += path({cx + r * std::cos(a), cy + r * std::sin(a)}, i == 0 ? "m" : "l");
        }
        draw(star + "h f ");
        label(3, y - 12, "one line that crosses itself");
    }

    heading(596, "Curves: c, v and y");
    y = 522;
    draw("0.16 0.38 0.75 rg " + circle(left + 50, y + 32, 32) + "f ");
    label(0, y - 12, "four c  a circle");
    // v starts along the line it comes from, y ends along the line to its end.
    draw("0.1 0.5 0.2 rg " + path({left + step, y}, "m") + path({left + step + 100, y, left + step + 100, y + 64}, "v") +
         path({left + step, y + 64, left + step, y}, "y") + "f ");
    label(1, y - 12, "v and y  a leaf");
    draw("0.8 0.15 0.1 rg " + path({left + 2 * step + 50, y + 2}, "m") +
         path({left + 2 * step - 12, y + 44, left + 2 * step + 18, y + 84, left + 2 * step + 50, y + 48}, "c") +
         path({left + 2 * step + 82, y + 84, left + 2 * step + 112, y + 44, left + 2 * step + 50, y + 2}, "c") + "f ");
    label(2, y - 12, "two c  a heart");
    {
        // The same circle through a matrix that widens and turns it.
        const double a = 25 * pi / 180;
        draw("0.55 0.3 0.7 rg " + path({1.5 * std::cos(a), 1.5 * std::sin(a), -0.6 * std::sin(a), 0.6 * std::cos(a),
                                       left + 3 * step + 50, y + 32}, "cm") + circle(0, 0, 32) + "f ");
        label(3, y - 12, "the circle through cm: widened, turned");
    }

    // The winding rule: a contour inside or across another.
    heading(486, "A contour inside or across another: the winding number decides");
    y = 412;
    draw("0.16 0.38 0.75 rg " + circle(left + 50, y + 32, 32) + circle(left + 50, y + 32, 17, true) + "f ");
    label(0, y - 12, "the other way round: a hole");
    draw("0.16 0.38 0.75 rg " + circle(left + step + 50, y + 32, 32) + circle(left + step + 50, y + 32, 17) + "f ");
    label(1, y - 12, "the same way round: no hole");
    draw("0.1 0.5 0.2 rg " + square(left + 2 * step + 8, y, 44) + square(left + 2 * step + 30, y + 20, 44) + "f ");
    label(2, y - 12, "across each other, the same way");
    draw("0.1 0.5 0.2 rg " + square(left + 3 * step + 8, y, 44) + square(left + 3 * step + 30, y + 20, 44, true) + "f ");
    label(3, y - 12, "the other way: the overlap is left out");

    heading(376, "Colour and paint order");
    y = 302;
    // Grey, RGB and CMYK; each disc covers part of the one before. The CMYK
    // one has black in it, a dark blue, since that is where a wrong rule for
    // turning CMYK into RGB shows.
    draw("0.6 g " + circle(left + 30, y + 34, 28) + "f 0.95 0.6 0.1 rg " + circle(left + 52, y + 30, 28) +
         "f 1 0.7 0.1 0.5 k " + circle(left + 72, y + 34, 28) + "f ");
    label(0, y - 12, "g, rg and k, each over the last");
    {
        draw("0.98 0.85 0.3 rg " + path({left + step, y + 34, 100, 30}, "re") + "f ");
        p.font("Helvetica-Bold", 15).text(left + step + 6, y + 43, "text on top");
        p.font("Helvetica-Bold", 15).text(left + step + 6, y + 9, "text below");
        draw("0.98 0.85 0.3 rg " + path({left + step + 46, y, 54, 30}, "re") + "f ");
        label(1, y - 12, "text over a shape, a shape over text");
    }
    {
        // A fan of bars, each through its own matrix inside q and Q.
        std::string fan;
        for (int i = 0; i < 12; ++i) {
            const double a = (15.0 * i) * pi / 180, shade = i / 11.0;
            fan += "q " + path({std::cos(a), std::sin(a), -std::sin(a), std::cos(a), left + 2 * step + 50, y}, "cm") +
                   path({0.9 - 0.75 * shade, 0.25 + 0.3 * shade, 0.2 + 0.6 * shade}, "rg") + path({14, -2.5, 36, 5}, "re") +
                   "f Q ";
        }
        draw(fan);
        label(2, y - 12, "q cm re f Q, twelve times");
    }
    {
        // Text in render mode 7 paints nothing and becomes the clip; the
        // bands after it show inside the letters only. Each band reaches
        // a point under the next, so that no seam shows between them.
        const std::string bold = p.font("Helvetica-Bold", 40).fontName();
        std::string bands = "BT /" + bold + " 40 Tf 7 Tr " + num(left + 3 * step) + " " + num(y + 14) + " Td (CLIP) Tj ET ";
        for (int i = 0; i < 10; ++i) {
            bands += path({0.15 + 0.08 * i, 0.3, 0.85 - 0.07 * i}, "rg") + path({left + 3 * step - 2, y + 10 + 3.6 * i, 104, 4.6}, "re") + "f ";
        }
        draw(bands);
        label(3, y - 12, "bands clipped by text (Tr 7)");
    }

    heading(266, "Fine detail");
    y = 192;
    {
        // Bars from a twentieth of a point to three points wide, at places
        // that fall anywhere between the pixels.
        const double widths[] = {0.05, 0.1, 0.25, 0.5, 0.75, 1, 1.5, 2, 3};
        std::string bars = "0 g ";
        double x = left + 2.3;
        for (double width : widths) {
            bars += path({x, y, width, 64}, "re");
            x += width + 9.37;
        }
        draw(bars + "f ");
        label(0, y - 12, "bars 0.05 to 3 points wide");
    }
    // A wedge five points high at one end and nothing at the other.
    draw("0 g " + path({left + step, y + 30}, "m") + path({left + step + 100, y + 32.5}, "l") +
         path({left + step, y + 35}, "l") + "f " + path({left + step, y + 6}, "m") + path({left + step + 100, y + 6.5}, "l") +
         path({left + step, y + 7}, "l") + "f ");
    label(1, y - 12, "wedges that thin to nothing");
    {
        std::string discs = "0.16 0.38 0.75 rg ";
        double x = left + 2 * step + 1;
        for (double r : {0.25, 0.5, 1.0, 1.5, 2.5, 4.0, 6.0, 9.0}) {
            x += r;
            discs += circle(x, y + 32, r);
            x += r + 5.3;
        }
        draw(discs + "f ");
        label(2, y - 12, "discs from half a point across to 18");
    }
    {
        // A star of 36 spikes, each under three points wide at its foot.
        const double cx = left + 3 * step + 50, cy = y + 32;
        std::string spikes = "0.8 0.15 0.1 rg ";
        for (int i = 0; i < 72; ++i) {
            const double a = (5.0 * i) * pi / 180, r = i % 2 == 0 ? 32 : 12;
            spikes += path({cx + r * std::cos(a), cy + r * std::sin(a)}, i == 0 ? "m" : "l");
        }
        draw(spikes + "h f ");
        label(3, y - 12, "a star of 36 spikes");
    }

    p.color(0.45, 0.45, 0.45).font("Helvetica", 8.5);
    p.paragraph(left, 150, 500, 11,
                "The star in the first row and the pair of circles that go the same way round would each have a hole "
                "under the even-odd rule, which is the other of PDF's two fill rules (`mkpdf evenodd` shows both); "
                "this page uses the non-zero rule throughout. `minipdf -e dump` lists each shape with the box it "
                "lies in, its colour and what its outline is made of.");
}

// One small page of the two fill rules: four paths, each filled once with f
// (non-zero) and once with f* (even-odd). Where a path goes around a place
// twice the same way, the first rule fills it and the second leaves a hole;
// where it goes around three times, both fill it; and a contour that runs
// the other way round inside another is a hole by both.
void evenOddSample(Writer& w) {
    w.setInfo("minipdf fill rule sample", "mkpdf");
    Page& p = w.addPage(396, 540);
    const double pi = 3.14159265358979323846, columns[] = {190, 320}, r = 40;
    const char* const rules[] = {"f ", "f* "};
    auto note = [&](double y, const std::string& first, const std::string& second) {
        p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(28, y + 2, first).text(28, y - 8, second);
        p.color(0, 0, 0);
    };
    // The path of a row around (cx, cy), filled by each rule in its column.
    auto row = [&](double cy, const std::string& first, const std::string& second, auto&& pathAround) {
        note(cy, first, second);
        for (int i = 0; i < 2; ++i) p.raw("q 0.16 0.38 0.75 rg " + pathAround(columns[i], cy) + rules[i] + "Q");
    };

    p.font("Helvetica-Bold", 16).text(28, 500, "Fill rules: f and f*");
    p.color(0.45, 0.45, 0.45).font("Helvetica", 8.5).text(28, 486, "Each row is one path, filled by each of PDF's two rules.");
    p.color(0, 0, 0).font("Helvetica-Bold", 9);
    p.textCentered(columns[0], 464, "f  non-zero").textCentered(columns[1], 464, "f*  even-odd");

    // A five-pointed star as one line through every second corner of a
    // pentagon: the line goes twice around the middle.
    row(412, "a star: one line", "that crosses itself", [&](double cx, double cy) {
        std::string star;
        for (int i = 0; i < 5; ++i) {
            const double a = (90 + 144 * i) * pi / 180;
            star += path({cx + r * std::cos(a), cy - 4 + r * std::sin(a)}, i == 0 ? "m" : "l");
        }
        return star + "h ";
    });
    row(312, "two circles,", "the same way round",
        [&](double cx, double cy) { return circle(cx, cy, r) + circle(cx, cy, 0.5 * r); });
    row(212, "two circles, the inner", "the other way round",
        [&](double cx, double cy) { return circle(cx, cy, r) + circle(cx, cy, 0.5 * r, true); });
    row(112, "three circles,", "the same way round",
        [&](double cx, double cy) { return circle(cx, cy, r) + circle(cx, cy, 0.7 * r) + circle(cx, cy, 0.4 * r); });

    p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5);
    p.paragraph(28, 50, 340, 10,
                "Non-zero: inside is where the path winds around a point a number of times that is not 0. Even-odd: "
                "inside is where a line from the point outwards crosses the path an odd number of times.");
}

// One page of lines drawn along paths: S and s at widths from 0 (the
// thinnest line there is) to 8 points, paths left open and closed, corners
// of every sharpness, outlines over fills (B, b, B*), curves, colours and
// lines whose pen a matrix has stretched, and lines thinner than a pixel.
// Every line has the corners and ends PDF gives a line by default, and none
// is dashed, so a viewer that draws plain lines draws all of it.
void linesSample(Writer& w) {
    w.setInfo("minipdf lines sample", "mkpdf");
    Page& p = w.addPage();
    const double left = 54, step = 130, pi = 3.14159265358979323846;
    auto heading = [&](double y, const std::string& title) {
        p.color(0, 0, 0).font("Helvetica-Bold", 10).text(left, y, title);
    };
    // A label under the shape of a cell, far enough below for the widest line.
    auto label = [&](int cell, double y, const std::string& text) {
        p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(left + step * cell, y - 20, text);
        p.color(0, 0, 0);
    };
    auto draw = [&](const std::string& operators) { p.raw("q " + operators + "Q"); };
    auto cell = [&](int n) { return left + step * n; };

    p.font("Helvetica-Bold", 19).text(left, 744, "Lines: paths drawn with S and s");
    p.color(0.45, 0.45, 0.45).font("Helvetica", 8.5).text(
        left, 730, "Every line has PDF's default corners and ends: pointed, and cut off square where the path ends. None is dashed.");
    p.color(0, 0, 0);

    // The same line at each width, the number beside it.
    heading(706, "Line width: w");
    {
        const double widths[] = {0, 0.25, 0.5, 1, 2, 4, 8};
        const char* const says[] = {"0 w  the thinnest line there is", "0.25 w", "0.5 w", "1 w  the width when none is set",
                                    "2 w", "4 w", "8 w"};
        double y = 692;
        for (int i = 0; i < 7; ++i) {
            y -= 5 + widths[i] / 2;
            draw(path({widths[i]}, "w") + path({left, y}, "m") + path({left + 236, y}, "l") + "S ");
            p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(left + 262, y - 2.5, says[i]);
            y -= 5 + widths[i] / 2;
        }
        p.color(0, 0, 0);
    }

    heading(584, "Open and closed: S draws the path as it is, s closes it first");
    double y = 512;
    draw("0.35 G 3 w " + path({cell(0), y, 100, 56}, "re") + "S ");
    label(0, y, "re S  a rectangle");
    draw("0.8 0.15 0.1 RG 3 w " + path({cell(1), y}, "m") + path({cell(1) + 100, y}, "l") + path({cell(1) + 50, y + 56}, "l") + "S ");
    label(1, y, "m l l S  two lines, left open");
    draw("0.8 0.15 0.1 RG 3 w " + path({cell(2), y}, "m") + path({cell(2) + 100, y}, "l") + path({cell(2) + 50, y + 56}, "l") + "s ");
    label(2, y, "m l l s  closed: a triangle");
    draw("0.16 0.38 0.75 RG 6 w " + circle(cell(3) + 50, y + 28, 28) + "S ");
    label(3, y, "four c, h, S  a circle, 6 wide");

    heading(470, "Corners and ends");
    y = 398;
    // A zigzag: every corner drawn out to a point, both ends cut off square.
    draw("0.1 0.5 0.2 RG 5 w " + path({cell(0), y + 4}, "m") + path({cell(0) + 25, y + 52}, "l") + path({cell(0) + 50, y + 4}, "l") +
         path({cell(0) + 75, y + 52}, "l") + path({cell(0) + 100, y + 4}, "l") + "S ");
    label(0, y, "pointed corners, ends cut off square");
    {
        // Vs of 60, 30, 15 and 8 degrees. A corner is drawn out to a point
        // as long as the point is no longer than ten line widths, which is
        // down to 11.5 degrees; the last one is cut off.
        std::string vs = "0.16 0.38 0.75 RG 2 w ";
        double x = cell(1) + 30;
        for (double degrees : {60.0, 30.0, 15.0, 8.0}) {
            const double half = 46 * std::tan(degrees / 2 * pi / 180);
            vs += path({x - half, y}, "m") + path({x, y + 46}, "l") + path({x + half, y}, "l") + "S ";
            x += 50;
        }
        draw(vs);
        label(1, y, "corners of 60, 30, 15 and 8 degrees: pointed down to 11.5, then cut off");
    }
    {
        const double cx = cell(3) + 50, cy = y + 24, r = 28;
        std::string star = "0.8 0.15 0.1 RG 2.5 w ";
        for (int i = 0; i < 10; ++i) {
            const double a = (90 + 36 * i) * pi / 180, reach = i % 2 == 0 ? r : 0.42 * r;
            star += path({cx + reach * std::cos(a), cy + reach * std::sin(a)}, i == 0 ? "m" : "l");
        }
        draw(star + "s ");
        label(3, y, "a star, closed with s");
    }

    heading(356, "A fill and its outline: B, b and B*");
    y = 284;
    draw("0.98 0.85 0.3 rg 0.35 G 3 w " + path({cell(0), y, 100, 56}, "re") + "B ");
    label(0, y, "re B  filled, then outlined");
    draw("0.98 0.85 0.3 rg 0.8 0.15 0.1 RG 3 w " + path({cell(1), y}, "m") + path({cell(1) + 100, y}, "l") +
         path({cell(1) + 50, y + 56}, "l") + "b ");
    label(1, y, "m l l b  closed, filled, outlined");
    {
        // The star that is one line: the even-odd rule leaves its middle
        // open, and the line runs through it.
        const double cx = cell(2) + 50, cy = y + 24, r = 34;
        std::string star = "0.78 0.86 0.97 rg 0.16 0.38 0.75 RG 1.5 w ";
        for (int i = 0; i < 5; ++i) {
            const double a = (90 + 144 * i) * pi / 180;
            star += path({cx + r * std::cos(a), cy + r * std::sin(a)}, i == 0 ? "m" : "l");
        }
        draw(star + "h B* ");
        label(2, y, "B*  filled by the even-odd rule");
    }
    // Half of a line lies inside the shape it outlines.
    draw("0.1 0.5 0.2 rg 0.75 0.9 0.78 RG 14 w " + path({cell(3) + 10, y + 6, 80, 44}, "re") + "B ");
    label(3, y, "a 14 point line: half of it inside");

    heading(242, "Curves, colours and lines through cm");
    y = 170;
    {
        // A wave of four curves.
        std::string wave = "0.55 0.3 0.7 RG 2 w " + path({cell(0), y + 28}, "m");
        for (int i = 0; i < 4; ++i) {
            const double x = cell(0) + 25 * i, up = i % 2 == 0 ? 1 : -1;
            wave += path({x + 8, y + 28 + up * 30, x + 17, y + 28 + up * 30, x + 25, y + 28}, "c");
        }
        draw(wave + "S ");
        label(0, y, "four c, S  a wave");
    }
    // Grey, RGB and CMYK, with black in it; each line crosses the ones before.
    draw("6 w 0.6 G " + path({cell(1), y + 8}, "m") + path({cell(1) + 100, y + 48}, "l") + "S 0.95 0.6 0.1 RG " +
         path({cell(1), y + 48}, "m") + path({cell(1) + 100, y + 8}, "l") + "S 1 0.7 0.1 0.5 K " + path({cell(1) + 50, y}, "m") +
         path({cell(1) + 50, y + 56}, "l") + "S ");
    label(1, y, "G, RG and K, each over the last");
    {
        // A fan of lines, each through its own matrix, wider and wider.
        std::string fan;
        for (int i = 0; i < 12; ++i) {
            const double a = (15.0 * i) * pi / 180, shade = i / 11.0;
            fan += "q " + path({std::cos(a), std::sin(a), -std::sin(a), std::cos(a), cell(2) + 50, y}, "cm") +
                   path({0.9 - 0.75 * shade, 0.25 + 0.3 * shade, 0.2 + 0.6 * shade}, "RG") + path({0.5 + 0.5 * i}, "w") +
                   path({14, 0}, "m") + path({50, 0}, "l") + "S Q ";
        }
        draw(fan);
        label(2, y, "q cm w m l S Q: 0.5 to 6 wide");
    }
    // A matrix that widens: the pen is widened with the circle, so the line
    // is 8 wide at the sides and 2.4 at the top.
    draw("0.16 0.38 0.75 RG " + path({2, 0, 0, 0.6, cell(3) + 50, y + 28}, "cm") + "4 w " + circle(0, 0, 22) + "S ");
    label(3, y, "a circle and its pen, widened by cm");

    heading(128, "Fine lines");
    y = 64;
    {
        // Lines of width 0 at every angle.
        std::string rays = "0 w ";
        for (int i = 0; i < 24; ++i) {
            const double a = (7.5 * i) * pi / 180;
            rays += path({cell(0) + 50 + 8 * std::cos(a), y + 2 + 8 * std::sin(a)}, "m") +
                    path({cell(0) + 50 + 48 * std::cos(a), y + 2 + 48 * std::sin(a)}, "l");
        }
        draw(rays + "S ");
        label(0, y, "0 w at 24 angles");
    }
    {
        std::string thin;
        double x = cell(1) + 3.3;
        for (double width : {0.1, 0.2, 0.3, 0.5, 0.75, 1.0}) {
            thin += path({width}, "w") + path({x, y}, "m") + path({x + 6.7, y + 50}, "l") + "S ";
            x += 15.37;
        }
        draw(thin);
        label(1, y, "0.1, 0.2, 0.3, 0.5, 0.75 and 1 wide");
    }
    {
        // A grid of quarter-point lines, all one path.
        std::string grid = "0.25 w ";
        for (int i = 0; i <= 10; ++i) {
            grid += path({cell(2) + 10.3 * i, y}, "m") + path({cell(2) + 10.3 * i, y + 50}, "l");
            if (i <= 5) grid += path({cell(2), y + 10 * i}, "m") + path({cell(2) + 103, y + 10 * i}, "l");
        }
        draw(grid + "S ");
        label(2, y, "a grid of quarter-point lines");
    }
    {
        std::string rings = "0.16 0.38 0.75 RG 0.3 w ";
        for (int i = 1; i <= 6; ++i) rings += circle(cell(3) + 50, y + 25, 4.1 * i);
        draw(rings + "S ");
        label(3, y, "circles outlined 0.3 wide");
    }
}

// One small page of the three kinds of corner a line can have: each row is
// one path, drawn with a miter join (0 j, the default), a round join (1 j)
// and a bevel join (2 j). Open and closed paths, wide and thin lines, a
// corner too sharp for a miter, a curve, which has no corners to show, and
// a line through a matrix that widens the pen. The ends are PDF's default,
// cut off square, and nothing is dashed.
void joinsSample(Writer& w) {
    w.setInfo("minipdf line join sample", "mkpdf");
    Page& p = w.addPage(396, 648);
    const double pi = 3.14159265358979323846, columns[] = {184, 266, 348};
    auto note = [&](double y, const std::string& first, const std::string& second) {
        p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(28, y + 2, first).text(28, y - 8, second);
        p.color(0, 0, 0);
    };
    // The path of a row around (cx, cy), with each kind of corner in its
    // column. `before` sets the colours and the width.
    auto row = [&](double cy, const std::string& first, const std::string& second, const std::string& before, auto&& pathAround) {
        note(cy, first, second);
        for (int i = 0; i < 3; ++i) p.raw("q " + before + num(i) + " j " + pathAround(columns[i], cy) + "Q");
    };
    const std::string blue = "0.16 0.38 0.75 RG ";

    p.font("Helvetica-Bold", 16).text(28, 612, "Line joins: j");
    p.color(0.45, 0.45, 0.45).font("Helvetica", 8.5).text(28, 598, "Each row is one path, drawn with each of PDF's three kinds of corner.");
    p.color(0, 0, 0).font("Helvetica-Bold", 9);
    p.textCentered(columns[0], 574, "0 j  miter").textCentered(columns[1], 574, "1 j  round").textCentered(columns[2], 574, "2 j  bevel");

    row(532, "a right angle,", "14 wide, left open", blue + "14 w ", [&](double cx, double cy) {
        return path({cx - 26, cy - 14}, "m") + path({cx, cy + 12}, "l") + path({cx + 26, cy - 14}, "l") + "S ";
    });
    row(470, "a corner of 40 degrees,", "8 wide", blue + "8 w ", [&](double cx, double cy) {
        const double half = 34 * std::tan(20 * pi / 180);
        return path({cx - half, cy - 20}, "m") + path({cx, cy + 14}, "l") + path({cx + half, cy - 20}, "l") + "S ";
    });
    row(408, "a triangle closed with s:", "the start is a corner too", "0.8 0.15 0.1 RG 10 w ", [&](double cx, double cy) {
        return path({cx - 24, cy - 14}, "m") + path({cx + 24, cy - 14}, "l") + path({cx, cy + 16}, "l") + "s ";
    });
    row(346, "a rectangle, re B:", "filled, then outlined", "0.98 0.85 0.3 rg 0.35 G 10 w ",
        [&](double cx, double cy) { return path({cx - 24, cy - 15, 48, 30}, "re") + "B "; });
    row(284, "a zigzag, 3 wide", "", "0.1 0.5 0.2 RG 3 w ", [&](double cx, double cy) {
        std::string zigzag;
        for (int i = 0; i < 5; ++i) zigzag += path({cx - 28 + 14 * i, cy + (i % 2 == 0 ? -12 : 12)}, i == 0 ? "m" : "l");
        return zigzag + "S ";
    });
    // The point of a miter here would be 1 / sin(5 degrees) = 11.5 line
    // widths long, over the limit of ten, so it becomes a bevel.
    row(222, "10 degrees, 3 wide: too", "sharp for a miter, cut off", blue + "3 w ", [&](double cx, double cy) {
        const double half = 40 * std::tan(5 * pi / 180);
        return path({cx - half, cy - 20}, "m") + path({cx, cy + 20}, "l") + path({cx + half, cy - 20}, "l") + "S ";
    });
    row(154, "a curve, 8 wide: no", "corners, so all the same", "0.8 0.15 0.1 RG 8 w ", [&](double cx, double cy) {
        return path({cx - 28, cy - 10}, "m") + path({cx - 8, cy + 22, cx + 8, cy - 22, cx + 28, cy + 10}, "c") + "S ";
    });
    // The pen is round in the units of the matrix, so on the page it is
    // twice as wide as it is high, and so is the round corner.
    row(94, "through 2 0 0 1 cm:", "the pen is twice as wide", "0.1 0.5 0.2 RG ", [&](double cx, double cy) {
        return path({2, 0, 0, 1, cx, cy}, "cm") + "8 w " + path({-10, -12}, "m") + path({0, 10}, "l") + path({10, -12}, "l") + "S ";
    });

    p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5);
    p.paragraph(28, 50, 340, 10,
                "Miter: the outer edges run on until they meet, unless that point would be longer than ten line widths. "
                "Round: an arc around the corner, as wide as the line. Bevel: cut off straight across.");
}

// A picture to try images on, as the red, green and blue of its pixels from
// the top-left one on: a blend from corner to corner, a pale disc with a
// dark ring, a black square in the top-left corner and a white one in the
// bottom-right, which say which way up it is, and at the right a patch of
// lines one pixel wide, which say how it is scaled.
std::vector<int> samplePicture(int w, int h) {
    std::vector<int> rgb;
    rgb.reserve(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
    const double cx = 0.42 * w, cy = 0.5 * h, r = 0.3 * std::min(w, h), corner = 0.12 * std::min(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int red = 40 + 200 * x / std::max(1, w - 1), green = 60 + 150 * y / std::max(1, h - 1), blue = 220 - 180 * x / std::max(1, w - 1);
            const double d = std::hypot(x + 0.5 - cx, y + 0.5 - cy);
            if (d < r) {
                red = 250;
                green = 240 - static_cast<int>(60 * d / r);
                blue = 170;
            } else if (d < 1.15 * r) {
                red = green = blue = 40;
            }
            if (x >= 0.8 * w && x < 0.95 * w && y >= 0.25 * h && y < 0.75 * h) red = green = blue = (x + (y >= 0.5 * h ? y : 0)) % 2 ? 250 : 20;
            if (x < corner && y < corner) red = green = blue = 0;
            if (x >= w - corner && y >= h - corner) red = green = blue = 255;
            rgb.insert(rgb.end(), {red, green, blue});
        }
    }
    return rgb;
}

// The same in grey: a ramp from black at the left to white at the right,
// with the disc, the ring and the two corners.
std::vector<int> sampleGrey(int w, int h) {
    std::vector<int> grey;
    const std::vector<int> rgb = samplePicture(w, h);
    const double cx = 0.42 * w, cy = 0.5 * h, r = 0.3 * std::min(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t at = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 3;
            const bool marked = rgb[at] == rgb[at + 1] && rgb[at + 1] == rgb[at + 2];
            const double d = std::hypot(x + 0.5 - cx, y + 0.5 - cy);
            grey.push_back(marked ? rgb[at] : d < r ? 255 - static_cast<int>(120 * d / r) : 255 * x / std::max(1, w - 1));
        }
    }
    return grey;
}

// One page of images: pictures in grey and in red, green and blue, with 1
// to 16 bits to a component, shown at their own size, smaller, larger and
// turned, packed with each filter, cut into strips, written into the
// content, clipped by text, and with their samples turned round by /Decode.
void imagesSample(Writer& w) {
    using pdfwriter::Filter;
    using pdfwriter::packSamples;
    using pdfwriter::Picture;
    w.setInfo("minipdf image sample", "mkpdf");
    Page& p = w.addPage();
    auto note = [&](double x, double y, const std::string& first, const std::string& second = "") {
        p.color(0.45, 0.45, 0.45).font("Helvetica", 7.5).text(x, y, first);
        if (!second.empty()) p.text(x, y - 9, second);
        p.color(0, 0, 0);
    };
    auto rgbPicture = [&](int width, int height, std::vector<Filter> filters = {}, const std::string& entries = "") {
        Picture picture;
        picture.width = width;
        picture.height = height;
        picture.samples = packSamples(samplePicture(width, height), width, 3, 8);
        picture.filters = std::move(filters);
        picture.entries = entries;
        return w.addImage(picture);
    };
    auto greyPicture = [&](int width, int height, int bits, const std::string& entries = "") {
        Picture picture;
        picture.width = width;
        picture.height = height;
        picture.colorSpace = "/DeviceGray";
        picture.bits = bits;
        picture.samples = packSamples(sampleGrey(width, height), width, 1, bits);
        picture.entries = entries;
        return w.addImage(picture);
    };

    p.font("Helvetica-Bold", 18).text(54, 742, "Images");
    p.color(0.45, 0.45, 0.45).font("Helvetica", 9).text(54, 727, "Pictures in grey and in red, green and blue. The black corner is the top-left of each, the white one the bottom-right.");
    p.color(0, 0, 0);

    // At its own size, smaller than it is, and larger.
    p.image(rgbPicture(216, 144), 54, 560, 216, 144);
    note(54, 548, "216 by 144 pixels in 216 by 144 points:", "a pixel to the point");
    p.image(rgbPicture(648, 432), 290, 596, 162, 108);
    note(290, 584, "648 by 432 pixels in 162 by 108 points:", "four pixels to the point, shown smaller");
    p.image(rgbPicture(12, 8), 472, 624, 86, 57.3);
    note(472, 612, "12 by 8 pixels, shown", "larger: its pixels are seen");

    // Grey, with each number of bits to a sample.
    const int bits[] = {1, 2, 4, 8, 16};
    for (int i = 0; i < 5; ++i) {
        const double x = 54 + 102 * i;
        p.image(greyPicture(96, 64, bits[i]), x, 452, 96, 64);
        note(x, 440, "grey, " + std::to_string(bits[i]) + (bits[i] == 1 ? " bit" : " bits") + " to a pixel");
    }

    // /Decode turns the samples round; a picture turned by its matrix; one
    // cut into strips, which have to meet without a line between them.
    p.image(greyPicture(96, 64, 8, "/Decode [1 0]"), 54, 340, 96, 64);
    note(54, 328, "grey with /Decode [1 0]:", "black and white change places");
    p.image(rgbPicture(96, 64, {}, "/Decode [0 1 1 0 0 1]"), 170, 340, 96, 64);
    note(170, 328, "/Decode [0 1 1 0 0 1]:", "the green turned round");
    const std::string turned = rgbPicture(96, 64);
    const double angle = 20 * 3.14159265358979323846 / 180;
    p.raw("q " + path({96 * std::cos(angle), 96 * std::sin(angle), -64 * std::sin(angle), 64 * std::cos(angle), 312, 338}, "cm") + "/" +
          turned + " Do Q");
    note(290, 328, "turned by 20 degrees");
    {
        // Five strips of one picture, each an image of its own, put one
        // under the other where they belong.
        const int width = 96, height = 65, strips = 5;
        const std::vector<int> whole = samplePicture(width, height);
        for (int s = 0; s < strips; ++s) {
            const int rows = height / strips;
            Picture strip;
            strip.width = width;
            strip.height = rows;
            strip.samples = packSamples(std::vector<int>(whole.begin() + s * rows * width * 3, whole.begin() + (s + 1) * rows * width * 3), width, 3, 8);
            p.image(w.addImage(strip), 420, 340 + 64.0 - 64.0 * (s + 1) / strips, 96, 64.0 / strips);
        }
        note(420, 328, "one picture in five strips:", "no line between them");
    }

    // Packed with each filter, and one written into the content.
    Filter png(Filter::Kind::Flate);
    png.predictor = 15;
    png.colors = 3;
    png.columns = 96;
    Filter tiff(Filter::Kind::Lzw);
    tiff.predictor = 2;
    tiff.colors = 3;
    tiff.columns = 96;
    const struct {
        const char* label;
        std::vector<Filter> filters;
    } packed[] = {{"Flate with a PNG predictor", {png}},
                  {"LZW with a TIFF predictor", {tiff}},
                  {"run-length", {Filter::Kind::RunLength}},
                  {"ASCII85 around Flate", {Filter::Kind::Ascii85, Filter::Kind::Flate}}};
    for (int i = 0; i < 4; ++i) {
        p.image(rgbPicture(96, 64, packed[i].filters), 54 + 116 * i, 228, 96, 64);
        note(54 + 116 * i, 216, packed[i].label);
    }
    {
        // An inline image: a board of eight squares each way, a byte each.
        std::string board = "q 64 0 0 64 518 228 cm BI /W 8 /H 8 /BPC 8 /CS /G ID ";
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) board += static_cast<char>((x + y) % 2 ? 235 : 30 + 20 * y);
        }
        p.raw(board + "\nEI Q");
        note(518, 216, "written into", "the content");
    }

    // Text as a clip, and text painted over a picture.
    const std::string bold = p.font("Helvetica-Bold", 60).fontName();
    p.raw("q BT /" + bold + " 60 Tf 7 Tr 54 120 Td (PICTURE) Tj ET " + path({300, 0, 0, 70, 50, 110}, "cm") + "/" + turned + " Do Q");
    note(54, 100, "a picture clipped by text");
    p.image(turned, 380, 116, 96, 64);
    p.color(1, 1, 1).font("Helvetica-Bold", 14).text(392, 142, "text over it");
    p.color(0, 0, 0);
    note(380, 100, "text painted after a picture", "lies on it");
}

// The object that holds a page's content, in a file from the writer.
int contentObject(const std::string& pdf, int pageIndex) {
    auto doc = minipdf::pdf::Document::fromBytes(pdf);
    return doc->page(pageIndex).dict.asDict().get("Contents").asRef().num;
}

// The stream that the composite font with this base font names under `key`
// (/ToUnicode or /Encoding), among a page's resources in a file from the
// writer; 0 when there is none.
int fontStreamObject(const std::string& pdf, int pageIndex, const std::string& baseFont, const char* key) {
    auto doc = minipdf::pdf::Document::fromBytes(pdf);
    const minipdf::pdf::Object fonts = doc->get(doc->page(pageIndex).resources.asDict(), "Font");
    for (const auto& [name, value] : fonts.asDict().items()) {
        const minipdf::pdf::Object font = doc->resolve(value);
        if (!doc->get(font.asDict(), "Subtype").isName("Type0") || !doc->get(font.asDict(), "BaseFont").isName(baseFont)) continue;
        const minipdf::pdf::Object& map = font.asDict().get(key);
        if (map.isRef()) return map.asRef().num;
    }
    return 0;
}

enum class Mode { Plain, Flate, Packed };

using Filters = std::vector<pdfwriter::Filter>;

void apply(Writer& w, Mode mode, const Filters& filters) {
    w.flate = mode != Mode::Plain;
    w.filters = filters;
    w.layout.objectStreams = mode == Mode::Packed;
}

// The tour file with one kind of damage. Empty for a kind that is not known.
std::string broken(const std::string& kind, Mode mode, Filters filters) {
    Writer w;
    // The two kinds that are about composite fonts damage the page of those.
    if (kind == "nomap") {
        compositeSample(w, Maps::Missing);
        apply(w, mode, filters);
        return w.build();
    }
    if (kind == "badmap") {
        compositeSample(w);
        apply(w, mode, filters);
        const std::string good = w.build();
        // The bold font's map is a list with an entry for each code, so
        // that in a plain file the codes of its first half survive. A
        // compressed map loses them all.
        return pdfwriter::corruptStream(good, fontStreamObject(good, 0, "AAAAAB+Sample-Bold", "ToUnicode"));
    }
    // One that damages the page of embedded TrueType fonts.
    if (kind == "badfont") {
        trueTypeSample(w, FontFault::Damaged);
        apply(w, mode, filters);
        return w.build();
    }
    // And two that damage the page of CMaps.
    if (kind == "badcode") {
        cmapSample(w, CodeFault::Spoiled);
        apply(w, mode, filters);
        return w.build();
    }
    if (kind == "badcmap") {
        cmapSample(w);
        apply(w, mode, filters);
        std::string bytes = w.build();
        const int cmap = fontStreamObject(bytes, 0, "BAAAAA+Sample-Regular", "Encoding");
        // In a plain file the damage starts after the first entry of the
        // list of CIDs: the code ranges and the one-byte codes are left,
        // the two-byte codes have lost their CIDs. A compressed CMap loses
        // its second half, and with it everything.
        const size_t list = bytes.find("begincidrange\n", pdfwriter::objectStart(bytes, cmap));
        const size_t end = bytes.find("\nendstream", pdfwriter::objectStart(bytes, cmap));
        if (list == std::string::npos || list > end) return pdfwriter::corruptStream(bytes, cmap);
        for (size_t i = list + 26; i < end; ++i) bytes[i] = static_cast<char>(0xA5 ^ (i * 29));
        return bytes;
    }
    tour(w);
    if (kind == "badflate") filters.clear();
    const bool packedContent = kind == "badflate" || kind == "baddata" || kind == "shortdata" || kind == "nodata";
    if (packedContent && filters.empty() && mode == Mode::Plain) mode = Mode::Flate;
    if (kind == "badobjects" || kind == "badxref") mode = Mode::Packed;
    apply(w, mode, filters);

    if (kind == "shifted") {
        w.layout.offsetError = 7;
        return w.build();
    }
    if (kind == "notrailer") return pdfwriter::withoutTrailer(w.build());
    if (kind == "stub") return w.build().substr(0, 200);
    if (kind == "badpage") {
        const std::string good = w.build();
        return pdfwriter::blankOut(good, contentObject(good, 1));
    }
    if (kind == "truncated") {
        // With each page's object ahead of its content, the cut leaves page 3
        // in the file with half of what is on it, and page 4 not at all. In a
        // packed file the page objects are in object streams; four objects
        // to a stream puts the first of those ahead of the cut.
        w.pageObjectFirst = true;
        w.layout.objectsPerStream = 4;
        const std::string good = w.build();
        return pdfwriter::cutOffInside(good, contentObject(good, 2));
    }
    if (kind == "badflate" || kind == "baddata") {
        const std::string good = w.build();
        return pdfwriter::corruptStream(good, contentObject(good, 1));
    }
    if (kind == "nodata") {
        const std::string good = w.build();
        return pdfwriter::corruptStream(good, contentObject(good, 1), true);
    }
    if (kind == "shortdata") {
        w.shortContentPage = 1;
        return w.build();
    }
    if (kind == "badxref") {
        const std::string good = w.build();
        return pdfwriter::corruptStream(good, pdfwriter::objectOfType(good, "XRef"));
    }
    if (kind == "badobjects") {
        // Six objects to a stream makes three object streams; the last one
        // holds the objects of pages 3 and 4.
        w.layout.objectsPerStream = 6;
        const std::string good = w.build();
        return pdfwriter::corruptStream(good, pdfwriter::objectOfType(good, "ObjStm", 2));
    }
    return "";
}

bool writeFile(const std::string& path, const std::string& bytes) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    return std::fclose(f) == 0 && ok;
}

}  // namespace

int main(int argc, char** argv) {
    Mode mode = Mode::Plain;
    Filters filters;
    bool flate = false;
    pdfwriter::Lock lock;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--lock") {
            const std::string bits = i + 1 < argc ? argv[++i] : "";
            if (bits != "40" && bits != "128") {
                std::fprintf(stderr, "mkpdf: --lock needs the length of the key: 40 or 128\n");
                return 2;
            }
            lock.revision = bits == "40" ? 2 : 3;
            lock.keyBits = std::atoi(bits.c_str());
        } else if (arg == "--password") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "mkpdf: --password needs the password\n");
                return 2;
            }
            lock.userPassword = argv[++i];
            if (lock.revision == 0) lock.revision = 2;
        } else if (arg == "--flate") {
            flate = true;
            if (mode == Mode::Plain) mode = Mode::Flate;
        } else if (arg == "--packed") {
            mode = Mode::Packed;
        } else if (arg == "--filters") {
            std::string why;
            if (i + 1 >= argc || !pdfwriter::parseFilters(argv[++i], filters, &why)) {
                std::fprintf(stderr, "mkpdf: %s\n", why.empty() ? "--filters needs a list of filters, such as a85,flate" : why.c_str());
                return 2;
            }
        } else if (arg.size() > 2 && arg.compare(0, 2, "--") == 0) {
            std::fprintf(stderr, "mkpdf: there is no option %s\n\n%s", arg.c_str(), kUsage);
            return 2;
        } else {
            args.push_back(arg);
        }
    }
    if (flate && !filters.empty()) {
        std::fprintf(stderr, "mkpdf: --flate and --filters both say how to pack the content; give one of them\n");
        return 2;
    }
    const std::string kind = args.empty() ? "" : args[0];

    std::string bytes;
    if (kind == "font" && args.size() == 2) {
        bytes = ttfwriter::write(samplefont::make());
    } else if (kind == "broken" && args.size() == 3) {
        bytes = broken(args[1], mode, filters);
        if (bytes.empty()) {
            std::fprintf(stderr, "mkpdf: there is no kind of damage called %s\n\n%s", args[1].c_str(), kUsage);
            return 2;
        }
    } else {
        Writer w;
        if (kind == "hello" && args.size() == 2) {
            hello(w);
        } else if (kind == "tour" && args.size() == 2) {
            tour(w);
        } else if (kind == "glyphs" && args.size() == 2) {
            glyphs(w);
        } else if (kind == "columns" && args.size() == 2) {
            columnsSample(w);
        } else if (kind == "text" && args.size() == 2) {
            textSample(w);
        } else if (kind == "composite" && args.size() == 2) {
            compositeSample(w);
        } else if (kind == "cmaps" && args.size() == 2) {
            cmapSample(w);
        } else if (kind == "sizes" && args.size() == 2) {
            sizesSample(w);
        } else if (kind == "shapes" && args.size() == 2) {
            shapesSample(w);
        } else if (kind == "evenodd" && args.size() == 2) {
            evenOddSample(w);
        } else if (kind == "lines" && args.size() == 2) {
            linesSample(w);
        } else if (kind == "joins" && args.size() == 2) {
            joinsSample(w);
        } else if (kind == "images" && args.size() == 2) {
            imagesSample(w);
        } else if (kind == "truetype" && args.size() == 2) {
            trueTypeSample(w);
        } else if (kind == "book" && args.size() == 3) {
            const int pages = std::atoi(args[1].c_str());
            if (pages < 1 || pages > 100000) {
                std::fprintf(stderr, "mkpdf: the page count must be between 1 and 100000\n");
                return 2;
            }
            book(w, pages);
        } else {
            std::fputs(kUsage, stderr);
            return 2;
        }
        apply(w, mode, filters);
        w.layout.lock = lock;
        bytes = w.build();
    }
    if (!writeFile(args.back(), bytes)) {
        std::fprintf(stderr, "mkpdf: cannot write %s\n", args.back().c_str());
        return 1;
    }
    return 0;
}
