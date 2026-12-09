#include "pdfwriter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "deflate.h"
#include "font/metrics.h"
#include "pdf/encoding.h"

namespace pdfwriter {

std::string num(double v) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.4f", v);
    std::string s = buf;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}

std::string literal(const std::string& text) {
    std::string out = "(";
    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c == '(' || c == ')' || c == '\\') {
            out += '\\';
            out += ch;
        } else if (c < 32 || c > 126) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\%03o", c);
            out += buf;
        } else {
            out += ch;
        }
    }
    return out + ")";
}

int RawPdf::reserve() {
    bodies_.emplace_back();
    return static_cast<int>(bodies_.size());
}

void RawPdf::define(int number, std::string body) { bodies_[static_cast<size_t>(number - 1)] = std::move(body); }

int RawPdf::add(std::string body) {
    const int n = reserve();
    define(n, std::move(body));
    return n;
}

int RawPdf::addStream(const std::string& dictEntries, const std::string& data, bool flate) {
    return addStream(dictEntries, data, flate ? std::vector<Filter>{Filter::Kind::Flate} : std::vector<Filter>());
}

int RawPdf::addStream(const std::string& dictEntries, const std::string& data, const std::vector<Filter>& filters) {
    const PackedStream packed = pack(data, filters);
    return add("<< /Length " + std::to_string(packed.data.size()) + " " +
               (packed.entries.empty() ? std::string() : packed.entries + " ") + dictEntries + " >>\nstream\n" +
               packed.data + "\nendstream");
}

namespace {

bool isStream(const std::string& body) {
    return body.size() >= 9 && body.compare(body.size() - 9, 9, "endstream") == 0;
}

std::string streamObject(const std::string& dictEntries, const std::string& data, const std::vector<Filter>& filters) {
    const PackedStream packed = pack(data, filters);
    return "<< " + dictEntries + (packed.entries.empty() ? std::string() : " " + packed.entries) + " /Length " +
           std::to_string(packed.data.size()) + " >>\nstream\n" + packed.data + "\nendstream";
}

}  // namespace

std::string RawPdf::build(int root, const std::string& trailerEntries, const Layout& layout) const {
    if (!layout.objectStreams) {
        std::string out = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
        std::vector<size_t> offsets;
        for (size_t i = 0; i < bodies_.size(); ++i) {
            offsets.push_back(out.size());
            out += std::to_string(i + 1) + " 0 obj\n" + bodies_[i] + "\nendobj\n";
        }
        const size_t xref = out.size();
        out += "xref\n0 " + std::to_string(bodies_.size() + 1) + "\n0000000000 65535 f \n";
        for (size_t offset : offsets) {
            char line[32];
            std::snprintf(line, sizeof line, "%010zu 00000 n \n", offset + static_cast<size_t>(layout.offsetError));
            out += line;
        }
        out += "trailer\n<< /Size " + std::to_string(bodies_.size() + 1) + " /Root " + std::to_string(root) + " 0 R " +
               trailerEntries + " >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
        return out;
    }

    // Where each object ended up: at an offset of its own, or as the
    // `second`-th object of object stream `first`.
    struct Place {
        int kind = 0;  // as in a cross-reference stream: 0 free, 1 at an offset, 2 in an object stream
        size_t first = 0, second = 0;
    };
    std::string out = "%PDF-1.5\n%\xE2\xE3\xCF\xD3\n";
    // The cross-reference stream gets a PNG predictor before Flate, as most
    // programs write it: each row as its difference from the row above
    // ("Up"), which is what makes the offsets compress.
    const size_t rowSize = 7;
    std::vector<Filter> objectFilters = layout.structureFilters, xrefFilters = layout.structureFilters;
    if (layout.structureFilters.empty() && layout.compressStructure) {
        objectFilters = xrefFilters = {Filter::Kind::Flate};
        xrefFilters[0].predictor = 12;
        xrefFilters[0].columns = static_cast<int>(rowSize);
    }
    std::vector<Place> places(bodies_.size() + 1);
    auto write = [&](size_t number, const std::string& body) {
        if (places.size() <= number) places.resize(number + 1);
        places[number] = {1, out.size(), 0};
        out += std::to_string(number) + " 0 obj\n" + body + "\nendobj\n";
    };
    size_t nextNumber = bodies_.size() + 1;
    std::vector<size_t> waiting;  // objects for the next object stream
    auto flush = [&] {
        if (waiting.empty()) return;
        const size_t stream = nextNumber++;
        std::string index, objects;
        for (size_t i = 0; i < waiting.size(); ++i) {
            const std::string& body = bodies_[waiting[i] - 1];
            index += std::to_string(waiting[i]) + " " + std::to_string(objects.size()) + " ";
            objects += (body.empty() ? std::string("null") : body) + "\n";
            places[waiting[i]] = {2, stream, i};
        }
        write(stream, streamObject("/Type /ObjStm /N " + std::to_string(waiting.size()) + " /First " +
                                       std::to_string(index.size()),
                                   index + objects, objectFilters));
        waiting.clear();
    };
    for (size_t number = 1; number <= bodies_.size(); ++number) {
        if (isStream(bodies_[number - 1])) {
            write(number, bodies_[number - 1]);
            continue;
        }
        waiting.push_back(number);
        if (static_cast<int>(waiting.size()) >= layout.objectsPerStream) flush();
    }
    flush();

    // The cross-reference stream: one row for each object, with its kind and
    // two numbers, as /W says: 1, 4 and 2 bytes.
    const size_t xrefNumber = nextNumber++;
    const size_t xrefOffset = out.size();
    places.resize(xrefNumber + 1);
    places[xrefNumber] = {1, xrefOffset, 0};
    places[0] = {0, 0, 65535};
    std::string rows;
    for (const Place& place : places) {
        const size_t first = place.kind == 1 ? place.first + static_cast<size_t>(layout.offsetError) : place.first;
        rows += static_cast<char>(place.kind);
        for (int shift = 24; shift >= 0; shift -= 8) rows += static_cast<char>(first >> shift);
        rows += static_cast<char>(place.second >> 8);
        rows += static_cast<char>(place.second);
    }
    const std::string entries = "/Type /XRef /Size " + std::to_string(places.size()) + " /W [1 4 2] /Root " +
                                std::to_string(root) + " 0 R " + trailerEntries;
    out += std::to_string(xrefNumber) + " 0 obj\n" + streamObject(entries, rows, xrefFilters) +
           "\nendobj\nstartxref\n" + std::to_string(xrefOffset) + "\n%%EOF\n";
    return out;
}

