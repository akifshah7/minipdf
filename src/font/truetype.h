#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "base/geometry.h"
#include "font/outline.h"

namespace minipdf::font {

// A TrueType font program, as a PDF file embeds it: the tables are found
// when it is opened, and a glyph's outline is read from them when it is
// asked for.
//
// Like the rest of the reading code it never throws and never reads past the
// data it was given. A font with a table missing or cut short gives what its
// other tables hold; a glyph whose data is damaged is refused by itself,
// with the reason, and the glyphs around it still read. Once made, a font
// does not change, so it can be used from several threads.
class TrueType {
public:
    struct Table {
        std::string tag;      // four characters, e.g. "glyf"
        uint32_t checksum = 0;
        uint32_t offset = 0;  // from the start of the font
        uint32_t length = 0;  // as the directory gives it
        uint32_t present = 0; // how much of it the data really has
    };

    // One of the font's tables from character codes to glyphs.
    struct CodeMap {
        int platform = 0;   // 0 Unicode, 1 Macintosh, 3 Windows
        int encoding = 0;   // on Windows: 0 symbol, 1 Unicode, 10 Unicode beyond U+FFFF
        int format = 0;
        bool readable = false;  // false: a format that is not read, or a map that is cut short
        uint32_t offset = 0;    // where it starts in the cmap table
    };

    struct Glyph {
        Outline outline;      // empty for a glyph without a shape, such as the space
        int contours = 0;
        int points = 0;       // as the font stores them, before curves are made of them
        // For a glyph that is put together from others: those glyphs, in
        // order (only the ones it names itself, not what they are made of).
        std::vector<int> components;
        Rect box;             // as the glyph's header gives it
    };

    // Takes the bytes of a font file. Null, with the reason, when they are
    // not a font whose glyphs can be read: not a TrueType file at all, or one
    // without the tables that hold the outlines.
    static std::shared_ptr<const TrueType> read(std::string data, std::string* why = nullptr);

    size_t size() const { return data_.size(); }   // of the font file, in bytes
    // A number no other font read by this process has, and never 0: what a
    // cache of its glyphs can go by after the font itself is gone.
    uint32_t id() const { return id_; }
    const std::vector<Table>& tables() const { return tables_; }
    const Table* table(std::string_view tag) const;
    // What is wrong with the font but could be worked around.
    const std::vector<std::string>& problems() const { return problems_; }

    int glyphCount() const { return glyphCount_; }
    int unitsPerEm() const { return unitsPerEm_; }
    Rect box() const { return box_; }          // of all glyphs, as the head table gives it
    int ascent() const { return ascent_; }     // from the hhea table; 0 without one
    int descent() const { return descent_; }   // negative below the baseline

    // The outline of a glyph, in font units. False, with the reason, for a
    // glyph the font does not have or whose data cannot be read.
    bool glyph(int index, Glyph& out, std::string* why = nullptr) const;

    // From the hmtx table, in font units; 0 without one.
    int advance(int glyph) const;
    int leftSideBearing(int glyph) const;

    const std::vector<CodeMap>& codeMaps() const { return codeMaps_; }
    bool hasCodeMap(int platform, int encoding) const { return findCodeMap(platform, encoding) != nullptr; }
    // The glyph a code map gives a character code; 0, the glyph a font shows
    // for what it does not have, when the map has no entry or is not there.
    int glyphFor(int platform, int encoding, uint32_t code) const;

    // The names the post table gives the glyphs. Many fonts have none.
    bool hasGlyphNames() const { return !names_.empty(); }
    std::string_view glyphName(int glyph) const;
    // The glyph with a name or, failing that, with a name for the same
    // character ("mu" finds "mu1"). 0 when there is none.
    int glyphByName(std::string_view name) const;

private:
    // The points of a glyph as the font stores them: on the outline or, for
    // the control points of curves, off it.
    struct Points {
        std::vector<Point> at;
        std::vector<uint8_t> onCurve;
        std::vector<int> contourEnds;  // the index of the last point of each contour
    };
    struct Budget {
        int components = 0;
    };

    TrueType() = default;
    bool open(std::string* why);
    void readCodeMaps();
    void readGlyphNames();
    const CodeMap* findCodeMap(int platform, int encoding) const;
    std::string_view tableData(std::string_view tag) const;
    bool glyphData(int index, std::string_view& data, std::string* why) const;
    bool readPoints(int index, int depth, Budget& budget, Points& out, Glyph* top, std::string* why) const;
    bool readSimple(std::string_view data, int contours, Points& out, std::string* why) const;
    bool readComposite(std::string_view data, int depth, Budget& budget, Points& out, Glyph* top, std::string* why) const;

    std::string data_;
    uint32_t id_ = 0;
    std::vector<Table> tables_;
    std::vector<std::string> problems_;
    int glyphCount_ = 0;
    int unitsPerEm_ = 0;
    bool longOffsets_ = false;   // the loca table has four bytes for a glyph, not two
    Rect box_;
    int ascent_ = 0, descent_ = 0;
    int advances_ = 0;           // how many glyphs the hmtx table gives an advance of their own
    std::vector<CodeMap> codeMaps_;
    std::vector<std::string_view> names_;   // by glyph; into data_ or the table of standard names
    std::unordered_map<std::string_view, int> byName_;
    // By the character a name stands for; made when a name is first not found.
    mutable std::once_flag charactersMade_;
    mutable std::unordered_map<char32_t, int> byCharacter_;
};

}  // namespace minipdf::font
