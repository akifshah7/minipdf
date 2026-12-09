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

    font.widthSource = "the file";
    if (!readCidWidths(doc, cidFont, font)) {
        font.problems.push_back("has a /W array of widths that is damaged: the characters it does not give a width have "
                                "the default width");
    }
    if (!readVerticalMetrics(doc, cidFont, font) && font.vertical) {
        font.problems.push_back("has a /W2 array of vertical metrics that is damaged: the characters it does not place "
                                "are placed as the default says");
    }

    // Nothing but the /ToUnicode map says what a CID is: the font program,
    // which could, is not read yet.
    const TextMap text = readToUnicode(doc, dict);
    for (const auto& [code, characters] : text.map.text) {
        Font::Character& c = font.character[code];
        c.shape = shapeOfText(characters);
        for (char32_t ch : characters) appendUtf8(c.text, ch);
    }
    font.toUnicode = !font.character.empty();
    const char* const consequence = "are placed but shown as boxes, and their text cannot be read";
    if (!text.present) {
        font.encoding += ", no /ToUnicode map";
        font.problems.push_back(std::string("does not say what its characters are (it has no /ToUnicode map): they ") +
                                consequence);
    } else if (!font.toUnicode) {
        font.encoding += ", /ToUnicode map unreadable";
        font.problems.push_back("has a /ToUnicode map that cannot be read (" + text.problem + "): its characters " +
                                consequence);
    } else {
        font.encoding += ", text from its /ToUnicode map";
        if (!text.whole) {
            font.problems.push_back("has a damaged /ToUnicode map (" + text.problem + "): the characters it does not give " +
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

    const font::StandardFont standard = font::findStandardFont(base);
    font->style = styleOf(doc, base, descriptor);

    // Which glyph each code stands for: a named encoding or the font's own,
    // then the changes /Differences makes to it.
    Object encoding = doc.get(dict, "Encoding");
    const char* const* table = nullptr;
    if (encoding.isName()) {
        table = baseEncoding(encoding.asName());
        if (table) font->encoding = encoding.asName();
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
