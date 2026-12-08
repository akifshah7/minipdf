#include "pdf/font.h"

#include <algorithm>
#include <cmath>

#include "font/metrics.h"
#include "pdf/document.h"
#include "pdf/encoding.h"

namespace minipdf::pdf {

namespace {

// Bits of the font descriptor's /Flags.
const int kFixedPitch = 1 << 0;
const int kSerif = 1 << 1;
const int kItalic = 1 << 6;
const int kForceBold = 1 << 18;

bool contains(const std::string& haystack, const char* needle) {
    return haystack.find(needle) != std::string::npos;
}

std::string lower(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

}  // namespace

std::string Font::describe() const {
    std::string out = baseFont.empty() ? "(unnamed)" : baseFont;
    out += ", " + (subtype.empty() ? std::string("no subtype") : subtype);
    if (!supported) return out + ", not supported yet: its text is left out";
    out += ", " + encoding + ", widths from " + widthSource;
    out += embedded ? ", embedded program not read yet" : ", not embedded";
    out += ", drawn with built-in ";
    out += style.mono ? "mono" : "sans";
    if (style.bold) out += " bold";
    if (style.italic) out += " italic";
    return out;
}

std::shared_ptr<const Font> loadFont(Document& doc, const Object& fontObject) {
    auto font = std::make_shared<Font>();
    Object resolved = doc.resolve(fontObject);
    const Dict& dict = resolved.asDict();

    font->subtype = doc.get(dict, "Subtype").asName();
    std::string base = doc.get(dict, "BaseFont").asName();
    if (base.size() > 7 && base[6] == '+' &&
        std::all_of(base.begin(), base.begin() + 6, [](char c) { return c >= 'A' && c <= 'Z'; })) {
        base.erase(0, 7);
    }
    font->baseFont = base;

    // Composite (Type0) fonts use multi-byte codes and Type3 fonts draw their
    // glyphs with content streams; neither can be placed by the code below.
    if (font->subtype != "Type1" && font->subtype != "TrueType" && font->subtype != "MMType1") return font;
    font->supported = true;

    Object descriptorObject = doc.get(dict, "FontDescriptor");
    const Dict& descriptor = descriptorObject.asDict();
    const int flags = static_cast<int>(doc.get(descriptor, "Flags").asInt(0));
    font->embedded = descriptor.has("FontFile") || descriptor.has("FontFile2") || descriptor.has("FontFile3");

    const font::StandardFont standard = font::findStandardFont(base);
    const std::string name = lower(base);
    font->style.bold = contains(name, "bold") || contains(name, "black") || contains(name, "heavy") ||
                       (flags & kForceBold) || doc.get(descriptor, "FontWeight").asNumber(400) >= 600;
    font->style.italic = contains(name, "italic") || contains(name, "oblique") || (flags & kItalic) ||
                         doc.get(descriptor, "ItalicAngle").asNumber(0) != 0;
    font->style.mono = contains(name, "courier") || contains(name, "mono") || (flags & kFixedPitch);

    // Which character each code stands for.
    const bool symbolFont = standard == font::StandardFont::Symbol || standard == font::StandardFont::ZapfDingbats;
    Object encoding = doc.get(dict, "Encoding");
    const char32_t* table = nullptr;
    if (encoding.isName()) {
        table = baseEncoding(encoding.asName());
        font->encoding = encoding.asName();
    } else if (encoding.isDict()) {
        Object baseName = doc.get(encoding.asDict(), "BaseEncoding");
        table = baseEncoding(baseName.asName());
        font->encoding = table ? baseName.asName() : std::string("the font's own encoding");
    }
    if (!table && !symbolFont) {
        // Without an encoding the font program decides. It is not read yet, so
        // assume the usual choice for the font type.
        const bool trueType = font->subtype == "TrueType";
        table = baseEncoding(trueType ? "WinAnsiEncoding" : "StandardEncoding");
        if (font->encoding.empty()) {
            font->encoding = trueType ? "WinAnsiEncoding (assumed)" : "StandardEncoding (assumed)";
        }
    }
    if (symbolFont && font->encoding.empty()) font->encoding = "symbol encoding (characters not known yet)";
    if (table) std::copy(table, table + 256, font->unicode);

    if (encoding.isDict()) {
        Object differences = doc.get(encoding.asDict(), "Differences");
        int code = 0;
        bool any = false;
        for (const Object& item : differences.asArray()) {
            Object value = doc.resolve(item);
            if (value.isNumber()) {
                code = static_cast<int>(std::clamp<int64_t>(value.asInt(), 0, 256));
            } else if (value.isName() && code < 256) {
                font->unicode[code++] = glyphNameToUnicode(value.asName());
                any = true;
            }
        }
        if (any) font->encoding += " with /Differences";
    }

    // How far each code advances.
    Object widths = doc.get(dict, "Widths");
    if (widths.isArray() && !widths.asArray().empty()) {
        const int first = static_cast<int>(std::clamp<int64_t>(doc.get(dict, "FirstChar").asInt(0), 0, 255));
        double missing = doc.get(descriptor, "MissingWidth").asNumber(0);
        if (!std::isfinite(missing) || missing < 0 || missing > 10000) missing = 0;
        std::fill(font->width, font->width + 256, static_cast<float>(missing));
        const Array& items = widths.asArray();
        for (size_t i = 0; i < items.size() && first + i < 256; ++i) {
            double w = doc.resolve(items[i]).asNumber(missing);
            if (!std::isfinite(w) || w < 0 || w > 10000) w = missing;
            font->width[first + i] = static_cast<float>(w);
        }
        font->widthSource = "the file";
    } else {
        font::StandardFont metrics = standard;
        if (metrics == font::StandardFont::None || symbolFont) {
            if (font->style.mono) metrics = font::StandardFont::Courier;
            else if (flags & kSerif) metrics = font->style.bold ? font::StandardFont::TimesBold : font::StandardFont::Times;
            else metrics = font->style.bold ? font::StandardFont::HelveticaBold : font::StandardFont::Helvetica;
            font->widthSource = std::string("the ") + font::standardFontName(metrics) + " table (a guess: the file gives none)";
        } else {
            font->widthSource = std::string("the standard ") + font::standardFontName(metrics) + " table";
        }
        for (int c = 0; c < 256; ++c) {
            font->width[c] = static_cast<float>(font::standardWidth(metrics, font->unicode[c] ? font->unicode[c] : U'n'));
        }
    }
    return font;
}

}  // namespace minipdf::pdf
