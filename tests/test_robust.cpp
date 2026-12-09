#include <algorithm>
#include <cstdint>
#include <string>

#include "check.h"
#include "helpers.h"
#include "pdf/error.h"
#include "pdf/text.h"
#include "render/glyphcache.h"
#include "render/renderer.h"

using namespace minipdf;

namespace {

// A small repeatable random number generator, so a failure can be rerun.
struct Random {
    uint64_t state;
    uint32_t next() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(state >> 33);
    }
    size_t below(size_t n) { return n ? next() % n : 0; }
};

// Written plain (0), with compressed content (1), or with the objects and
// the cross-reference data in compressed streams as well (2). With a list of
// filters, such as "a85,lzw", every stream that is packed is packed with
// those instead of Flate.
std::string sample(int mode = 0, const char* filters = nullptr) {
    pdfwriter::Writer w;
    w.setInfo("Sample", "test");
    w.pagesPerNode = 2;
    w.indirectLength = true;
    w.flate = mode >= 1;
    w.layout.objectStreams = mode == 2;
    w.layout.objectsPerStream = 4;
    if (filters) {
        std::string error;
        CHECK(pdfwriter::parseFilters(filters, w.filters, &error));
        w.layout.structureFilters = w.filters;
        // A predictor on the cross-reference stream goes by its rows of seven bytes.
        for (pdfwriter::Filter& f : w.layout.structureFilters) {
            if (f.predictor != 1) {
                f.colors = 1;
                f.columns = 7;
            }
        }
    }
    for (int i = 0; i < 3; ++i) {
        pdfwriter::Page& p = w.addPage();
        p.font("Helvetica-Bold", 20).text(72, 700, "Heading " + std::to_string(i));
        p.font("Times-Roman", 11).paragraph(72, 670, 400, 14, "Some running text (with parentheses) and \\ a backslash, long enough to wrap onto a second line of the page.");
        p.raw("q 2 0 0 2 10 10 cm BT /F1 9 Tf 1 0 0.2 1 30 40 Tm [(kern) -120 (ed)] TJ T* (x) ' ET Q 0 0 5 5 re f "
              "3 w 1 j 20 20 m 90 60 l 40 80 120 80 150 20 c S 0.5 w 2 j 200 20 30 40 re B");
    }
    return w.build();
}

// Opens the bytes and reads, extracts and draws every page. Whatever the
// bytes are, this may only finish or throw PdfError. Returns the number of
// glyphs it drew, or -1 when the file would not open.
long exercise(const std::string& bytes, GlyphCache& cache) {
    long glyphs = 0;
    try {
        auto doc = pdf::Document::fromBytes(bytes);
        doc->info("Title");
        for (int i = 0; i < doc->pageCount() && i < 8; ++i) {
            pdf::PageContent content = pdf::interpretPage(*doc, i);
            pdf::extractText(content.list);
            int w, h;
            const Matrix m = pageToDevice(doc->page(i), 0.25, &w, &h);
            if (w > 2000 || h > 2000) continue;
            Pixmap page(w, h, 0xFFFFFFFF);
            drawDisplayList(content.list, m, page, cache);
            glyphs += static_cast<long>(content.glyphs);
        }
    } catch (const pdf::PdfError&) {
        return -1;
    }
    return glyphs;
}

}  // namespace