size_t objectStart(const std::string& pdf, int number) {
    const size_t at = pdf.find("\n" + std::to_string(number) + " 0 obj\n");
    return at == std::string::npos ? pdf.size() : at + 1;
}

size_t objectEnd(const std::string& pdf, int number) {
    const size_t at = pdf.find("\nendobj\n", objectStart(pdf, number));
    return at == std::string::npos ? pdf.size() : at + 8;
}

std::string shiftOffsets(const std::string& pdf, int by) {
    std::string out = pdf;
    size_t line = out.rfind("\nxref\n");
    if (line == std::string::npos) return out;
    line = out.find('\n', line + 6) + 1;  // past "xref" and the "0 N" line
    // Entries are 20 bytes: a 10-digit offset, a generation, and n or f.
    for (; line + 20 <= out.size() && out[line + 10] == ' ' && out[line + 19] == '\n'; line += 20) {
        if (out[line + 17] != 'n') continue;
        char moved[16];
        std::snprintf(moved, sizeof moved, "%010ld", std::atol(out.substr(line, 10).c_str()) + by);
        out.replace(line, 10, moved, 10);
    }
    return out;
}

std::string cutOffInside(const std::string& pdf, int number) {
    const size_t start = objectStart(pdf, number), end = objectEnd(pdf, number);
    return pdf.substr(0, start + (end - start) / 2);
}

std::string withoutTrailer(const std::string& pdf) {
    // startxref says where the cross-reference table or stream starts.
    const size_t at = pdf.rfind("startxref\n");
    if (at == std::string::npos) return pdf;
    const size_t start = static_cast<size_t>(std::atol(pdf.c_str() + at + 10));
    return start < pdf.size() ? pdf.substr(0, start) : pdf;
}

std::string blankOut(const std::string& pdf, int number) {
    std::string out = pdf;
    const size_t start = objectStart(pdf, number), end = objectEnd(pdf, number);
    out.replace(start, end - start, end - start, '\0');
    return out;
}

