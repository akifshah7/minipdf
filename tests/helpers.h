#pragma once

#include <algorithm>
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

// A file path next to the test program, for tests that need a real file.
std::string tempPath(const std::string& name);
