#include "pdf/font.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <utility>

#include "base/utf8.h"
#include "font/metrics.h"
#include "pdf/cmap.h"
#include "pdf/document.h"
#include "pdf/encoding.h"
#include "pdf/error.h"

namespace minipdf::pdf {

namespace {

// Bits of the font descriptor's /Flags.
const int kFixedPitch = 1 << 0;
const int kSerif = 1 << 1;
const int kSymbolic = 1 << 2;
const int kNonsymbolic = 1 << 5;
const int kItalic = 1 << 6;
const int kForceBold = 1 << 18;

bool contains(const std::string& haystack, const char* needle) {
    return haystack.find(needle) != std::string::npos;
}

// The character a glyph name stands for in a font.
char32_t characterOf(const std::string& glyphName, font::StandardFont standard) {
    // In the Symbol font Delta, Omega and mu are the Greek letters. The
    // glyph list gives those names to the signs (increment, ohm, micro) and
    // calls the letters Deltagreek and so on.
    if (standard == font::StandardFont::Symbol) {
        const char32_t letter = glyphNameToUnicode(glyphName + "greek");
        if (letter != 0) return letter;
    }
    return glyphNameToUnicode(glyphName);
}

// How far a glyph of a standard font advances.
float widthOf(const std::string& glyphName, font::StandardFont standard) {
    const double width = glyphName.empty() ? -1 : font::standardGlyphWidth(standard, glyphName);
    return static_cast<float>(width >= 0 ? width : font::standardMissingWidth(standard));
}

// What an encoding means in a standard font (or, with None, in any font):
// the character and the width of each code. A document has few encodings
// and many fonts, so these are worked out once.
struct EncodedFont {
    char32_t unicode[256] = {};
    float width[256] = {};
};

const EncodedFont& encodedFont(const char* const* table, font::StandardFont standard) {
    static std::mutex mutex;
    static std::map<std::pair<const char* const*, font::StandardFont>, EncodedFont> known;
    const std::lock_guard<std::mutex> lock(mutex);
    const auto key = std::make_pair(table, standard);
    auto found = known.find(key);
    if (found != known.end()) return found->second;
    EncodedFont& made = known[key];   // references into a map stay good as it grows
    for (int c = 0; c < 256; ++c) {
        const std::string name = table[c] ? table[c] : "";
        if (!name.empty()) made.unicode[c] = characterOf(name, standard);
        if (standard != font::StandardFont::None) made.width[c] = widthOf(name, standard);
    }
    return made;
}

std::string lower(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

// How the built-in font should draw a font, from its name and descriptor.
font::Style styleOf(Document& doc, const std::string& baseFont, const Dict& descriptor) {
    const int flags = static_cast<int>(doc.get(descriptor, "Flags").asInt(0));
    const std::string name = lower(baseFont);
    font::Style style;
    style.bold = contains(name, "bold") || contains(name, "black") || contains(name, "heavy") || (flags & kForceBold) ||
                 doc.get(descriptor, "FontWeight").asNumber(400) >= 600;
    style.italic = contains(name, "italic") || contains(name, "oblique") || (flags & kItalic) ||
                   doc.get(descriptor, "ItalicAngle").asNumber(0) != 0;
    style.mono = contains(name, "courier") || contains(name, "mono") || (flags & kFixedPitch);
    return style;
}

bool hasProgram(const Dict& descriptor) {
    return descriptor.has("FontFile") || descriptor.has("FontFile2") || descriptor.has("FontFile3");
}

// The TrueType program a font descriptor carries: /FontFile2, or /FontFile3
// of the kind OpenType, which may have TrueType outlines in it. The other
// kinds of program (Type 1, CFF) are not read yet. A program that is damaged
// is read as far as it goes, and the font says what is wrong with it.
void readProgram(Document& doc, const Dict& descriptor, Font& font) {
    Object file = doc.get(descriptor, "FontFile2");
    if (!file.isStream()) {
        if (descriptor.has("FontFile2")) {
            font.programTrouble.push_back("its /FontFile2 is not a stream in the file");
            return;
        }
        file = doc.get(descriptor, "FontFile3");
        if (!file.isStream() || !doc.get(file.asDict(), "Subtype").isName("OpenType")) return;
    }
    std::string storage, damage, why;
    std::string_view data;
    try {
        data = doc.streamData(file, storage, &damage);
    } catch (const PdfError& error) {
        font.programTrouble.push_back(error.what());
        return;
    }
    // The program keeps its bytes: what was unpacked is handed over, and
    // what lies in the file as it is, is copied.
    const bool unpacked = !storage.empty() && data.data() == storage.data() && data.size() == storage.size();
    font.program = font::TrueType::read(unpacked ? std::move(storage) : std::string(data), &why);
    if (!damage.empty()) font.programTrouble.push_back(damage);
    if (!font.program) {
        font.programTrouble.push_back(why);
        return;
    }
    for (const std::string& problem : font.program->problems()) font.programTrouble.push_back(problem);
}

// The code Mac OS Roman has for a glyph name, or -1.
int macRomanCode(const std::string& glyphName) {
    static const std::map<std::string, int> codes = [] {
        std::map<std::string, int> made;
        const char* const* table = baseEncoding("MacRomanEncoding");
        for (int c = 0; c < 256; ++c) {
            if (table[c]) made.emplace(table[c], c);
        }
        return made;
    }();
    const auto found = codes.find(glyphName);
    return found != codes.end() ? found->second : -1;
}

// The glyph a TrueType program has for a character, by the first of its
// Unicode code maps that knows it.
int unicodeGlyph(const font::TrueType& program, char32_t character) {
    static const int kMaps[][2] = {{3, 10}, {3, 1}, {0, 6}, {0, 4}, {0, 3}, {0, 2}, {0, 1}, {0, 0}};
    for (const auto& map : kMaps) {
        const int glyph = program.glyphFor(map[0], map[1], character);
        if (glyph != 0) return glyph;
    }
    return 0;
}

bool hasUnicodeMap(const font::TrueType& program) {
    return program.hasCodeMap(3, 10) || program.hasCodeMap(3, 1) || program.hasCodeMap(0, 6) || program.hasCodeMap(0, 4) ||
           program.hasCodeMap(0, 3) || program.hasCodeMap(0, 2) || program.hasCodeMap(0, 1) || program.hasCodeMap(0, 0);
}

// The glyph for a code in a program's symbol code map, which has the codes
// as they are or moved up to U+F000, U+F100 or U+F200.
int symbolGlyph(const font::TrueType& program, uint32_t code) {
    for (uint32_t base : {0u, 0xF000u, 0xF100u, 0xF200u}) {
        const int glyph = program.glyphFor(3, 0, base + code);
        if (glyph != 0) return glyph;
    }
    return 0;
}

// Which glyph of its embedded TrueType program each code of a simple font
// draws. `names` has the glyph name of each code, as the font's encoding
// and /Differences give it; `named` says that the file gave the encoding
// and it is not merely assumed.
//
// PDF has two rules. A font that is not symbolic and names an encoding goes
// by glyph names: the name's character in the program's Unicode map, else
// the name's Mac OS Roman code in its Macintosh map, else the name itself
// in its post table. Any other font goes by the code alone, in the symbol
// map or else the Macintosh one. Where that finds nothing, what else the
// file and the program offer is tried, since many files set the flags
// wrongly: the names for a font flagged symbolic, and the code as a
// character where a Unicode map is all the program has.
void matchGlyphs(Font& font, const std::string names[256], bool named, bool symbolic) {
    const font::TrueType& program = *font.program;
    const bool unicodeMap = hasUnicodeMap(program), macMap = program.hasCodeMap(1, 0), symbolMap = program.hasCodeMap(3, 0);
    const bool byName = named && !symbolic;
    auto glyphOfName = [&](const std::string& name) {
        if (name.empty()) return 0;
        int glyph = 0;
        const char32_t character = glyphNameToUnicode(name);
        if (character != 0) glyph = unicodeGlyph(program, character);
        const int macCode = macRomanCode(name);
        if (glyph == 0 && macCode >= 0) glyph = program.glyphFor(1, 0, static_cast<uint32_t>(macCode));
        if (glyph == 0) glyph = program.glyphByName(name);
        return glyph;
    };
    for (uint32_t code = 0; code < 256; ++code) {
        int glyph = 0;
        if (byName) {
            glyph = glyphOfName(names[code]);
            if (glyph == 0 && !unicodeMap && !macMap) glyph = symbolGlyph(program, code);
        } else {
            glyph = symbolGlyph(program, code);
            if (glyph == 0) glyph = program.glyphFor(1, 0, code);
            if (glyph == 0 && named) glyph = glyphOfName(names[code]);
            if (glyph == 0 && !symbolMap && !macMap) glyph = unicodeGlyph(program, code);
        }
        font.glyph[code] = static_cast<uint16_t>(glyph);
    }
    if (byName) {
        font.glyphSource = unicodeMap ? "the names of the encoding, by the program's Unicode code map"
                           : macMap ? "the names of the encoding, by the program's Macintosh code map"
                           : program.hasGlyphNames() ? "the names of the encoding, by the program's glyph names"
                           : symbolMap ? "the codes, by the program's symbol code map (it has no other)"
                                       : "nothing: the program has no code map and no glyph names";
    } else {
        font.glyphSource = symbolMap ? "the codes, by the program's symbol code map"
                           : macMap ? "the codes, by the program's Macintosh code map"
                           : unicodeMap ? "the codes, by the program's Unicode code map (it has no other)"
                                        : "nothing: the program has no code map";
    }
}

// The glyph for each CID of a CID font with a TrueType program: the CID
// itself, unless /CIDToGIDMap is a stream of two bytes for each CID.
void readCidToGlyph(Document& doc, const Dict& cidFont, Font& font) {
    Object map = doc.get(cidFont, "CIDToGIDMap");
    font.glyphSource = "the CIDs, which are the program's glyph numbers";
    if (!map.isStream()) {
        if (map.isName() && !map.isName("Identity")) {
            font.programTrouble.push_back("its /CIDToGIDMap is /" + map.asName() + ", which is not a map: the CIDs are taken as glyph numbers");
        }
        return;
    }
    std::string storage, damage;
    std::string_view data;
    try {
        data = doc.streamData(map, storage, &damage);
    } catch (const PdfError& error) {
        damage = error.what();
    }
    const size_t count = std::min<size_t>(data.size() / 2, 65536);
    font.cidIsGlyph = false;
    font.cidToGlyph.resize(count);
    for (size_t cid = 0; cid < count; ++cid) {
        font.cidToGlyph[cid] = static_cast<uint16_t>((static_cast<uint8_t>(data[2 * cid]) << 8) | static_cast<uint8_t>(data[2 * cid + 1]));
    }
    font.glyphSource = "the CIDs, by the /CIDToGIDMap of the file (" + std::to_string(count) + " CIDs)";
    if (!damage.empty()) {
        font.programTrouble.push_back("its /CIDToGIDMap is damaged (" + damage + "): the CIDs it no longer has get no glyph");
    }
}

// The character to draw for the text a /ToUnicode map gives a code. A
// ligature is drawn as one where the built-in font has it; other text of
// several characters is drawn as its first.
char32_t shapeOfText(const std::u32string& text) {
    static const struct {
        const char32_t* letters;
        char32_t ligature;
    } kLigatures[] = {{U"ff", 0xFB00}, {U"fi", 0xFB01}, {U"fl", 0xFB02}, {U"ffi", 0xFB03}, {U"ffl", 0xFB04}};
    if (text.size() > 1) {
        for (const auto& l : kLigatures) {
            if (text == l.letters && font::builtinHasGlyph(l.ligature)) return l.ligature;
        }
    }
    return text.empty() ? 0 : text.front();
}

// A font's /ToUnicode map as far as it can be read.
struct TextMap {
    ToUnicode map;
    bool present = false;   // the font has the entry
    bool whole = true;      // false: part of it, or all of it, could not be read
    std::string problem;    // what is wrong, in words
};

TextMap readToUnicode(Document& doc, const Dict& dict) {
    TextMap out;
    Object toUnicode = doc.get(dict, "ToUnicode");
    if (toUnicode.isNull()) return out;
    out.present = true;
    if (!toUnicode.isStream()) {
        out.whole = false;
        out.problem = "it is not a stream";
        return out;
    }
    std::string storage, problem;
    try {
        out.map = parseToUnicode(doc.streamData(toUnicode, storage, &problem));
    } catch (const PdfError& error) {
        problem = error.what();
    }
    if (problem.empty()) problem = out.map.problem;
    if (problem.empty() && out.map.text.empty()) problem = "there is nothing in it";
    out.problem = problem;
    out.whole = problem.empty();
    return out;
}

// The widths of a CID font: /DW for every CID, then what /W says of some.
// Returns false when /W is not laid out as it should be; what could be read
// of it before that point still counts.
bool readCidWidths(Document& doc, const Dict& cidFont, Font& font) {
    double fallback = doc.get(cidFont, "DW").asNumber(1000);
    if (!std::isfinite(fallback) || fallback < 0 || fallback > 10000) fallback = 1000;
    font.defaultWidth = static_cast<float>(fallback);

    Object w = doc.get(cidFont, "W");
    if (w.isNull()) return true;
    if (!w.isArray()) return false;
    const int64_t kCids = 65536;   // two-byte codes reach no further
    // An array that sets widths over and over is not a font's; this bounds
    // the time one can take.
    int64_t budget = 16 * kCids;
    auto set = [&](int64_t cid, const Object& value) {
        if (cid < 0 || cid >= kCids) return true;
        if (--budget < 0) return false;
        double width = value.asNumber(fallback);
        const bool sound = value.isNumber() && std::isfinite(width) && width >= 0 && width <= 10000;
        if (!sound) width = fallback;
        if (static_cast<size_t>(cid) >= font.cidWidth.size()) font.cidWidth.resize(static_cast<size_t>(cid) + 1, font.defaultWidth);
        font.cidWidth[static_cast<size_t>(cid)] = static_cast<float>(width);
        return sound;
    };
    // Two forms, mixed freely: "c [w1 w2 ...]" gives the widths of c, c+1 and
    // so on; "first last w" gives every CID of a range the same width.
    const Array& items = w.asArray();
    bool sound = true;
    for (size_t i = 0; i < items.size();) {
        const Object first = doc.resolve(items[i]);
        if (!first.isNumber() || i + 1 >= items.size()) return false;
        const Object second = doc.resolve(items[i + 1]);
        if (second.isArray()) {
            int64_t cid = first.asInt();
            for (const Object& item : second.asArray()) sound = set(cid++, doc.resolve(item)) && sound;
            i += 2;
            if (budget < 0) return false;
        } else if (second.isNumber() && i + 2 < items.size()) {
            const Object width = doc.resolve(items[i + 2]);
            const int64_t from = std::max<int64_t>(first.asInt(), 0), to = std::min<int64_t>(second.asInt(), kCids - 1);
            if (first.asInt() > second.asInt()) sound = false;
            for (int64_t cid = from; cid <= to && budget >= 0; ++cid) sound = set(cid, width) && sound;
            i += 3;
            if (budget < 0) return false;
        } else {
            return false;
        }
    }
    return sound;
}

// How glyphs are placed in vertical writing: /DW2 for every CID, then what
// /W2 says of some. Returns false when /W2 is not laid out as it should be.
bool readVerticalMetrics(Document& doc, const Dict& cidFont, Font& font) {
    auto usable = [](double v) { return std::isfinite(v) && v >= -10000 && v <= 10000; };
    Object dw2 = doc.get(cidFont, "DW2");
    if (dw2.isArray() && dw2.asArray().size() >= 2) {
        const double vy = doc.resolve(dw2.asArray()[0]).asNumber(880), advance = doc.resolve(dw2.asArray()[1]).asNumber(-1000);
        if (usable(vy)) font.defaultVy = static_cast<float>(vy);
        if (usable(advance)) font.defaultAdvance = static_cast<float>(advance);
    }

    Object w2 = doc.get(cidFont, "W2");
    if (w2.isNull()) return true;
    if (!w2.isArray()) return false;
    const int64_t kCids = 65536;
    int64_t budget = 4 * kCids;
    // The advance, then the two parts of the position vector.
    auto set = [&](int64_t cid, const Object& advance, const Object& vx, const Object& vy) {
        if (cid < 0 || cid >= kCids) return true;
        if (--budget < 0) return false;
        if (!advance.isNumber() || !vx.isNumber() || !vy.isNumber() || !usable(advance.asNumber()) ||
            !usable(vx.asNumber()) || !usable(vy.asNumber())) {
            return false;
        }
        font.cidVertical[static_cast<uint32_t>(cid)] = {static_cast<float>(advance.asNumber()),
                                                        static_cast<float>(vx.asNumber()), static_cast<float>(vy.asNumber())};
        return true;
    };
    // The two forms of /W, with three numbers where that has one.
    const Array& items = w2.asArray();
    bool sound = true;
    for (size_t i = 0; i < items.size();) {
        const Object first = doc.resolve(items[i]);
        if (!first.isNumber() || i + 1 >= items.size()) return false;
        const Object second = doc.resolve(items[i + 1]);
        if (second.isArray()) {
            const Array& list = second.asArray();
            int64_t cid = first.asInt();
            for (size_t k = 0; k + 2 < list.size(); k += 3) {
                sound = set(cid++, doc.resolve(list[k]), doc.resolve(list[k + 1]), doc.resolve(list[k + 2])) && sound;
            }
            if (list.size() % 3 != 0) sound = false;
            i += 2;
        } else if (second.isNumber() && i + 4 < items.size()) {
            const Object advance = doc.resolve(items[i + 2]), vx = doc.resolve(items[i + 3]), vy = doc.resolve(items[i + 4]);
            const int64_t from = std::max<int64_t>(first.asInt(), 0), to = std::min<int64_t>(second.asInt(), kCids - 1);
            if (first.asInt() > second.asInt()) sound = false;
            for (int64_t cid = from; cid <= to && budget >= 0; ++cid) sound = set(cid, advance, vx, vy) && sound;
            i += 5;
        } else {
            return false;
        }
        if (budget < 0) return false;
    }
    return sound;
}

// A CMap that is in the file as a stream, with the CMap it builds on (and
// the one that builds on, to a depth no real file comes near). `problem` is
// set to the first thing wrong, when part of it cannot be read. Returns null
// when nothing of it can be.
std::shared_ptr<const CMap> readCMap(Document& doc, const Object& stream, int depth, std::string& name, std::string& problem) {
    auto note = [&](const std::string& what) {
        if (problem.empty()) problem = what;
    };
    if (depth > 8) {
        note("it builds on other CMaps more than 8 deep");
        return nullptr;
    }
    CMapSource source;
    std::string storage, damage;
    try {
        source = parseCMap(doc.streamData(stream, storage, &damage));
    } catch (const PdfError& error) {
        damage = error.what();
    }
    if (!damage.empty()) note(damage);
    else if (!source.problem.empty()) note(source.problem);

    const Dict& dict = stream.asDict();
    name = !source.name.empty() ? source.name : doc.get(dict, "CMapName").asName();

    // The CMap this one builds on: the stream's dictionary has it, or names
    // it; failing that the name before `usecmap` in the CMap itself.
    std::shared_ptr<const CMap> base;
    const Object use = doc.get(dict, "UseCMap");
    const std::string baseName = use.isName() ? use.asName() : use.isStream() ? std::string() : source.useCMap;
    if (use.isStream()) {
        std::string baseNameUnused;
        base = readCMap(doc, use, depth + 1, baseNameUnused, problem);
    } else if (baseName == "Identity-H" || baseName == "Identity-V") {
        base = CMap::identity(baseName == "Identity-V");
    } else if (!baseName.empty()) {
        note("it builds on the CMap /" + baseName + ", which minipdf does not have");
    }

    auto cmap = base ? std::make_shared<CMap>(*base) : std::make_shared<CMap>();
    cmap->add(source);
    if (source.wmode < 0) {
        const Object wmode = doc.get(dict, "WMode");
        if (wmode.isNumber()) cmap->vertical = wmode.asInt() == 1;
    }
    return cmap;
}

// A composite font: a Type0 dictionary that names a CMap, which turns the
// bytes of a string into codes and the codes into CIDs, and a CID font,
// which has the widths.
void loadComposite(Document& doc, const Dict& dict, Font& font) {
    // The CMap. Identity-H and Identity-V take two bytes at a time as the
    // CID; they are what nearly every file with composite fonts uses. A CMap
    // of the file's own is read. The other predefined CMaps are tables that
    // are not part of minipdf.
    Object encoding = doc.get(dict, "Encoding");
    if (encoding.isName("Identity-H") || encoding.isName("Identity-V")) {
        font.cmap = CMap::identity(encoding.isName("Identity-V"));
        font.encoding = encoding.asName();
    } else if (encoding.isName()) {
        font.whyNot = "its codes are read by the CMap /" + encoding.asName() + ", which minipdf does not have";
    } else if (encoding.isStream()) {
        std::string name, problem;
        font.cmap = readCMap(doc, encoding, 0, name, problem);
        if (!font.cmap || !font.cmap->readsAnything()) {
            font.cmap.reset();
            if (problem.empty()) problem = "it has no code ranges";
            font.whyNot = "its CMap cannot be read: " + problem;
            font.problems.push_back("has a CMap that cannot be read (" + problem + "): its text is left out");
        } else {
            font.encoding = "the CMap " + (name.empty() ? std::string("in the file") : "/" + name + " in the file") +
                            " (codes of " + font.cmap->codeLengths() + (font.cmap->codeLengths() == "1" ? " byte)" : " bytes)");
            if (!problem.empty()) {
                font.problems.push_back("has a damaged CMap (" + problem + "): codes that it no longer covers are skipped");
            }
        }
    } else {
        font.whyNot = "it has no /Encoding to read its codes by";
    }
    Object descendants = doc.get(dict, "DescendantFonts");
    Object cidFontObject = descendants.isArray() && !descendants.asArray().empty() ? doc.resolve(descendants.asArray()[0])
                                                                                   : Object();
    if (font.whyNot.empty() && !cidFontObject.isDict()) font.whyNot = "it has no descendant font to take its widths from";
    if (!font.whyNot.empty()) return;

    const Dict& cidFont = cidFontObject.asDict();
    const std::string kind = doc.get(cidFont, "Subtype").asName();
    if (!kind.empty()) font.subtype += " (" + kind + ")";
    font.supported = true;
    font.composite = true;
    font.vertical = font.cmap->vertical;
    if (font.vertical) font.encoding += ", written top to bottom";

    Object descriptorObject = doc.get(cidFont, "FontDescriptor");
    const Dict& descriptor = descriptorObject.asDict();
    font.embedded = hasProgram(descriptor);
    font.style = styleOf(doc, font.baseFont, descriptor);
    readProgram(doc, descriptor, font);
    if (font.program) readCidToGlyph(doc, cidFont, font);

    font.widthSource = "the file";
    if (!readCidWidths(doc, cidFont, font)) {
        font.problems.push_back("has a /W array of widths that is damaged: the characters it does not give a width have "
                                "the default width");
    }
    if (!readVerticalMetrics(doc, cidFont, font) && font.vertical) {
        font.problems.push_back("has a /W2 array of vertical metrics that is damaged: the characters it does not place "
                                "are placed as the default says");
    }

    // Nothing but the /ToUnicode map says what a CID is. A font program
    // could, but the embedded one is only asked for its shapes: with one,
    // the glyphs are drawn whatever the map says, and it is the text alone
    // that is missing.
    const TextMap text = readToUnicode(doc, dict);
    for (const auto& [code, characters] : text.map.text) {
        Font::Character& c = font.character[code];
        c.shape = shapeOfText(characters);
        for (char32_t ch : characters) appendUtf8(c.text, ch);
    }
    font.toUnicode = !font.character.empty();
    const bool drawn = font.drawnFromProgram();
    const char* const consequence = drawn ? "are drawn from the font's program, but their text cannot be read"
                                          : "are placed but shown as boxes, and their text cannot be read";
    std::vector<std::string>& said = drawn ? font.remarks : font.problems;
    if (!text.present) {
        font.encoding += ", no /ToUnicode map";
        said.push_back(std::string("does not say what its characters are (it has no /ToUnicode map): they ") + consequence);
    } else if (!font.toUnicode) {
        font.encoding += ", /ToUnicode map unreadable";
        said.push_back("has a /ToUnicode map that cannot be read (" + text.problem + "): its characters " + consequence);
    } else {
        font.encoding += ", text from its /ToUnicode map";
        if (!text.whole) {
            said.push_back("has a damaged /ToUnicode map (" + text.problem + "): the characters it does not give " +
                           consequence);
        }
    }
}

}  // namespace

Font::Code Font::read(std::string_view string, size_t at) const {
    Code out;
    if (!cmap) {
        out.code = out.cid = static_cast<uint8_t>(string[at]);
        return out;
    }
    const CMap::Code code = cmap->read(string, at);
    out.code = code.code;
    out.bytes = code.bytes;
    // Like Ghostscript and MuPDF, a code that is in a code range but has no
    // CID is passed over, where the PDF standard would show CID 0 for it.
    out.valid = code.valid && cmap->cidOf(code.code, code.bytes, out.cid);
    return out;
}

float Font::widthOf(uint32_t cid) const {
    if (!composite) return width[cid & 0xFF];
    return cid < cidWidth.size() ? cidWidth[cid] : defaultWidth;
}

Font::Vertical Font::verticalOf(uint32_t cid) const {
    const auto found = cidVertical.find(cid);
    if (found != cidVertical.end()) return found->second;
    // Unless the font says otherwise, a glyph hangs from the middle of its top.
    return {defaultAdvance, widthOf(cid) / 2, defaultVy};
}

namespace {

// The entry for a code: of that length, or failing that of the same number
// written with another length, the shortest first (see ToUnicode::find).
const Font::Character* characterOf(const Font& font, uint32_t code, int bytes) {
    auto found = font.character.find(ToUnicode::key(code, bytes));
    if (found != font.character.end()) return &found->second;
    for (int other = 1; other <= 4; ++other) {
        if (other == bytes) continue;
        found = font.character.find(ToUnicode::key(code, other));
        if (found != font.character.end()) return &found->second;
    }
    return nullptr;
}

}  // namespace

char32_t Font::shapeOf(uint32_t code, int bytes) const {
    if (!composite) return unicode[code & 0xFF];
    const Character* found = characterOf(*this, code, bytes);
    return found ? found->shape : 0;
}

int Font::glyphOf(uint32_t cid) const {
    if (!program) return 0;
    uint32_t glyphNumber;
    if (!composite) glyphNumber = glyph[cid & 0xFF];
    else if (cidIsGlyph) glyphNumber = cid;
    else glyphNumber = cid < cidToGlyph.size() ? cidToGlyph[cid] : 0;
    return glyphNumber < static_cast<uint32_t>(program->glyphCount()) ? static_cast<int>(glyphNumber) : 0;
}

bool Font::drawnFromProgram() const {
    if (!program) return false;
    if (composite) return true;
    return std::any_of(std::begin(glyph), std::end(glyph), [](uint16_t g) { return g != 0; });
}

const std::string& Font::textOf(uint32_t code, int bytes) const {
    static const std::string nothing;
    if (!composite) return text[code & 0xFF];
    const Character* found = characterOf(*this, code, bytes);
    return found ? found->text : nothing;
}

std::string Font::describe() const {
    std::string out = baseFont.empty() ? "(unnamed)" : baseFont;
    out += ", " + (subtype.empty() ? std::string("no subtype") : subtype);
    if (!supported) {
        return out + ", not supported yet" + (whyNot.empty() ? "" : " (" + whyNot + ")") + ": its text is left out";
    }
    out += ", " + encoding + ", widths from " + widthSource;
    if (!embedded) {
        out += ", not embedded";
    } else if (program) {
        out += std::string(", embedded TrueType program read") + (programTrouble.empty() ? "" : " in part") + " (" +
               std::to_string(program->glyphCount()) + (program->glyphCount() == 1 ? " glyph" : " glyphs") +
               (programTrouble.empty() ? "" : "; " + programTrouble.front()) + ")";
    } else if (!programTrouble.empty()) {
        out += ", embedded program cannot be read (" + programTrouble.front() + ")";
    } else {
        out += ", embedded program not read yet";
    }
    if (drawnFromProgram()) return out + ", drawn from the program";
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

    if (font->subtype == "Type0") {
        loadComposite(doc, dict, *font);
        return font;
    }
    // Type3 fonts draw their glyphs with content streams, which the code
    // below cannot place.
    if (font->subtype != "Type1" && font->subtype != "TrueType" && font->subtype != "MMType1") return font;
    font->supported = true;

    Object descriptorObject = doc.get(dict, "FontDescriptor");
    const Dict& descriptor = descriptorObject.asDict();
    const int flags = static_cast<int>(doc.get(descriptor, "Flags").asInt(0));
    font->embedded = hasProgram(descriptor);
    readProgram(doc, descriptor, *font);

    const font::StandardFont standard = font::findStandardFont(base);
    font->style = styleOf(doc, base, descriptor);

    // Which glyph each code stands for: a named encoding or the font's own,
    // then the changes /Differences makes to it.
    Object encoding = doc.get(dict, "Encoding");
    const char* const* table = nullptr;
    bool named = encoding.isDict();   // false: the file leaves the encoding to the font program
    if (encoding.isName()) {
        table = baseEncoding(encoding.asName());
        if (table) font->encoding = encoding.asName();
        named = table != nullptr;
    } else if (encoding.isDict()) {
        Object baseName = doc.get(encoding.asDict(), "BaseEncoding");
        table = baseEncoding(baseName.asName());
        if (table) font->encoding = baseName.asName();
    }
    if (!table) {
        // Without a named encoding the font program decides. For a standard
        // font that is known. Other programs are not read yet, so the usual
        // choice for the font type is assumed.
        const bool trueType = font->subtype == "TrueType";
        if (standard != font::StandardFont::None) {
            table = builtInEncoding(standard);
            font->encoding = font::isSymbolic(standard) ? "the font's own encoding" : "StandardEncoding";
        } else {
            table = baseEncoding(trueType ? "WinAnsiEncoding" : "StandardEncoding");
            font->encoding = trueType ? "WinAnsiEncoding (assumed)" : "StandardEncoding (assumed)";
        }
    }
    const EncodedFont& encoded = encodedFont(table, standard);
    std::copy(encoded.unicode, encoded.unicode + 256, font->unicode);
    std::map<int, std::string> renamed;   // the codes /Differences gives another glyph
    if (encoding.isDict()) {
        Object differences = doc.get(encoding.asDict(), "Differences");
        int code = 0;
        for (const Object& item : differences.asArray()) {
            Object value = doc.resolve(item);
            if (value.isNumber()) {
                code = static_cast<int>(std::clamp<int64_t>(value.asInt(), 0, 256));
            } else if (value.isName() && code < 256) {
                renamed[code++] = value.asName();
            }
        }
        if (!renamed.empty()) font->encoding += " with /Differences";
    }
    for (const auto& [code, name] : renamed) font->unicode[code] = characterOf(name, standard);

    if (font->program) {
        std::string names[256];
        for (int c = 0; c < 256; ++c) names[c] = table[c] ? table[c] : "";
        for (const auto& [code, name] : renamed) names[code] = name;
        matchGlyphs(*font, names, named, (flags & kSymbolic) && !(flags & kNonsymbolic));
    }

    // What text each code stands for: the /ToUnicode map says, where there
    // is one; else the glyph's character does.
    const TextMap textMap = readToUnicode(doc, dict);
    const ToUnicode& map = textMap.map;
    font->toUnicode = !map.text.empty();
    if (font->toUnicode) font->encoding += ", text from its /ToUnicode map";
    if (!textMap.whole) {
        // The glyph names still say what most characters are.
        font->problems.push_back("has a damaged /ToUnicode map (" + textMap.problem +
                                 "): where the map does not give the text, it is taken from the names of the glyphs");
    }
    for (int c = 0; c < 256; ++c) {
        const std::u32string* mapped = map.find(static_cast<uint32_t>(c), 1);
        if (mapped) {
            for (char32_t ch : *mapped) appendUtf8(font->text[c], ch);
            // A glyph name that says nothing (as in most embedded subsets)
            // leaves the map as the only word on what the glyph looks like.
            if (font->unicode[c] == 0) font->unicode[c] = shapeOfText(*mapped);
        } else if (font->unicode[c] != 0) {
            appendUtf8(font->text[c], font->unicode[c]);
        }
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
    } else if (standard != font::StandardFont::None) {
        // A standard font may leave its widths out: they are the font's own.
        std::copy(encoded.width, encoded.width + 256, font->width);
        for (const auto& [code, name] : renamed) font->width[code] = widthOf(name, standard);
        font->widthSource = std::string("the standard ") + font::standardFontName(standard) + " metrics";
    } else {
        font::StandardFont metrics;
        if (font->style.mono) metrics = font::StandardFont::Courier;
        else if (flags & kSerif) metrics = font->style.bold ? font::StandardFont::TimesBold : font::StandardFont::Times;
        else metrics = font->style.bold ? font::StandardFont::HelveticaBold : font::StandardFont::Helvetica;
        font->widthSource = std::string("the ") + font::standardFontName(metrics) + " metrics (a guess: the file gives none)";
        for (int c = 0; c < 256; ++c) {
            font->width[c] = static_cast<float>(font::standardWidth(metrics, font->unicode[c] ? font->unicode[c] : U'n'));
        }
    }
    return font;
}

}  // namespace minipdf::pdf