std::string corruptStream(const std::string& pdf, int number, bool whole) {
    std::string out = pdf;
    const size_t start = objectStart(pdf, number);
    const size_t data = pdf.find("\nstream\n", start);
    const size_t end = pdf.find("\nendstream\nendobj\n", data);
    if (data == std::string::npos || end == std::string::npos || end > objectEnd(pdf, number)) return out;
    const size_t from = data + 8, size = end - from;
    for (size_t i = whole ? 0 : size / 2; i < size; ++i) out[from + i] = static_cast<char>(0xA5 ^ (i * 29));
    return out;
}

int objectOfType(const std::string& pdf, const std::string& type, int nth) {
    const std::string marker = " 0 obj\n<< /Type /" + type + " ";
    size_t at = 0;
    for (;;) {
        at = pdf.find(marker, at);
        if (at == std::string::npos) return 0;
        size_t digits = at;
        while (digits > 0 && pdf[digits - 1] >= '0' && pdf[digits - 1] <= '9') --digits;
        if (nth-- == 0) return std::atoi(pdf.substr(digits, at - digits).c_str());
        at += marker.size();
    }
}

std::string Page::setup() {
    std::string out;
    if (color_ != emittedColor_) {
        out += color_ + " rg ";
        emittedColor_ = color_;
    }
    if (fontName_.empty()) fontName_ = writer_.fontResource(baseFont_);
    return out + "BT /" + fontName_ + " " + num(size_) + " Tf ";
}

Page& Page::font(const std::string& baseFont, double size) {
    baseFont_ = baseFont;
    size_ = size;
    fontName_ = writer_.fontResource(baseFont_);
    return *this;
}

Page& Page::fontResource(const std::string& resourceName, double size) {
    fontName_ = resourceName;
    size_ = size;
    return *this;
}

Page& Page::color(double r, double g, double b) {
    color_ = num(r) + " " + num(g) + " " + num(b);
    return *this;
}

Page& Page::text(double x, double y, const std::string& s) {
    content_ += setup() + num(x) + " " + num(y) + " Td " + literal(s) + " Tj ET\n";
    return *this;
}

Page& Page::textRight(double xRight, double y, const std::string& s) { return text(xRight - textWidth(s), y, s); }

Page& Page::textCentered(double xCentre, double y, const std::string& s) {
    return text(xCentre - textWidth(s) / 2, y, s);
}

Page& Page::textRotated(double x, double y, double degrees, const std::string& s) {
    const double a = degrees * 3.14159265358979323846 / 180;
    content_ += setup() + num(std::cos(a)) + " " + num(std::sin(a)) + " " + num(-std::sin(a)) + " " + num(std::cos(a)) +
                " " + num(x) + " " + num(y) + " Tm " + literal(s) + " Tj ET\n";
    return *this;
}

double Page::paragraph(double x, double y, double width, double leading, const std::string& s) {
    std::string line, word;
    auto flush = [&] {
        if (line.empty()) return;
        text(x, y, line);
        y -= leading;
        line.clear();
    };
    auto addWord = [&] {
        if (word.empty()) return;
        const std::string candidate = line.empty() ? word : line + " " + word;
        if (!line.empty() && textWidth(candidate) > width) {
            flush();
            line = word;
        } else {
            line = candidate;
        }
        word.clear();
    };
    for (char c : s) {
        if (c == ' ' || c == '\n') addWord();
        else word += c;
    }
    addWord();
    flush();
    return y;
}

std::vector<std::string> Page::wrap(const std::string& s, double width, double firstIndent) const {
    std::vector<std::string> lines;
    std::string line, word;
    auto addWord = [&] {
        if (word.empty()) return;
        const std::string candidate = line.empty() ? word : line + " " + word;
        if (!line.empty() && textWidth(candidate) > width - (lines.empty() ? firstIndent : 0)) {
            lines.push_back(line);
            line = word;
        } else {
            line = candidate;
        }
        word.clear();
    };
    for (char c : s) {
        if (c == ' ' || c == '\n') addWord();
        else word += c;
    }
    addWord();
    if (!line.empty()) lines.push_back(line);
    return lines;
}

Page& Page::line(const Line& l) {
    font(l.font, l.size);
    const long spaces = std::count(l.text.begin(), l.text.end(), ' ');
    if (l.flushTo <= 0 || spaces == 0) return text(l.x, l.y, l.text);
    // Word spacing is part of the text state and outlives the text object,
    // so it is set back afterwards.
    const double extra = (l.flushTo - l.x - textWidth(l.text)) / static_cast<double>(spaces);
    content_ += setup() + num(extra) + " Tw " + num(l.x) + " " + num(l.y) + " Td " + literal(l.text) + " Tj 0 Tw ET\n";
    return *this;
}

