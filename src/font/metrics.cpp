#include "font/metrics.h"

#include <cstdint>
#include <string>

namespace minipdf::font {

namespace {

// Advance widths for U+0020..U+007E, in the order of the Adobe font metrics
// files for the standard fonts.
const uint16_t kHelvetica[95] = {
    278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278,  // space .. /
    556, 556, 556, 556, 556, 556, 556, 556, 556, 556,                                // 0 .. 9
    278, 278, 584, 584, 584, 556, 1015,                                              // : .. @
    667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833,                 // A .. M
    722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611,                 // N .. Z
    278, 278, 278, 469, 556, 333,                                                    // [ .. `
    556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500, 222, 833,                 // a .. m
    556, 556, 556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500,                 // n .. z
    334, 260, 334, 584};                                                             // { .. ~

const uint16_t kHelveticaBold[95] = {
    278, 333, 474, 556, 556, 889, 722, 238, 333, 333, 389, 584, 278, 333, 278, 278,
    556, 556, 556, 556, 556, 556, 556, 556, 556, 556,
    333, 333, 584, 584, 584, 611, 975,
    722, 722, 722, 722, 667, 611, 778, 722, 278, 556, 722, 611, 833,
    722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611,
    333, 278, 333, 584, 556, 333,
    556, 611, 556, 611, 556, 333, 611, 611, 278, 278, 556, 278, 889,
    611, 611, 611, 611, 389, 556, 333, 611, 556, 778, 556, 556, 500,
    389, 280, 389, 584};

const uint16_t kTimes[95] = {
    250, 333, 408, 500, 500, 833, 778, 180, 333, 333, 500, 564, 250, 333, 250, 278,
    500, 500, 500, 500, 500, 500, 500, 500, 500, 500,
    278, 278, 564, 564, 564, 444, 921,
    722, 667, 667, 722, 611, 556, 722, 722, 333, 389, 722, 611, 889,
    722, 722, 556, 722, 667, 556, 611, 722, 722, 944, 722, 722, 611,
    333, 278, 333, 469, 500, 333,
    444, 500, 444, 500, 444, 333, 500, 500, 278, 278, 500, 278, 778,
    500, 500, 500, 500, 333, 389, 278, 500, 500, 722, 500, 500, 444,
    480, 200, 480, 541};

const uint16_t kTimesBold[95] = {
    250, 333, 555, 500, 500, 1000, 833, 278, 333, 333, 500, 570, 250, 333, 250, 278,
    500, 500, 500, 500, 500, 500, 500, 500, 500, 500,
    333, 333, 570, 570, 570, 500, 930,
    722, 667, 722, 722, 667, 611, 778, 778, 389, 500, 778, 667, 944,
    722, 778, 611, 778, 722, 556, 667, 722, 722, 1000, 722, 722, 667,
    333, 278, 333, 581, 500, 333,
    500, 556, 444, 556, 444, 333, 500, 556, 278, 333, 556, 278, 833,
    556, 500, 556, 556, 444, 389, 333, 556, 500, 722, 500, 500, 444,
    394, 220, 394, 520};

const uint16_t kTimesItalic[95] = {
    250, 333, 420, 500, 500, 833, 778, 214, 333, 333, 500, 675, 250, 333, 250, 278,
    500, 500, 500, 500, 500, 500, 500, 500, 500, 500,
    333, 333, 675, 675, 675, 500, 920,
    611, 611, 667, 722, 611, 611, 722, 722, 333, 444, 667, 556, 833,
    667, 722, 611, 722, 611, 500, 556, 722, 611, 833, 611, 556, 556,
    389, 278, 389, 422, 500, 333,
    500, 500, 444, 500, 444, 278, 500, 500, 278, 278, 444, 278, 722,
    500, 500, 500, 500, 389, 389, 278, 500, 444, 667, 444, 444, 389,
    400, 275, 400, 541};

const uint16_t kTimesBoldItalic[95] = {
    250, 389, 555, 500, 500, 833, 778, 278, 333, 333, 500, 570, 250, 333, 250, 278,
    500, 500, 500, 500, 500, 500, 500, 500, 500, 500,
    333, 333, 570, 570, 570, 500, 832,
    667, 667, 667, 722, 667, 667, 722, 778, 389, 500, 667, 611, 889,
    722, 722, 611, 722, 667, 556, 611, 722, 667, 889, 667, 611, 611,
    333, 278, 333, 570, 500, 333,
    500, 500, 444, 500, 444, 333, 500, 556, 278, 278, 500, 278, 778,
    556, 500, 500, 500, 389, 389, 278, 556, 444, 667, 500, 444, 389,
    348, 220, 348, 570};

const uint16_t* asciiTable(StandardFont f) {
    switch (f) {
        case StandardFont::Helvetica: return kHelvetica;
        case StandardFont::HelveticaBold: return kHelveticaBold;
        case StandardFont::Times: return kTimes;
        case StandardFont::TimesBold: return kTimesBold;
        case StandardFont::TimesItalic: return kTimesItalic;
        case StandardFont::TimesBoldItalic: return kTimesBoldItalic;
        default: return nullptr;
    }
}

bool isTimes(StandardFont f) {
    return f == StandardFont::Times || f == StandardFont::TimesBold || f == StandardFont::TimesItalic ||
           f == StandardFont::TimesBoldItalic;
}

// The unaccented letter for U+00C0..U+00FF; an accented letter is as wide as
// its base letter in the standard fonts. '?' where there is none.
const char kLatin1Base[65] = "AAAAAA?CEEEEIIII?NOOOOO?OUUUUY??aaaaaa?ceeeeiiii?nooooo?ouuuuy?y";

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
        return bold ? StandardFont::HelveticaBold : StandardFont::Helvetica;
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

double standardWidth(StandardFont f, char32_t u) {
    if (f == StandardFont::Courier) return 600;
    const uint16_t* table = asciiTable(f);
    if (!table) table = kHelvetica;
    const bool times = isTimes(f);

    if (u >= 0x20 && u <= 0x7E) return table[u - 0x20];
    if (u >= 0xC0 && u <= 0xFF && kLatin1Base[u - 0xC0] != '?') return table[kLatin1Base[u - 0xC0] - 0x20];
    switch (u) {
        case 0x00A0: return table[0];                          // no-break space
        case 0x00AD: return table['-' - 0x20];                 // soft hyphen
        case 0x2018: case 0x2019: case 0x201A: return times ? 333 : 222;  // single quotes
        case 0x201C: case 0x201D: case 0x201E: return times ? 444 : 333;  // double quotes
        case 0x2013: return times ? 500 : 556;                 // en dash
        case 0x2014: return 1000;                              // em dash
        case 0x2026: return 1000;                              // ellipsis
        case 0x2022: return 350;                               // bullet
        case 0xFB01: case 0xFB02: return times ? 556 : 500;    // fi, fl
        default: return table['n' - 0x20];  // not in this table yet
    }
}

}  // namespace minipdf::font
