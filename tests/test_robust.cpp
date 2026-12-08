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
// the cross-reference data in compressed streams as well (2).
std::string sample(int mode = 0) {
    pdfwriter::Writer w;
    w.setInfo("Sample", "test");
    w.pagesPerNode = 2;
    w.indirectLength = true;
    w.flate = mode >= 1;
    w.layout.objectStreams = mode == 2;
    w.layout.objectsPerStream = 4;
    for (int i = 0; i < 3; ++i) {
        pdfwriter::Page& p = w.addPage();
        p.font("Helvetica-Bold", 20).text(72, 700, "Heading " + std::to_string(i));
        p.font("Times-Roman", 11).paragraph(72, 670, 400, 14, "Some running text (with parentheses) and \\ a backslash, long enough to wrap onto a second line of the page.");
        p.raw("q 2 0 0 2 10 10 cm BT /F1 9 Tf 1 0 0.2 1 30 40 Tm [(kern) -120 (ed)] TJ T* (x) ' ET Q 0 0 5 5 re f");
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