namespace {

// Opens `rounds` randomly damaged copies of a file and reads and draws their
// pages. Returns how many opened and how many still showed text.
struct Survivors {
    int opened = 0, drewText = 0;
};

Survivors damageAtRandom(const std::string& good, int rounds, uint64_t seed) {
    GlyphCache cache;
    const long intact = exercise(good, cache);
    CHECK(intact > 300);
    Random random{seed};

    int opened = 0, drewText = 0;
    for (int round = 0; round < rounds; ++round) {
        std::string bytes = good;
        const size_t edits = 1 + random.below(4);
        // Edits that change the file's length move everything after them, so
        // the cross-reference table no longer fits and little else is reached.
        // Three rounds in four therefore only change bytes in place.
        const size_t kinds = round % 4 == 0 ? 7 : 4;
        for (size_t e = 0; e < edits; ++e) {
            const size_t at = random.below(bytes.size());
            switch (random.below(kinds)) {
                case 0:  // any byte
                    bytes[at] = static_cast<char>(random.next());
                    break;
                case 1:  // a character that matters to the syntax
                    bytes[at] = "<>[]()/% \n0123456789R-."[random.below(24)];
                    break;
                case 2: {  // a stretch copied over another
                    const std::string piece = bytes.substr(random.below(bytes.size()), random.below(40));
                    bytes.replace(at, std::min(piece.size(), bytes.size() - at), piece, 0, bytes.size() - at);
                    break;
                }
                case 3: {  // a number turned into a huge one
                    size_t digit = bytes.find_first_of("0123456789", at);
                    for (int i = 0; i < 9 && digit != std::string::npos && digit < bytes.size(); ++i) {
                        const char c = bytes[digit];
                        if (c != ' ' && c != '.' && (c < '0' || c > '9')) break;
                        bytes[digit++] = '9';
                    }
                    break;
                }
                case 4:  // the file cut short
                    bytes.resize(at);
                    break;
                case 5:  // a stretch dropped
                    bytes.erase(at, random.below(40));
                    break;
                case 6:  // a stretch repeated
                    bytes.insert(at, bytes.substr(random.below(bytes.size()), random.below(60)));
                    break;
            }
            if (bytes.empty()) break;
        }
        const long glyphs = exercise(bytes, cache);
        opened += glyphs >= 0 ? 1 : 0;
        drewText += glyphs > 0 ? 1 : 0;
    }
    return {opened, drewText};
}

}  // namespace

TEST(robust_against_damaged_files) {
    // Getting through without crashing or hanging is the test. The counts
    // show that the damage reached the code behind opening the file as well.
    const int rounds = 20000;
    const Survivors plain = damageAtRandom(sample(), rounds, 20240229);
    CHECK(plain.opened > rounds / 2);
    CHECK(plain.drewText > rounds / 2);
}

TEST(robust_against_damaged_compressed_files) {
    // The same for compressed content, and for objects and cross-reference
    // data in compressed streams, where one changed byte spoils far more.
    const int rounds = 8000;
    const Survivors flate = damageAtRandom(sample(1), rounds, 77);
    CHECK(flate.opened > rounds / 2);
    CHECK(flate.drewText > rounds / 2);
    const Survivors packed = damageAtRandom(sample(2), rounds, 78);
    CHECK(packed.opened > rounds / 2);
    CHECK(packed.drewText > rounds / 2);
}

TEST(robust_against_damaged_files_packed_with_other_filters) {
    // And for the other filters, alone and one inside another, around the
    // content only and around the objects and cross-reference data as well.
    const int rounds = 2000;
    uint64_t seed = 300;
    GlyphCache cache;
    for (const char* filters : {"hex", "a85", "rl", "lzw", "lzw:png", "a85,lzw:tiff", "hex,rl,flate:png"}) {
        for (int mode = 1; mode <= 2; ++mode) {
            const std::string good = sample(mode, filters);
            const Survivors survivors = damageAtRandom(good, rounds, seed++);
            CHECK(survivors.opened > rounds / 2);
            CHECK(survivors.drewText > rounds / 2);
            for (size_t length = 0; length < good.size(); length += 11) exercise(good.substr(0, length), cache);
        }
    }
}

