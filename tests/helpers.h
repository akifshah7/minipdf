#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>

#include "pdf/content.h"
#include "pdf/document.h"
#include "pdfwriter.h"
#include "render/pixmap.h"

// The font resources every test page gets: /F1 Helvetica, /F2 Times-Roman,
// /F3 Courier.
inline const char* standardFonts() {
    return "/F1 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >> "
           "/F2 << /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding >> "
           "/F3 << /Type /Font /Subtype /Type1 /BaseFont /Courier /Encoding /WinAnsiEncoding >> ";
}

// A one-page PDF with the given content stream. `pageEntries` is added to the
// page dictionary and `fonts` to its font resources.
inline std::string onePagePdf(const std::string& content, const std::string& mediaBox = "[0 0 612 792]",
                              const std::string& pageEntries = "", const std::string& fonts = "") {
    pdfwriter::RawPdf pdf;
    const int catalog = pdf.reserve();
    const int pages = pdf.reserve();
    const int page = pdf.reserve();
    const int contents = pdf.addStream("", content);
    pdf.define(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R >>");
    pdf.define(pages, "<< /Type /Pages /Kids [" + std::to_string(page) + " 0 R] /Count 1 >>");
    pdf.define(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox " + mediaBox +
                         " /Contents " + std::to_string(contents) + " 0 R /Resources << /Font << " + standardFonts() +
                         fonts + ">> >> " + pageEntries + " >>");
    return pdf.build(catalog);
}

// The parsed first page of a one-page PDF with the given content.
inline minipdf::pdf::PageContent contentOf(const std::string& content, const std::string& fonts = "") {
    auto doc = minipdf::pdf::Document::fromBytes(onePagePdf(content, "[0 0 612 792]", "", fonts));
    return minipdf::pdf::interpretPage(*doc, 0);
}

// The bounds of the pixels with ink on them; x1 and y1 are exclusive.
struct InkBox {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    long pixels = 0;
};

// A pixel counts as inked once any colour channel is at least a quarter away
// from white.
inline InkBox inkBox(const minipdf::Pixmap& p) {
    InkBox box{p.w, p.h, 0, 0, 0};
    for (int y = 0; y < p.h; ++y) {
        for (int x = 0; x < p.w; ++x) {
            const uint32_t v = p.at(x, y);
            if ((v & 0xFF) > 191 && ((v >> 8) & 0xFF) > 191 && ((v >> 16) & 0xFF) > 191) continue;
            box.x0 = std::min(box.x0, x);
            box.y0 = std::min(box.y0, y);
            box.x1 = std::max(box.x1, x + 1);
            box.y1 = std::max(box.y1, y + 1);
            ++box.pixels;
        }
    }
    return box;
}

// Text that looks like PDF content: words from a small list, with now and
// then a byte of any value. tests/zlib_vectors.h and tests/filter_vectors.h
// were made from the same generator, so it must not change.
inline std::string generate(size_t n, uint32_t seed) {
    static const char* const words[] = {"the", "page", "stream", "object", "0 0 1 rg", "BT /F1 12 Tf", "Td", "(Hello) Tj",
                                        "ET", "endobj", "72 700", "<<", ">>", "/Length", "q 1 0 0 1 0 0 cm Q", "\n"};
    std::string out;
    uint32_t state = seed;
    while (out.size() < n) {
        state = state * 1103515245u + 12345u;
        const uint32_t r = (state >> 16) & 0x7FFF;
        if (r % 23 == 0) {
            out += static_cast<char>(r & 0xFF);
        } else {
            out += words[r % 16];
            out += ' ';
        }
    }
    out.resize(n);
    return out;
}

// Bytes with no pattern to them. tests/filter_vectors.h uses this one too.
inline std::string noise(size_t n, uint32_t seed) {
    std::string out;
    uint32_t state = seed;
    for (size_t i = 0; i < n; ++i) {
        state = state * 1664525u + 1013904223u;
        out += static_cast<char>(state >> 24);
    }
    return out;
}

inline std::string fromHex(const char* hex) {
    std::string out;
    auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) out += static_cast<char>(digit(hex[i]) * 16 + digit(hex[i + 1]));
    return out;
}

// Bytes in runs of 1 to 200 of the same value, with single bytes between
// some of them. tests/filter_vectors.h was made from it as well.
inline std::string runsOf(size_t n, uint32_t seed) {
    std::string out;
    uint32_t state = seed;
    while (out.size() < n) {
        state = state * 1664525u + 1013904223u;
        const uint32_t length = (state >> 8) % 7 == 0 ? 1 + (state >> 12) % 200 : 1 + (state >> 12) % 6;
        out.append(length, static_cast<char>(state >> 24));
    }
    out.resize(n);
    return out;
}

// A file path next to the test program, for tests that need a real file.
std::string tempPath(const std::string& name);
