#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace minipdf::pdf {

// A font's /ToUnicode map: the text each character code stands for, which
// may be several characters (a ligature) and need not be what the glyph's
// name says.
struct ToUnicode {
    // By character code and its length in bytes (see key()): <41> and <0041>
    // are different codes where a font has codes of both lengths.
    std::unordered_map<uint64_t, std::u32string> text;
    // What is wrong with the map, in words, when part of it could not be
    // read or it stops early. Empty for a map that is sound.
    std::string problem;

    static uint64_t key(uint32_t code, int bytes) { return (static_cast<uint64_t>(bytes) << 32) | code; }
    // The text of a code of that many bytes. Maps are often written with
    // codes of another length than the font reads (<41> for the two-byte
    // code 0x0041), so failing that the same number at another length
    // counts, the shortest first. Null when the map has neither.
    const std::u32string* find(uint32_t code, int bytes) const;
};

// Reads the bfchar and bfrange sections of a ToUnicode CMap. Never fails:
// entries that cannot be read are left out and `problem` says so, and a map
// that makes no sense comes back empty.
ToUnicode parseToUnicode(std::string_view data);

// What one CMap says of how strings are read, as it is written: the code
// ranges, and the CIDs of the codes. A CMap that builds on another one
// (usecmap) has only what it adds or changes.
struct CMapSource {
    struct Range {
        int bytes = 0;         // the length of the codes
        uint32_t lo = 0, hi = 0;
        uint32_t cid = 0;      // of `lo`; the codes after it count up from there
    };
    std::vector<Range> spaces;   // codespace ranges; `cid` is not used
    std::vector<Range> cids;     // cidrange and cidchar, in the order given
    std::vector<Range> notdefs;  // notdefrange and notdefchar: every code of a range has the one CID
    int wmode = -1;              // /WMode: 0 across, 1 down the page; -1 when not given
    std::string name;            // /CMapName
    std::string useCMap;         // the name before `usecmap`
    std::string problem;         // as for ToUnicode
};

CMapSource parseCMap(std::string_view data);

// The CMap a composite font names as its /Encoding, ready to use: it cuts
// the bytes of a string into character codes, which may be of one to four
// bytes and of different lengths in one string, and gives each code its CID.
class CMap {
public:
    struct Code {
        uint32_t code = 0;   // the bytes as one number
        int bytes = 1;       // how many of the string it took: at least 1
        // False for bytes that are in none of the code ranges. `bytes` is
        // then how many to pass over, by the rule that keeps what follows in
        // step: as many as the range that the bytes fit furthest has.
        bool valid = false;
    };

    // Identity-H or Identity-V: two bytes are one code, and the code is the CID.
    static std::shared_ptr<const CMap> identity(bool vertical);

    // Adds what a CMap says on top of what is here, which is how a CMap
    // builds on another: where both give a code a CID, the one added wins.
    void add(const CMapSource& source);

    // The code that starts at byte `at` of a string; `at` is inside it.
    Code read(std::string_view string, size_t at) const;
    // The CID of a code: what a cidrange or cidchar gives it, failing that
    // a notdef range. False for a code the CMap gives no CID at all.
    bool cidOf(uint32_t code, int bytes, uint32_t& cid) const;

    bool readsAnything() const { return !spaces_.empty(); }
    // The lengths its codes have, such as "1 or 2", for display.
    std::string codeLengths() const;

    bool vertical = false;   // /WMode 1: the text runs down the page

private:
    struct Space {
        int bytes = 0;
        uint8_t lo[4] = {}, hi[4] = {};   // each byte of a code lies between its two
    };
    struct Span {
        uint32_t hi = 0, cid = 0;
    };
    // Ranges that do not overlap, by their first code, for each code length.
    using Spans = std::map<uint32_t, Span>;
    static void assign(Spans& spans, uint32_t lo, uint32_t hi, uint32_t cid, bool counting);

    std::vector<Space> spaces_;
    Spans cids_[5], notdefs_[5];
};

}  // namespace minipdf::pdf
