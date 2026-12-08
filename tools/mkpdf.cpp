// Writes sample PDF files for trying and testing the viewer.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "pdf/document.h"
#include "pdfwriter.h"

using pdfwriter::num;
using pdfwriter::Page;
using pdfwriter::Writer;

namespace {

const char* const kUsage =
    "mkpdf - writes sample PDF files for minipdf\n"
    "\n"
    "  mkpdf [--flate | --packed] hello OUT.pdf\n"
    "                           one page with a few lines of text\n"
    "  mkpdf [--flate | --packed] tour OUT.pdf\n"
    "                           four pages: fonts, sizes, colours, text operators,\n"
    "                           a rotated page with a crop box, and an A4 page\n"
    "  mkpdf [--flate | --packed] book N OUT.pdf\n"
    "                           N pages of running text\n"
    "  mkpdf [--flate | --packed] broken KIND OUT.pdf\n"
    "                           the tour file with one KIND of damage:\n"
    "      shifted              every offset in the cross-reference data is 7 too high\n"
    "      truncated            the file ends half way through the content of page 3\n"
    "      notrailer            the cross-reference data, trailer and startxref are gone\n"
    "      badpage              the content of page 2 is overwritten with zero bytes\n"
    "      stub                 only the first 200 bytes are left: no page survives\n"
    "      badflate             the second half of page 2's compressed content is\n"
    "                           overwritten (implies --flate)\n"
    "      badobjects           the same for the object stream that holds pages 3 and 4\n"
    "                           (implies --packed)\n"
    "      badxref              the same for the cross-reference stream (implies --packed)\n"
    "\n"
    "Without an option the file is plain PDF 1.4 that can be read in a text editor.\n"
    "  --flate    compress the pages' content with Flate\n"
    "  --packed   what newer programs write (PDF 1.5): the content compressed, and the\n"
    "             objects and the cross-reference data packed into compressed streams\n";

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
        p.raw("BT /" + f + " 10 Tf 72 185 Td (A blue rectangle belongs above this line; shapes are not drawn yet.) Tj ET");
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

// The object that holds a page's content, in a file from the writer.
int contentObject(const std::string& pdf, int pageIndex) {
    auto doc = minipdf::pdf::Document::fromBytes(pdf);
    return doc->page(pageIndex).dict.asDict().get("Contents").asRef().num;
}

enum class Mode { Plain, Flate, Packed };

void apply(Writer& w, Mode mode) {
    w.flate = mode != Mode::Plain;
    w.layout.objectStreams = mode == Mode::Packed;
}

// The tour file with one kind of damage. Empty for a kind that is not known.
std::string broken(const std::string& kind, Mode mode) {
    Writer w;
    tour(w);
    if (kind == "badflate" && mode == Mode::Plain) mode = Mode::Flate;
    if (kind == "badobjects" || kind == "badxref") mode = Mode::Packed;
    apply(w, mode);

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
    if (kind == "badflate") {
        const std::string good = w.build();
        return pdfwriter::corruptStream(good, contentObject(good, 1));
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
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--flate") mode = Mode::Flate;
        else if (arg == "--packed") mode = Mode::Packed;
        else args.push_back(arg);
    }
    const std::string kind = args.empty() ? "" : args[0];

    std::string bytes;
    if (kind == "broken" && args.size() == 3) {
        bytes = broken(args[1], mode);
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
        apply(w, mode);
        bytes = w.build();
    }
    if (!writeFile(args.back(), bytes)) {
        std::fprintf(stderr, "mkpdf: cannot write %s\n", args.back().c_str());
        return 1;
    }
    return 0;
}
