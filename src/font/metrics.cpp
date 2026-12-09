#include "font/metrics.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <unordered_map>

#include "font/glyphnames.h"

namespace minipdf::font {

namespace {

#include "font/metrics_data.inc"

// A font's glyph names, in order, with their widths beside them.
struct Table {
    const char* const* names = nullptr;
    const uint16_t* widths = nullptr;
    size_t count = 0;
    double missing = 0;
};

Table tableOf(StandardFont f) {
    switch (f) {
        case StandardFont::Symbol:
            return {kSymbolGlyphs, kSymbolWidths, std::size(kSymbolGlyphs), static_cast<double>(kSymbolMissing)};
        case StandardFont::ZapfDingbats:
            return {kDingbatGlyphs, kDingbatWidths, std::size(kDingbatGlyphs), static_cast<double>(kDingbatMissing)};
        case StandardFont::None:
        case StandardFont::Courier:
            return {};
        default: {
            const size_t row = static_cast<size_t>(f) - static_cast<size_t>(StandardFont::Helvetica);
            return {kLatinGlyphs, kLatinWidths[row], std::size(kLatinGlyphs), static_cast<double>(kLatinMissing[row])};
        }
    }
}

// For each character, the name of a glyph of the text fonts that draws it.
const std::unordered_map<char32_t, const char*>& latinGlyphByCharacter() {
    static const std::unordered_map<char32_t, const char*> map = [] {
        std::unordered_map<char32_t, const char*> m;
        for (const char* name : kLatinGlyphs) {
            const char32_t unicode = glyphUnicode(name);
            if (unicode != 0) m.emplace(unicode, name);   // the first name in order stays
        }
        return m;
    }();
    return map;
}

}  // namespace

StandardFont findStandardFont(std::string_view baseFont) {
    std::string key;
    for (char c : baseFont) {
        if (c >= 'A' && c <= 'Z') key += static_cast<char>(c - 'A' + 'a');
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) key += c;
    }
    const bool bold = key.find("bold") != std::string::npos;
    const bool italic = key.find("italic") != std::string::npos || key.find("oblique") != std::string::npos;
    auto startsWith = [&](const char* prefix) { return key.rfind(prefix, 0) == 0; };

    if (startsWith("helvetica") || startsWith("arial")) {
        if (bold) return italic ? StandardFont::HelveticaBoldOblique : StandardFont::HelveticaBold;
        return italic ? StandardFont::HelveticaOblique : StandardFont::Helvetica;
    }
    if (startsWith("times")) {
        if (bold) return italic ? StandardFont::TimesBoldItalic : StandardFont::TimesBold;
        return italic ? StandardFont::TimesItalic : StandardFont::Times;
    }
    if (startsWith("courier")) return StandardFont::Courier;
    if (key == "symbol") return StandardFont::Symbol;
    if (key == "zapfdingbats") return StandardFont::ZapfDingbats;
    return StandardFont::None;
}

const char* standardFontName(StandardFont f) {
    switch (f) {
        case StandardFont::Helvetica: return "Helvetica";
        case StandardFont::HelveticaBold: return "Helvetica-Bold";
        case StandardFont::HelveticaOblique: return "Helvetica-Oblique";
        case StandardFont::HelveticaBoldOblique: return "Helvetica-BoldOblique";
        case StandardFont::Times: return "Times-Roman";
        case StandardFont::TimesBold: return "Times-Bold";
        case StandardFont::TimesItalic: return "Times-Italic";
        case StandardFont::TimesBoldItalic: return "Times-BoldItalic";
        case StandardFont::Courier: return "Courier";
        case StandardFont::Symbol: return "Symbol";
        case StandardFont::ZapfDingbats: return "ZapfDingbats";
        default: return "none";
    }
}

bool isSymbolic(StandardFont f) { return f == StandardFont::Symbol || f == StandardFont::ZapfDingbats; }

double standardGlyphWidth(StandardFont f, std::string_view glyphName) {
    if (f == StandardFont::Courier) {
        // Courier has the glyphs of the other text fonts, all of one width.
        const auto* end = std::end(kLatinGlyphs);
        const auto* found = std::lower_bound(std::begin(kLatinGlyphs), end, glyphName,
                                             [](const char* name, std::string_view n) { return name < n; });
        return found != end && *found == glyphName ? 600 : -1;
    }
    const Table table = tableOf(f);
    const char* const* end = table.names + table.count;
    const char* const* found = std::lower_bound(table.names, end, glyphName,
                                                [](const char* name, std::string_view n) { return name < n; });
    if (found == end || *found != glyphName) return -1;
    return table.widths[found - table.names];
}

const char* standardGlyphName(char32_t unicode) {
    const auto& names = latinGlyphByCharacter();
    const auto found = names.find(unicode);
    return found != names.end() ? found->second : nullptr;
}

double standardMissingWidth(StandardFont f) { return f == StandardFont::Courier ? 600 : tableOf(f).missing; }

double standardWidth(StandardFont f, char32_t u) {
    if (f == StandardFont::None) f = StandardFont::Helvetica;
    if (f == StandardFont::Courier) return 600;
    if (u == 0x00A0) u = ' ';   // the fonts have no glyphs of their own for these two
    if (u == 0x00AD) u = '-';
    if (!isSymbolic(f)) {
        const auto& names = latinGlyphByCharacter();
        const auto found = names.find(u);
        return found != names.end() ? standardGlyphWidth(f, found->second) : standardMissingWidth(f);
    }
    const Table table = tableOf(f);
    for (size_t i = 0; i < table.count; ++i) {
        if (glyphUnicode(table.names[i]) == u) return table.widths[i];
    }
    return table.missing;
}

}  // namespace minipdf::font
