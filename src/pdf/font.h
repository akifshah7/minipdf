#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "font/builtin.h"
#include "font/truetype.h"
#include "pdf/cmap.h"
#include "pdf/object.h"

namespace minipdf::pdf {

class Document;

// What the viewer needs from a PDF font dictionary to place, name and draw
// its characters. Where the file embeds a TrueType program, that is read,
// says which of its glyphs each code stands for, and gives their outlines
// to draw; the glyphs of every other font come from the built-in font.
//
// A simple font has one-byte codes and keeps what it knows in tables of 256.
// A composite (Type0) font has a CMap, which cuts a string into codes of one
// to four bytes and gives each code a CID; it keeps the widths by CID and the
// text by code. The functions at the end answer for either kind.
struct Font {
    std::string baseFont;      // without a subset prefix such as "ABCDEF+"
    std::string subtype;       // Type1, TrueType, Type3, ...; "Type0 (CIDFontType2)" with its CID font
    std::string encoding;      // how codes are named, for display
    std::string widthSource;   // where the widths came from, for display
    bool supported = false;    // false: its text cannot be placed yet
    std::string whyNot;        // for a font that is not supported: the reason
    bool embedded = false;     // the file carries the font program
    bool toUnicode = false;    // the file says what text its codes stand for
    bool composite = false;    // a Type0 font: a CMap reads its codes
    bool vertical = false;     // its text runs down the page (the CMap's /WMode 1)
    font::Style style;         // how the built-in font should draw it, when it does
    // What is wrong with the font where that changes what a page shows: a
    // /ToUnicode map that is missing where only it can name the characters,
    // or one that is damaged; a damaged CMap or array of widths. Each is
    // worded to follow "font /F1 (Name) ".
    std::vector<std::string> problems;
    // The same for what a page does not show: a font drawn from its program
    // looks right without a /ToUnicode map, but its text cannot be read.
    std::vector<std::string> remarks;

    // The font program the file embeds, when it is a TrueType one that
    // could be read. `programTrouble` says what is wrong with it: why it
    // could not be read at all, or what is missing from one that was.
    std::shared_ptr<const font::TrueType> program;
    std::vector<std::string> programTrouble;
    // How the codes were matched to the program's glyphs, for display.
    std::string glyphSource;

    // A simple font, by code.
    float width[256] = {};     // advance, thousandths of an em
    // The character to draw for each code: what its glyph name stands for,
    // or, when the name says nothing, what its text says. 0 when neither is
    // known.
    char32_t unicode[256] = {};
    // What each code adds to the text of the page, as UTF-8: the entry of
    // the /ToUnicode map when the font has one, else the character above.
    // It may be several characters (a ligature) or none (not known).
    std::string text[256];
    // The glyph of the program that each code draws; 0, the glyph a font
    // has for what it lacks, where the program has none for the code.
    uint16_t glyph[256] = {};

    // A composite font.
    struct Character {
        char32_t shape = 0;    // the character to draw
        std::string text;      // UTF-8
    };
    // How a glyph is placed in vertical writing, in thousandths of an em.
    struct Vertical {
        float advance = -1000;   // to the next glyph, along the y axis: negative is down the page
        // From the glyph's origin (the left end of its baseline) to the
        // point that is put at the text position: the middle of its top.
        float vx = 0, vy = 880;
    };
    std::shared_ptr<const CMap> cmap;                   // the /Encoding
    float defaultWidth = 1000;                          // /DW
    std::vector<float> cidWidth;                        // /W, by CID; beyond its end the default
    float defaultAdvance = -1000, defaultVy = 880;      // /DW2
    std::unordered_map<uint32_t, Vertical> cidVertical; // /W2, by CID
    // From the /ToUnicode map, by code and code length (ToUnicode::key).
    std::unordered_map<uint64_t, Character> character;
    // /CIDToGIDMap: the glyph of the program for each CID. Empty when the
    // CID is the glyph number, as /Identity and most files have it.
    std::vector<uint16_t> cidToGlyph;
    bool cidIsGlyph = true;

    // One character code of a string.
    struct Code {
        uint32_t code = 0;   // its bytes as one number
        int bytes = 1;       // how many bytes of the string it is: at least 1
        // False for bytes that are in none of the CMap's code ranges, and for
        // a code the CMap gives no CID: nothing is shown, pass over them.
        bool valid = true;
        uint32_t cid = 0;    // what the widths go by: the CID, or for a simple font the code
    };
    // The code that starts at byte `at` of a string; `at` is inside it.
    Code read(std::string_view string, size_t at) const;

    // The horizontal advance, by CID (for a simple font, by code).
    float widthOf(uint32_t cid) const;
    Vertical verticalOf(uint32_t cid) const;
    // The character to draw and the text, by code. `bytes` is the length of
    // the code; with 0 a code of any length with that number will do.
    char32_t shapeOf(uint32_t code, int bytes = 0) const;
    const std::string& textOf(uint32_t code, int bytes = 0) const;
    // The glyph of the embedded program, by CID (for a simple font, by
    // code); 0 when there is no program or it has no glyph for it.
    int glyphOf(uint32_t cid) const;
    // True when the font's text is drawn from its embedded program: there
    // is one that was read, and it is known which of its glyphs the codes
    // stand for. (A simple font whose program has no code map or names that
    // lead to any glyph is left to the built-in font, which at least shows
    // the right characters.)
    bool drawnFromProgram() const;

    std::string describe() const;
};

std::shared_ptr<const Font> loadFont(Document& doc, const Object& fontObject);

}  // namespace minipdf::pdf
