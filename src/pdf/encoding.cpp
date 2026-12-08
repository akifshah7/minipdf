#include "pdf/encoding.h"

#include <string>
#include <unordered_map>

namespace minipdf::pdf {

namespace {

struct Tables {
    char32_t standard[256] = {};
    char32_t winAnsi[256] = {};
    char32_t macRoman[256] = {};
    std::unordered_map<std::string_view, char32_t> names;

    Tables();
};

// Windows code page 1252, 0x80-0x9F. PDF shows a bullet for the unused codes.
const char16_t kWinAnsi80[32] = {
    0x20AC, 0x2022, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
    0x2039, 0x0152, 0x2022, 0x017D, 0x2022, 0x2022, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
    0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x2022, 0x017E, 0x0178};

// Mac OS Roman, 0x80-0xFF.
const char16_t kMacRoman80[128] = {
    0x00C4, 0x00C5, 0x00C7, 0x00C9, 0x00D1, 0x00D6, 0x00DC, 0x00E1, 0x00E0, 0x00E2, 0x00E4, 0x00E3, 0x00E5,
    0x00E7, 0x00E9, 0x00E8, 0x00EA, 0x00EB, 0x00ED, 0x00EC, 0x00EE, 0x00EF, 0x00F1, 0x00F3, 0x00F2, 0x00F4,
    0x00F6, 0x00F5, 0x00FA, 0x00F9, 0x00FB, 0x00FC, 0x2020, 0x00B0, 0x00A2, 0x00A3, 0x00A7, 0x2022, 0x00B6,
    0x00DF, 0x00AE, 0x00A9, 0x2122, 0x00B4, 0x00A8, 0x2260, 0x00C6, 0x00D8, 0x221E, 0x00B1, 0x2264, 0x2265,
    0x00A5, 0x00B5, 0x2202, 0x2211, 0x220F, 0x03C0, 0x222B, 0x00AA, 0x00BA, 0x03A9, 0x00E6, 0x00F8, 0x00BF,
    0x00A1, 0x00AC, 0x221A, 0x0192, 0x2248, 0x2206, 0x00AB, 0x00BB, 0x2026, 0x00A0, 0x00C0, 0x00C3, 0x00D5,
    0x0152, 0x0153, 0x2013, 0x2014, 0x201C, 0x201D, 0x2018, 0x2019, 0x00F7, 0x25CA, 0x00FF, 0x0178, 0x2044,
    0x00A4, 0x2039, 0x203A, 0xFB01, 0xFB02, 0x2021, 0x00B7, 0x201A, 0x201E, 0x2030, 0x00C2, 0x00CA, 0x00C1,
    0x00CB, 0x00C8, 0x00CD, 0x00CE, 0x00CF, 0x00CC, 0x00D3, 0x00D4, 0x0000, 0x00D2, 0x00DA, 0x00DB, 0x00D9,
    0x0131, 0x02C6, 0x02DC, 0x00AF, 0x02D8, 0x02D9, 0x02DA, 0x00B8, 0x02DD, 0x02DB, 0x02C7};

// Adobe StandardEncoding above ASCII.
const struct { unsigned char code; char16_t unicode; } kStandardHigh[] = {
    {0xA1, 0x00A1}, {0xA2, 0x00A2}, {0xA3, 0x00A3}, {0xA4, 0x2044}, {0xA5, 0x00A5}, {0xA6, 0x0192},
    {0xA7, 0x00A7}, {0xA8, 0x00A4}, {0xA9, 0x0027}, {0xAA, 0x201C}, {0xAB, 0x00AB}, {0xAC, 0x2039},
    {0xAD, 0x203A}, {0xAE, 0xFB01}, {0xAF, 0xFB02}, {0xB1, 0x2013}, {0xB2, 0x2020}, {0xB3, 0x2021},
    {0xB4, 0x00B7}, {0xB6, 0x00B6}, {0xB7, 0x2022}, {0xB8, 0x201A}, {0xB9, 0x201E}, {0xBA, 0x201D},
    {0xBB, 0x00BB}, {0xBC, 0x2026}, {0xBD, 0x2030}, {0xBF, 0x00BF}, {0xC1, 0x0060}, {0xC2, 0x00B4},
    {0xC3, 0x02C6}, {0xC4, 0x02DC}, {0xC5, 0x00AF}, {0xC6, 0x02D8}, {0xC7, 0x02D9}, {0xC8, 0x00A8},
    {0xCA, 0x02DA}, {0xCB, 0x00B8}, {0xCD, 0x02DD}, {0xCE, 0x02DB}, {0xCF, 0x02C7}, {0xD0, 0x2014},
    {0xE1, 0x00C6}, {0xE3, 0x00AA}, {0xE8, 0x0141}, {0xE9, 0x00D8}, {0xEA, 0x0152}, {0xEB, 0x00BA},
    {0xF1, 0x00E6}, {0xF5, 0x0131}, {0xF8, 0x0142}, {0xF9, 0x00F8}, {0xFA, 0x0153}, {0xFB, 0x00DF}};

// Glyph names for U+0020..U+007E, in order.
const char* const kAsciiNames[95] = {
    "space", "exclam", "quotedbl", "numbersign", "dollar", "percent", "ampersand", "quotesingle",
    "parenleft", "parenright", "asterisk", "plus", "comma", "hyphen", "period", "slash", "zero", "one",
    "two", "three", "four", "five", "six", "seven", "eight", "nine", "colon", "semicolon", "less",
    "equal", "greater", "question", "at", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L",
    "M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z", "bracketleft", "backslash",
    "bracketright", "asciicircum", "underscore", "grave", "a", "b", "c", "d", "e", "f", "g", "h", "i",
    "j", "k", "l", "m", "n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z", "braceleft",
    "bar", "braceright", "asciitilde"};

// Glyph names for U+00A1..U+00FF, in order.
const char* const kLatin1Names[95] = {
    "exclamdown", "cent", "sterling", "currency", "yen", "brokenbar", "section", "dieresis", "copyright",
    "ordfeminine", "guillemotleft", "logicalnot", "softhyphen", "registered", "macron", "degree",
    "plusminus", "twosuperior", "threesuperior", "acute", "mu", "paragraph", "periodcentered", "cedilla",
    "onesuperior", "ordmasculine", "guillemotright", "onequarter", "onehalf", "threequarters",
    "questiondown", "Agrave", "Aacute", "Acircumflex", "Atilde", "Adieresis", "Aring", "AE", "Ccedilla",
    "Egrave", "Eacute", "Ecircumflex", "Edieresis", "Igrave", "Iacute", "Icircumflex", "Idieresis", "Eth",
    "Ntilde", "Ograve", "Oacute", "Ocircumflex", "Otilde", "Odieresis", "multiply", "Oslash", "Ugrave",
    "Uacute", "Ucircumflex", "Udieresis", "Yacute", "Thorn", "germandbls", "agrave", "aacute",
    "acircumflex", "atilde", "adieresis", "aring", "ae", "ccedilla", "egrave", "eacute", "ecircumflex",
    "edieresis", "igrave", "iacute", "icircumflex", "idieresis", "eth", "ntilde", "ograve", "oacute",
    "ocircumflex", "otilde", "odieresis", "divide", "oslash", "ugrave", "uacute", "ucircumflex",
    "udieresis", "yacute", "thorn", "ydieresis"};

const struct { const char* name; char16_t unicode; } kOtherNames[] = {
    {"nbspace", 0x00A0}, {"quoteleft", 0x2018}, {"quoteright", 0x2019}, {"quotesinglbase", 0x201A},
    {"quotedblleft", 0x201C}, {"quotedblright", 0x201D}, {"quotedblbase", 0x201E}, {"dagger", 0x2020},
    {"daggerdbl", 0x2021}, {"bullet", 0x2022}, {"ellipsis", 0x2026}, {"perthousand", 0x2030},
    {"guilsinglleft", 0x2039}, {"guilsinglright", 0x203A}, {"fraction", 0x2044}, {"Euro", 0x20AC},
    {"trademark", 0x2122}, {"minus", 0x2212}, {"endash", 0x2013}, {"emdash", 0x2014}, {"ff", 0xFB00},
    {"fi", 0xFB01}, {"fl", 0xFB02}, {"ffi", 0xFB03}, {"ffl", 0xFB04}, {"florin", 0x0192},
    {"circumflex", 0x02C6}, {"caron", 0x02C7}, {"breve", 0x02D8}, {"dotaccent", 0x02D9}, {"ring", 0x02DA},
    {"ogonek", 0x02DB}, {"tilde", 0x02DC}, {"hungarumlaut", 0x02DD}, {"dotlessi", 0x0131},
    {"Lslash", 0x0141}, {"lslash", 0x0142}, {"OE", 0x0152}, {"oe", 0x0153}, {"Scaron", 0x0160},
    {"scaron", 0x0161}, {"Ydieresis", 0x0178}, {"Zcaron", 0x017D}, {"zcaron", 0x017E}};

Tables::Tables() {
    for (int c = 0x20; c < 0x7F; ++c) {
        standard[c] = winAnsi[c] = macRoman[c] = static_cast<char32_t>(c);
        names.emplace(kAsciiNames[c - 0x20], static_cast<char32_t>(c));
    }
    for (int c = 0xA1; c <= 0xFF; ++c) names.emplace(kLatin1Names[c - 0xA1], static_cast<char32_t>(c));
    for (const auto& n : kOtherNames) names.emplace(n.name, n.unicode);

    standard[0x27] = 0x2019;  // quoteright
    standard[0x60] = 0x2018;  // quoteleft
    for (const auto& e : kStandardHigh) standard[e.code] = e.unicode;

    for (int c = 0x80; c < 0xA0; ++c) winAnsi[c] = kWinAnsi80[c - 0x80];
    for (int c = 0xA0; c <= 0xFF; ++c) winAnsi[c] = static_cast<char32_t>(c);

    for (int c = 0x80; c <= 0xFF; ++c) macRoman[c] = kMacRoman80[c - 0x80];
}

const Tables& tables() {
    static const Tables t;
    return t;
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

}  // namespace

const char32_t* baseEncoding(std::string_view name) {
    if (name == "StandardEncoding") return tables().standard;
    if (name == "WinAnsiEncoding") return tables().winAnsi;
    if (name == "MacRomanEncoding") return tables().macRoman;
    return nullptr;
}

char32_t glyphNameToUnicode(std::string_view name) {
    const auto& names = tables().names;
    auto found = names.find(name);
    if (found != names.end()) return found->second;

    // "uni20AC" and "u1F600" spell the code point out.
    std::string_view hex;
    if (name.size() == 7 && name.substr(0, 3) == "uni") hex = name.substr(3);
    else if (name.size() >= 5 && name.size() <= 7 && name[0] == 'u') hex = name.substr(1);
    if (hex.empty()) return 0;
    char32_t value = 0;
    for (char c : hex) {
        int d = hexDigit(c);
        if (d < 0) return 0;
        value = value * 16 + static_cast<char32_t>(d);
    }
    return value <= 0x10FFFF ? value : 0;
}

}  // namespace minipdf::pdf