Page& Page::raw(const std::string& operators) {
    content_ += operators;
    if (operators.empty() || operators.back() != '\n') content_ += '\n';
    return *this;
}

Page& Page::rotate(int degrees) {
    rotate_ = degrees;
    return *this;
}

Page& Page::cropBox(double x0, double y0, double x1, double y1) {
    cropBox_ = "[" + num(x0) + " " + num(y0) + " " + num(x1) + " " + num(y1) + "]";
    return *this;
}

double Page::textWidth(const std::string& s) const {
    // The bytes are codes of the font's encoding; the widths go by glyph name.
    const minipdf::font::StandardFont f = minipdf::font::findStandardFont(baseFont_);
    const char* const* encoding = minipdf::font::isSymbolic(f) ? minipdf::pdf::builtInEncoding(f)
                                                               : minipdf::pdf::baseEncoding("WinAnsiEncoding");
    double total = 0;
    for (char c : s) {
        const char* name = encoding[static_cast<unsigned char>(c)];
        const double width = name ? minipdf::font::standardGlyphWidth(f, name) : -1;
        total += width >= 0 ? width : minipdf::font::standardMissingWidth(f);
    }
    return total / 1000 * size_;
}

Writer::Writer() = default;
Writer::~Writer() = default;

Page& Writer::addPage(double width, double height) {
    pages_.push_back(std::unique_ptr<Page>(new Page(*this, width, height)));
    return *pages_.back();
}

void Writer::setInfo(const std::string& title, const std::string& author) {
    title_ = title;
    author_ = author;
}

std::string Writer::fontResource(const std::string& baseFont) {
    auto found = std::find_if(fonts_.begin(), fonts_.end(), [&](const FontEntry& f) { return f.baseFont == baseFont; });
    if (found == fonts_.end()) {
        // Symbol and ZapfDingbats have encodings of their own.
        const bool symbolic = minipdf::font::isSymbolic(minipdf::font::findStandardFont(baseFont));
        fonts_.push_back({baseFont, "/Subtype /Type1 /BaseFont /" + baseFont + (symbolic ? "" : " /Encoding /WinAnsiEncoding"), "",
                          false, {}});
        found = fonts_.end() - 1;
    }
    return "F" + std::to_string(found - fonts_.begin() + 1);
}

std::string Writer::addFont(const std::string& entries, const std::string& toUnicode) {
    fonts_.push_back({"", entries, toUnicode, false, {}});
    return "F" + std::to_string(fonts_.size());
}

std::string Writer::addFont(const CompositeFont& font) {
    fonts_.push_back({"", "", font.toUnicode, true, font});
    return "F" + std::to_string(fonts_.size());
}

namespace {

// What stands for a reference to the nth object of Writer::addObject and
// addStream until the file is built and the object has a number.
std::string placeholder(size_t n) { return "\x01" + std::to_string(n) + "\x01"; }

}  // namespace

std::string Writer::addObject(const std::string& body) {
    extras_.push_back({false, body, ""});
    return placeholder(extras_.size() - 1);
}

std::string Writer::addStream(const std::string& dictEntries, const std::string& data) {
    extras_.push_back({true, dictEntries, data});
    return placeholder(extras_.size() - 1);
}

std::string Writer::addFontFile(const std::string& fontBytes) {
    return addStream("/Length1 " + std::to_string(fontBytes.size()), fontBytes);
}