TEST(robust_against_damaged_fonts_and_text_state) {
    // Fonts with encodings, /Differences, widths and ToUnicode maps of their
    // own, and text in every render mode with clipping: damage there reaches
    // the font loader, the map reader, the outlines and the clipping masks.
    pdfwriter::Writer w;
    w.flate = true;
    const std::string map = "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n1 begincodespacerange <00> <FF> "
                            "endcodespacerange\n2 beginbfchar\n<01> <00660069>\n<41> <D835DC4E>\nendbfchar\n"
                            "2 beginbfrange\n<61> <7A> <0041>\n<30> <32> [<0058> <00590059> <005A>]\nendbfrange\nendcmap end end\n";
    const std::string mapped = w.addFont("/Subtype /Type1 /BaseFont /ABCDEF+Subset /FirstChar 1 /LastChar 122 /Widths [500 600 "
                                         "700] /FontDescriptor << /Flags 4 /MissingWidth 400 >> /Encoding << /BaseEncoding "
                                         "/MacRomanEncoding /Differences [1 /fi /g2 65 /uni0152 /Lslash /nosuch 97 /eacute] >>", map);
    const std::string symbol = w.addFont("/Subtype /Type1 /BaseFont /Symbol /Encoding << /Differences [98 /omega /a1] >>");
    for (int i = 0; i < 2; ++i) {
        pdfwriter::Page& p = w.addPage();
        p.font("Times-BoldItalic", 14).text(72, 720, "Heading " + std::to_string(i));
        p.raw("0.2 0.4 0.9 rg 0.9 0.1 0.1 RG 1.5 w BT /" + mapped + " 30 Tf 72 650 Td 1 Tr (\\001Aabc) Tj 2 Tr 3 Tc (012z) Tj ET");
        p.raw("q BT /" + mapped + " 60 Tf 72 560 Td 5 Tr (Clip) Tj 7 Tr 20 Tw ( me) Tj ET BT /" + symbol +
              " 9 Tf 0 Tr 60 Tz 72 580 Td (abgdezhqiklmnxoprstufcyw) Tj [(S)-300(P)-300(A)-300(C)-300(E)-300(D)] TJ ET "
              "BT /" + symbol + " 300 Tf 4 Tr 10 300 Td (W) Tj ET BT /F1 8 Tf 0 Tr 40 420 Td (inside both) Tj ET Q");
        p.font("ZapfDingbats", 12).text(72, 200, "!\"#$%");
        p.font("Times-Roman", 10).paragraph(72, 180, 400, 12,
                                            "Enough running text below it all to count as a page of text: accents in "
                                            "WinAnsi such as \351 and \374, a dash \227 and a quote \223 here \224, "
                                            "over several lines so that damage has something to hit.");
    }
    const std::string good = w.build();
    GlyphCache cache;
    CHECK(exercise(good, cache) > 60);
    const int rounds = 6000;
    const Survivors survivors = damageAtRandom(good, rounds, 500);
    CHECK(survivors.opened > rounds / 2);
    CHECK(survivors.drewText > rounds / 2);
    for (size_t length = 0; length < good.size(); length += 5) exercise(good.substr(0, length), cache);
}