std::string Writer::build() const {
    RawPdf pdf;
    const int catalog = pdf.reserve();
    const int root = pdf.reserve();

    // The objects fonts refer to, in the order they were added, so that one
    // can refer to those before it.
    std::vector<int> extraNumbers;
    auto withReferences = [&](std::string text) {
        for (size_t n = 0; n < extraNumbers.size(); ++n) {
            const std::string mark = placeholder(n);
            for (size_t at = text.find(mark); at != std::string::npos; at = text.find(mark, at)) {
                text.replace(at, mark.size(), std::to_string(extraNumbers[n]) + " 0 R");
            }
        }
        return text;
    };
    for (const Extra& extra : extras_) {
        extraNumbers.push_back(extra.stream ? pdf.addStream(withReferences(extra.body), extra.data, flate)
                                            : pdf.add(withReferences(extra.body)));
    }

    std::string fontEntries;
    for (size_t i = 0; i < fonts_.size(); ++i) {
        std::string entries = withReferences(fonts_[i].entries);
        if (fonts_[i].composite) {
            CompositeFont f = fonts_[i].parts;
            f.cidEntries = withReferences(f.cidEntries);
            f.descriptorEntries = withReferences(f.descriptorEntries);
            entries = "/Subtype /Type0 /BaseFont /" + f.baseFont;
            if (!f.cmap.empty()) {
                const std::string system = " /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >>";
                std::string use;
                if (!f.baseCMap.empty()) {
                    use = " /UseCMap " + std::to_string(pdf.addStream("/Type /CMap /CMapName /" + f.baseCMapName + system,
                                                                      f.baseCMap, flate)) + " 0 R";
                } else if (!f.baseCMapName.empty()) {
                    use = " /UseCMap /" + f.baseCMapName;
                }
                const int cmap = pdf.addStream("/Type /CMap /CMapName /" + f.cmapName + system +
                                               (f.cmapVertical ? " /WMode 1" : "") + use, f.cmap, flate);
                entries += " /Encoding " + std::to_string(cmap) + " 0 R";
            } else if (!f.encoding.empty()) {
                entries += " /Encoding " + f.encoding;
            }
            if (f.descendant) {
                const int descriptor = pdf.add("<< /Type /FontDescriptor /FontName /" + f.baseFont + " /Flags " +
                                               std::to_string(f.flags) + " /FontBBox [-200 -250 1200 950] /ItalicAngle " +
                                               ((f.flags & 64) ? "-12" : "0") + " /Ascent 905 /Descent -212 /CapHeight 716 "
                                               "/StemV 88" + (f.descriptorEntries.empty() ? "" : " " + f.descriptorEntries) + " >>");
                const int cidFont = pdf.add("<< /Type /Font /Subtype /" + f.cidSubtype + " /BaseFont /" + f.baseFont +
                                            " /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> "
                                            "/FontDescriptor " + std::to_string(descriptor) + " 0 R" +
                                            (f.cidSubtype == "CIDFontType2" && f.cidEntries.find("/CIDToGIDMap") == std::string::npos
                                                 ? " /CIDToGIDMap /Identity" : "") +
                                            (f.cidEntries.empty() ? "" : " " + f.cidEntries) + " >>");
                entries += " /DescendantFonts [" + std::to_string(cidFont) + " 0 R]";
            }
        }
        if (!fonts_[i].toUnicode.empty()) {
            entries += " /ToUnicode " + std::to_string(pdf.addStream("", fonts_[i].toUnicode, flate)) + " 0 R";
        }
        const int font = pdf.add("<< /Type /Font " + entries + " >>");
        fontEntries += "/F" + std::to_string(i + 1) + " " + std::to_string(font) + " 0 R ";
    }
    const std::string resources = "<< /Font << " + fontEntries + ">> >>";

    // The page tree: flat, or with intermediate nodes that carry the
    // attributes their pages inherit.
    std::string rootKids;
    int node = 0;
    std::string nodeKids;
    int nodeCount = 0;
    double nodeW = 0, nodeH = 0;
    auto closeNode = [&] {
        if (node == 0) return;
        pdf.define(node, "<< /Type /Pages /Parent " + std::to_string(root) + " 0 R /Kids [" + nodeKids + "] /Count " +
                             std::to_string(nodeCount) + " /MediaBox [0 0 " + num(nodeW) + " " + num(nodeH) +
                             "] /Resources " + resources + " >>");
        node = 0;
        nodeKids.clear();
        nodeCount = 0;
    };

    const std::vector<Filter> contentFilters =
        !filters.empty() ? filters : (flate ? std::vector<Filter>{Filter::Kind::Flate} : std::vector<Filter>());
    for (const auto& page : pages_) {
        const bool grouped = pagesPerNode > 0;
        if (grouped && (node == 0 || nodeCount >= pagesPerNode || page->width_ != nodeW || page->height_ != nodeH)) {
            closeNode();
            node = pdf.reserve();
            nodeW = page->width_;
            nodeH = page->height_;
            rootKids += std::to_string(node) + " 0 R ";
        }

        const int early = pageObjectFirst ? pdf.reserve() : 0;
        // The content as it is stored: packed, and cut short when asked.
        std::string data = page->content_;
        if (!contentFilters.empty() && contentFilters.back().predictor != 1) {
            const size_t row = std::max<size_t>(1, contentFilters.back().rowBytes());
            data.append((row - data.size() % row) % row, ' ');
        }
        PackedStream stored = pack(data, contentFilters);
        if (static_cast<int>(&page - pages_.data()) == shortContentPage) stored.data.resize(stored.data.size() / 2);
        const std::string entries = stored.entries.empty() ? std::string() : " " + stored.entries;
        int content;
        if (indirectLength) {
            const int length = pdf.reserve();
            content = pdf.add("<< /Length " + std::to_string(length) + " 0 R" + entries + " >>\nstream\n" + stored.data +
                              "\nendstream");
            pdf.define(length, std::to_string(stored.data.size()));
        } else {
            content = pdf.add("<< /Length " + std::to_string(stored.data.size()) + entries + "  >>\nstream\n" +
                              stored.data + "\nendstream");
        }

        std::string body = "<< /Type /Page /Parent " + std::to_string(grouped ? node : root) + " 0 R /Contents " +
                           std::to_string(content) + " 0 R";
        if (!grouped) {
            body += " /MediaBox [0 0 " + num(page->width_) + " " + num(page->height_) + "] /Resources " + resources;
        }
        if (page->rotate_ != 0) body += " /Rotate " + std::to_string(page->rotate_);
        if (!page->cropBox_.empty()) body += " /CropBox " + page->cropBox_;
        const int pageObject = early ? early : pdf.reserve();
        pdf.define(pageObject, body + " >>");
        if (grouped) {
            nodeKids += std::to_string(pageObject) + " 0 R ";
            ++nodeCount;
        } else {
            rootKids += std::to_string(pageObject) + " 0 R ";
        }
    }
    closeNode();

    pdf.define(root, "<< /Type /Pages /Kids [" + rootKids + "] /Count " + std::to_string(pages_.size()) + " >>");
    pdf.define(catalog, "<< /Type /Catalog /Pages " + std::to_string(root) + " 0 R >>");

    std::string trailer;
    if (!title_.empty() || !author_.empty()) {
        const int info = pdf.add("<< /Title " + literal(title_) + " /Author " + literal(author_) +
                                 " /Producer (minipdf test writer) >>");
        trailer = "/Info " + std::to_string(info) + " 0 R";
    }
    return pdf.build(catalog, trailer, layout);
}

bool Writer::save(const std::string& path) const {
    const std::string bytes = build();
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    return std::fclose(f) == 0 && ok;
}

std::vector<Line> setArticle(Page& page, const Article& a) {
    const double left = Article::kLeft, right = Article::kRight, gutter = Article::kGutter, bottom = 84;
    const int columns = std::max(1, a.columns);
    const double width = (right - left - gutter * (columns - 1)) / columns;
    std::vector<Line> lines;
    auto add = [&](const char* font, double size, double x, double y, const std::string& text, double flushTo, int column) {
        Line l;
        l.font = font;
        l.size = size;
        l.x = x;
        l.y = y;
        l.text = text;
        l.flushTo = flushTo;
        l.column = column;
        lines.push_back(l);
    };

    double y = 750;
    if (!a.head.empty()) add("Helvetica", 8, left, y, a.head, 0, 0);
    if (!a.headRight.empty()) {
        page.font("Helvetica", 8);
        add("Helvetica", 8, right - page.textWidth(a.headRight), y, a.headRight, 0, 0);
    }
    y = 716;
    if (!a.title.empty()) {
        page.font("Helvetica-Bold", 18);
        add("Helvetica-Bold", 18, (left + right) / 2 - page.textWidth(a.title) / 2, y, a.title, 0, 0);
        y -= 18;
    }
    if (!a.authors.empty()) {
        page.font("Helvetica", 10);
        add("Helvetica", 10, (left + right) / 2 - page.textWidth(a.authors) / 2, y, a.authors, 0, 0);
        y -= 24;
    }
    if (!a.abstract.empty()) {
        const double inset = 36;
        page.font("Times-Italic", a.size);
        const std::vector<std::string> abstract = page.wrap(a.abstract, right - left - 2 * inset);
        for (size_t i = 0; i < abstract.size(); ++i) {
            add("Times-Italic", a.size, left + inset, y, abstract[i], a.flush && i + 1 < abstract.size() ? right - inset : 0, 0);
            y -= a.leading;
        }
        y -= 12;
    }

    // The columns: each section a heading and its paragraphs, the first
    // line of a paragraph set in a little. The space around headings keeps
    // the columns from standing line for line next to each other.
    const double top = y, indent = 10;

    // The figure: its labels and caption are set now and added where the
    // text reaches it. The text is set in columns above the figure, down to
    // `figureTop`, and then anew in columns under the caption, as it is
    // read: both columns above, the figure, both columns below.
    std::vector<Line> figure;
    struct Band {
        double top, bottom;
    };
    std::vector<Band> bands;
    if (a.figureTop > 0) {
        std::swap(figure, lines);
        double fy = a.figureTop - a.figureHeight - 12;
        page.font("Helvetica", 8);
        if (!a.panelLeft.empty()) add("Helvetica", 8, left + width / 2 - page.textWidth(a.panelLeft) / 2, fy, a.panelLeft, 0, 0);
        if (!a.panelRight.empty()) add("Helvetica", 8, right - width / 2 - page.textWidth(a.panelRight) / 2, fy, a.panelRight, 0, 0);
        if (!a.panelLeft.empty() || !a.panelRight.empty()) fy -= 16;
        page.font("Helvetica", 9);
        const std::vector<std::string> caption = page.wrap(a.caption, right - left);
        for (size_t i = 0; i < caption.size(); ++i) {
            add("Helvetica", 9, left, fy, caption[i], a.flush && i + 1 < caption.size() ? right : 0, 0);
            fy -= 11;
        }
        std::swap(figure, lines);
        if (top >= a.figureTop + 6) bands.push_back({top, a.figureTop + 6});
        if (fy - 12 >= bottom) bands.push_back({fy - 12, bottom});
    } else {
        bands.push_back({top, bottom});
    }
    bool figureSet = a.figureTop <= 0;
    auto setFigure = [&] {
        if (!figureSet) lines.insert(lines.end(), figure.begin(), figure.end());
        figureSet = true;
    };

    size_t band = 0;
    int column = 0;
    double x = left;
    bool full = bands.empty();
    if (!full && bands[0].top < top) setFigure();   // the figure stands above all the columns
    if (!full) y = bands[0].top;
    auto step = [&](double by) {
        y -= by;
        if (y >= bands[band].bottom) return;
        x += width + gutter;
        if (++column >= columns) {
            if (++band >= bands.size()) {
                full = true;
                return;
            }
            setFigure();
            column = 0;
            x = left;
        }
        y = bands[band].top;
    };
    for (const Article::Section& section : a.sections) {
        if (full) break;
        if (!section.heading.empty()) {
            if (y < bands[band].top) step(7);
            if (full) break;
            add("Helvetica-Bold", a.size + 0.5, x, y, section.heading, 0, column + 1);
            step(a.leading + 3);
        }
        for (const std::string& paragraph : section.paragraphs) {
            page.font("Times-Roman", a.size);
            const std::vector<std::string> wrapped = page.wrap(paragraph, width, indent);
            for (size_t i = 0; i < wrapped.size() && !full; ++i) {
                add("Times-Roman", a.size, i == 0 ? x + indent : x, y, wrapped[i], a.flush && i + 1 < wrapped.size() ? x + width : 0,
                    column + 1);
                step(a.leading);
            }
        }
    }

    setFigure();
    if (!a.foot.empty()) {
        page.font("Helvetica", 9);
        add("Helvetica", 9, (left + right) / 2 - page.textWidth(a.foot) / 2, 48, a.foot, 0, 0);
    }
    return lines;
}

std::vector<Line> inDrawOrder(std::vector<Line> lines, DrawOrder order) {
    switch (order) {
        case DrawOrder::AsRead:
            break;
        case DrawOrder::AcrossColumns:
            std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.y > b.y; });
            break;
        case DrawOrder::BottomUp:
            std::reverse(lines.begin(), lines.end());
            break;
        case DrawOrder::LastColumnFirst:
            std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.column > b.column; });
            break;
        case DrawOrder::Shuffled: {
            uint32_t state = 12345;
            for (size_t i = lines.size(); i > 1; --i) {
                state = state * 1664525u + 1013904223u;
                std::swap(lines[i - 1], lines[(state >> 8) % i]);
            }
            break;
        }
    }
    return lines;
}

}  // namespace pdfwriter