TEST(robust_against_damaged_composite_fonts) {
    // Composite fonts: damage here reaches the reading of two-byte codes,
    // the /W array, the descendant font and ToUnicode maps of every form.
    // Once with everything in the open, where a changed byte lands in a
    // dictionary, an array or the text of a map, and once compressed.
    for (int packed = 0; packed < 2; ++packed) {
        pdfwriter::Writer w;
        w.flate = packed == 1;
        const std::string head = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n/CMapType 2 def\n"
                                 "1 begincodespacerange\n<0000> <FFFF>\nendcodespacerange\n";
        const std::string tail = "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
        pdfwriter::CompositeFont listed;
        listed.baseFont = "ABCDEF+Listed-Bold";
        listed.cidEntries = "/DW 500 /W [3 [278 300] 36 [667 667 722 722 667 611] 68 93 556 100 [1000 250] 65535 65535 10]";
        listed.toUnicode = head + "3 beginbfchar\n<0003> <0020>\n<0064> <00660069>\n<0065> <D83DDE00>\nendbfchar\n"
                                  "2 beginbfrange\n<0024> <003D> <0041>\n<0044> <005D> <0061>\nendbfrange\n" + tail;
        pdfwriter::CompositeFont arrayed;
        arrayed.baseFont = "ABCDEF+ArrayedMono";
        arrayed.flags = 5;
        arrayed.cidSubtype = "CIDFontType0";
        arrayed.cidEntries = "/DW 600";
        arrayed.toUnicode = head + "2 beginbfrange\n<0001> <0004> [<0058> <00590059> <005A> <03A9>]\n<0100> <01FF> <0100>\n"
                                   "endbfrange\n" + tail;
        pdfwriter::CompositeFont bare;   // no map at all
        bare.baseFont = "ABCDEF+Bare";
        bare.cidEntries = "/W [1 500 600]";
        // A CMap of the file's own with codes of one and two bytes, built
        // on a second one; and a font written down the page.
        pdfwriter::CompositeFont mixed;
        mixed.baseFont = "ABCDEF+Mixed";
        mixed.cidEntries = "/DW 1000 /W [1 95 500]";
        mixed.cmapName = "Mixed-H";
        mixed.cmap = head + "/Mixed-Base usecmap\n/CMapName /Mixed-H def\n/WMode 0 def\n1 begincodespacerange\n<8140> <9FFC>\n"
                            "endcodespacerange\n2 begincidrange\n<8140> <817E> 200\n<8240> <827E> 300\nendcidrange\n"
                            "1 begincidchar\n<41> 7\nendcidchar\n1 beginnotdefrange\n<00> <1F> 1\nendnotdefrange\n" + tail;
        mixed.baseCMapName = "Mixed-Base";
        mixed.baseCMap = head + "/CMapName /Mixed-Base def\n1 begincodespacerange\n<00> <80>\nendcodespacerange\n"
                                "1 begincidrange\n<20> <7E> 1\nendcidrange\n" + tail;
        mixed.toUnicode = head + "2 beginbfrange\n<20> <7E> <0020>\n<8140> <817E> <03B1>\nendbfrange\n" + tail;
        pdfwriter::CompositeFont down;
        down.baseFont = "ABCDEF+Down";
        down.encoding = "/Identity-V";
        down.cidEntries = "/DW 1000 /W [36 [667 722]] /DW2 [850 -1100] /W2 [36 [-700 300 800] 40 60 -900 500 880]";
        down.toUnicode = head + "1 beginbfrange\n<0020> <007E> <0020>\nendbfrange\n" + tail;
        const std::string a = w.addFont(listed), b = w.addFont(arrayed), c = w.addFont(bare), d = w.addFont(mixed),
                          e = w.addFont(down);
        for (int i = 0; i < 2; ++i) {
            pdfwriter::Page& p = w.addPage();
            p.font("Helvetica-Bold", 14).text(72, 720, "Heading " + std::to_string(i));
            double y = 690;
            for (int line = 0; line < 6; ++line, y -= 16) {
                p.raw("BT /" + a + " 11 Tf 72 " + std::to_string(static_cast<int>(y)) +
                      " Td [<002400250003004400450046> -120 <0047004800030064006500650003> 30 <0049004A004B004C004D>] TJ "
                      "1 Tc 3 Tw <FFFF0003002600270028> Tj ET");
            }
            p.raw("0.2 0.4 0.9 rg 0.9 0.1 0.1 RG 1.2 w BT /" + b + " 24 Tf 72 560 Td 1 Tr <0001000200030004> Tj 2 Tr 120 Tz "
                  "(\\001\\000\\001\\101\\001\\377) Tj ET");
            p.raw("q BT /" + a + " 48 Tf 72 480 Td 5 Tr <00260044004500460047> Tj ET BT /" + c +
                  " 7 Tf 0 Tr 72 490 Td <000100020003000400050006000700080009000A> Tj <00> Tj ET Q");
            p.raw("BT /" + d + " 10 Tf 300 600 Td 2 Tw <41424320 8140 8141 44 05 8240 FF 45 8120 46> Tj [<8142> 80 <47 48>] TJ ET "
                  "BT /" + e + " 9 Tf 500 700 Td <002400250026002700280029> Tj -14 0 Td 1 Tc [<0030> 300 <0031>] TJ ET");
            p.font("Times-Roman", 10).paragraph(72, 440, 400, 12,
                                                "Running text in a simple font below the composite ones, over several "
                                                "lines, so that the page counts as text whatever becomes of the fonts "
                                                "above it and the damage has plenty to land on besides them.");
        }
        const std::string good = w.build();
        GlyphCache cache;
        CHECK(exercise(good, cache) > 300);
        const int rounds = 5000;
        const Survivors survivors = damageAtRandom(good, rounds, 900 + static_cast<uint64_t>(packed));
        CHECK(survivors.opened > rounds / 2);
        CHECK(survivors.drewText > rounds / 2);
        for (size_t length = 0; length < good.size(); length += 5) exercise(good.substr(0, length), cache);
    }
}

TEST(robust_against_cut_off_files) {
    GlyphCache cache;
    for (int mode = 0; mode < 3; ++mode) {
        const std::string good = sample(mode);
        for (size_t length = 0; length < good.size(); length += 7) exercise(good.substr(0, length), cache);
        // The same with the end of the file kept, so the cross-reference
        // data is found but points into what is now missing or shifted.
        const size_t tail = mode == 2 ? good.rfind(" 0 obj\n<< /Type /XRef") - 2 : good.rfind("xref");
        for (size_t cut = 0; cut < tail; cut += 13) exercise(good.substr(0, cut) + good.substr(tail), cache);
    }
    CHECK(true);
}
