#include "pdf/cmap.h"

#include <algorithm>
#include <iterator>

#include "pdf/encoding.h"
#include "pdf/lexer.h"

namespace minipdf::pdf {

namespace {

// Maps beyond this are not text; the limit keeps a damaged one from growing.
const size_t kMaxEntries = 1 << 17;
const uint32_t kMaxRange = 1 << 16;

// A character code: the bytes of the string as one number, and how many
// bytes there were.
bool codeOf(const Token& t, std::string& scratch, uint32_t& code, int* length = nullptr) {
    if (!t.isString()) return false;
    const std::string_view bytes = Lexer::stringBytes(t, scratch);
    if (bytes.empty() || bytes.size() > 4) return false;
    code = 0;
    for (char c : bytes) code = (code << 8) | static_cast<uint8_t>(c);
    if (length) *length = static_cast<int>(bytes.size());
    return true;
}

bool stops(const Token& t) { return t.type == Tok::Eof || t.type == Tok::Keyword; }

// "one of its entries cannot be read", after whatever else is wrong.
void addUnreadable(std::string& problem, size_t unreadable) {
    if (unreadable == 0) return;
    if (!problem.empty()) problem += ", and ";
    problem += unreadable == 1 ? "one of its entries cannot be read"
                               : std::to_string(unreadable) + " of its entries cannot be read";
}

// The text a destination stands for: UTF-16, high byte first. A glyph name
// is allowed in its place.
bool textOf(const Token& t, std::string& scratch, std::u32string& text) {
    text.clear();
    if (t.type == Tok::Name) {
        const char32_t c = glyphNameToUnicode(Lexer::nameOf(t));
        if (c != 0) text += c;
        return c != 0;
    }
    if (!t.isString()) return false;
    const std::string_view bytes = Lexer::stringBytes(t, scratch);
    if (bytes.size() == 1) {
        text += static_cast<char32_t>(static_cast<uint8_t>(bytes[0]));   // one byte where two belong
        return true;
    }
    for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
        char32_t unit = (static_cast<uint8_t>(bytes[i]) << 8) | static_cast<uint8_t>(bytes[i + 1]);
        if (unit >= 0xD800 && unit < 0xDC00 && i + 3 < bytes.size()) {
            const char32_t low = (static_cast<uint8_t>(bytes[i + 2]) << 8) | static_cast<uint8_t>(bytes[i + 3]);
            if (low >= 0xDC00 && low < 0xE000) {
                unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
                i += 2;
            }
        }
        if (unit >= 0xD800 && unit < 0xE000) unit = 0xFFFD;   // half of a pair
        text += unit;
    }
    return !text.empty();
}

}  // namespace

ToUnicode parseToUnicode(std::string_view data) {
    ToUnicode map;
    Lexer lexer(data);
    std::string scratch;
    std::u32string text;
    size_t unreadable = 0;   // entries that had to be left out
    bool cutOff = false;     // a list that does not end as it should
    bool begun = false, ended = false;
    int length = 0;   // of the code being read
    auto add = [&](uint32_t code, const std::u32string& value) {
        // A map to U+0000 is how some programs say "nothing".
        if (map.text.size() < kMaxEntries && !(value.size() == 1 && value[0] == 0)) {
            map.text[ToUnicode::key(code, length)] = value;
        }
    };
    // The token that ends a list: anything else in its place means the list
    // was cut off or overwritten.
    auto closes = [&](const Token& t, const char* keyword) {
        if (!t.isKeyword(keyword)) cutOff = true;
        if (t.isKeyword("endcmap")) ended = true;
    };

    for (;;) {
        Token t = lexer.next();
        if (t.type == Tok::Eof) break;
        if (t.isKeyword("begincmap")) begun = true;
        if (t.isKeyword("endcmap")) ended = true;
        if (t.isKeyword("beginbfchar")) {
            for (;;) {
                const Token source = lexer.next();
                if (stops(source)) {
                    closes(source, "endbfchar");
                    break;
                }
                const Token target = lexer.next();
                if (stops(target)) {
                    closes(target, "");
                    break;
                }
                uint32_t code;
                if (codeOf(source, scratch, code, &length) && textOf(target, scratch, text)) add(code, text);
                else ++unreadable;
            }
        } else if (t.isKeyword("beginbfrange")) {
            for (;;) {
                const Token first = lexer.next();
                if (stops(first)) {
                    closes(first, "endbfrange");
                    break;
                }
                const Token last = lexer.next();
                if (stops(last)) {
                    closes(last, "");
                    break;
                }
                uint32_t lo = 0, hi = 0;
                const bool sound = codeOf(first, scratch, lo, &length) && codeOf(last, scratch, hi) && lo <= hi &&
                                   hi - lo < kMaxRange;
                Token target = lexer.next();
                if (stops(target)) {
                    closes(target, "");
                    break;
                }
                if (target.type == Tok::ArrayOpen) {
                    // One destination for each code of the range.
                    bool all = sound;
                    uint32_t given = 0;
                    for (uint32_t code = lo;; ++code, ++given) {
                        target = lexer.next();
                        if (target.type == Tok::ArrayClose || stops(target)) break;
                        if (sound && code <= hi && code >= lo && textOf(target, scratch, text)) add(code, text);
                        else all = false;
                    }
                    // Too few destinations leave codes of the range without their text.
                    if (!all || (target.type == Tok::ArrayClose && given != hi - lo + 1)) ++unreadable;
                    if (target.type != Tok::ArrayClose) {
                        closes(target, "");
                        break;
                    }
                } else if (sound && textOf(target, scratch, text)) {
                    // The destination is for the first code; it counts up from there.
                    char32_t value = text.back();
                    for (uint32_t code = lo;; ++code, ++value) {
                        const bool character = value <= 0x10FFFF && !(value >= 0xD800 && value < 0xE000);
                        text.back() = character ? value : 0xFFFD;   // counted out of Unicode
                        add(code, text);
                        if (code == hi) break;
                    }
                } else {
                    ++unreadable;
                }
            }
        }
    }

    if (cutOff || (begun && !ended)) map.problem = "it stops before its end";
    addUnreadable(map.problem, unreadable);
    return map;
}

const std::u32string* ToUnicode::find(uint32_t code, int bytes) const {
    auto found = text.find(key(code, bytes));
    if (found != text.end()) return &found->second;
    for (int other = 1; other <= 4; ++other) {
        if (other == bytes) continue;
        found = text.find(key(code, other));
        if (found != text.end()) return &found->second;
    }
    return nullptr;
}

CMapSource parseCMap(std::string_view data) {
    CMapSource out;
    Lexer lexer(data);
    std::string scratch;
    size_t unreadable = 0;
    bool cutOff = false, begun = false, ended = false;
    Token before, beforeThat;   // the two tokens ahead of a keyword: "/WMode 1 def"
    const size_t kMaxRanges = 1 << 16;

    // A list of entries up to its end keyword. Each entry is `codes` codes
    // and then, with `number`, a CID. Returns false when the list does not
    // end as it should.
    auto list = [&](const char* end, int codes, bool number, std::vector<CMapSource::Range>& into) {
        for (;;) {
            CMapSource::Range range;
            Token t = lexer.next();
            if (stops(t)) {
                if (t.isKeyword("endcmap")) ended = true;
                return t.isKeyword(end);
            }
            int loBytes = 0, hiBytes = 0;
            bool sound = codeOf(t, scratch, range.lo, &loBytes);
            hiBytes = loBytes;
            range.hi = range.lo;
            if (codes == 2) {
                t = lexer.next();
                if (stops(t)) return false;
                sound = codeOf(t, scratch, range.hi, &hiBytes) && sound;
            }
            if (number) {
                t = lexer.next();
                if (stops(t)) return false;
                sound = sound && t.type == Tok::Int && t.i >= 0 && t.i <= 0xFFFF;
                range.cid = sound ? static_cast<uint32_t>(t.i) : 0;
            }
            range.bytes = loBytes;
            sound = sound && loBytes == hiBytes && range.lo <= range.hi;
            if (sound && into.size() < kMaxRanges) into.push_back(range);
            else ++unreadable;
        }
    };

    for (;;) {
        const Token t = lexer.next();
        if (t.type == Tok::Eof) break;
        if (t.type == Tok::Keyword) {
            if (t.text == "begincmap") begun = true;
            else if (t.text == "endcmap") ended = true;
            else if (t.text == "begincodespacerange") cutOff = !list("endcodespacerange", 2, false, out.spaces) || cutOff;
            else if (t.text == "begincidrange") cutOff = !list("endcidrange", 2, true, out.cids) || cutOff;
            else if (t.text == "begincidchar") cutOff = !list("endcidchar", 1, true, out.cids) || cutOff;
            else if (t.text == "beginnotdefrange") cutOff = !list("endnotdefrange", 2, true, out.notdefs) || cutOff;
            else if (t.text == "beginnotdefchar") cutOff = !list("endnotdefchar", 1, true, out.notdefs) || cutOff;
            else if (t.text == "usecmap" && before.type == Tok::Name) out.useCMap = Lexer::nameOf(before);
            else if (t.text == "def" && beforeThat.type == Tok::Name) {
                const std::string name = Lexer::nameOf(beforeThat);
                if (name == "WMode" && before.type == Tok::Int) out.wmode = before.i == 1 ? 1 : 0;
                if (name == "CMapName" && before.type == Tok::Name) out.name = Lexer::nameOf(before);
            }
        }
        beforeThat = before;
        before = t;
    }
    if (cutOff || (begun && !ended)) out.problem = "it stops before its end";
    addUnreadable(out.problem, unreadable);
    return out;
}

std::shared_ptr<const CMap> CMap::identity(bool vertical) {
    auto make = [](bool down) {
        CMapSource source;
        source.spaces.push_back({2, 0x0000, 0xFFFF, 0});
        source.cids.push_back({2, 0x0000, 0xFFFF, 0});
        auto cmap = std::make_shared<CMap>();
        cmap->add(source);
        cmap->vertical = down;
        return cmap;
    };
    static const std::shared_ptr<const CMap> across = make(false), down = make(true);
    return vertical ? down : across;
}

void CMap::assign(Spans& spans, uint32_t lo, uint32_t hi, uint32_t cid, bool counting) {
    // Whatever was there for these codes gives way; what sticks out on
    // either side stays.
    auto it = spans.lower_bound(lo);
    if (it != spans.begin() && std::prev(it)->second.hi >= lo) --it;
    while (it != spans.end() && it->first <= hi) {
        const uint32_t oldLo = it->first;
        const Span old = it->second;
        it = spans.erase(it);
        if (oldLo < lo) spans[oldLo] = {lo - 1, old.cid};
        if (old.hi > hi) spans[hi + 1] = {old.hi, counting ? old.cid + (hi + 1 - oldLo) : old.cid};
    }
    spans[lo] = {hi, cid};
}

void CMap::add(const CMapSource& source) {
    const size_t kMaxSpans = 1 << 17;
    for (const CMapSource::Range& range : source.spaces) {
        Space space;
        space.bytes = range.bytes;
        for (int i = 0; i < range.bytes; ++i) {
            const int shift = 8 * (range.bytes - 1 - i);
            space.lo[i] = static_cast<uint8_t>(range.lo >> shift);
            space.hi[i] = static_cast<uint8_t>(range.hi >> shift);
        }
        if (spaces_.size() < 256) spaces_.push_back(space);
    }
    for (const CMapSource::Range& range : source.cids) {
        if (cids_[range.bytes].size() < kMaxSpans) assign(cids_[range.bytes], range.lo, range.hi, range.cid, true);
    }
    for (const CMapSource::Range& range : source.notdefs) {
        if (notdefs_[range.bytes].size() < kMaxSpans) assign(notdefs_[range.bytes], range.lo, range.hi, range.cid, false);
    }
    if (source.wmode >= 0) vertical = source.wmode == 1;
}

CMap::Code CMap::read(std::string_view string, size_t at) const {
    const size_t left = string.size() - at;
    auto byte = [&](size_t i) { return static_cast<uint8_t>(string[at + i]); };
    Code out;
    // The shortest code that fits a range is the code.
    for (int bytes = 1; bytes <= 4 && static_cast<size_t>(bytes) <= left; ++bytes) {
        out.code = (out.code << 8) | byte(static_cast<size_t>(bytes) - 1);
        for (const Space& space : spaces_) {
            if (space.bytes != bytes) continue;
            bool inside = true;
            for (int i = 0; i < bytes && inside; ++i) inside = byte(static_cast<size_t>(i)) >= space.lo[i] && byte(static_cast<size_t>(i)) <= space.hi[i];
            if (inside) {
                out.bytes = bytes;
                out.valid = true;
                return out;
            }
        }
    }
    // None fits. The range the bytes fit furthest says how many to pass
    // over; when not even the first byte fits one, the shortest range does.
    int best = -1, bestBytes = 0;
    for (const Space& space : spaces_) {
        int fit = 0;
        while (fit < space.bytes && static_cast<size_t>(fit) < left && byte(static_cast<size_t>(fit)) >= space.lo[fit] &&
               byte(static_cast<size_t>(fit)) <= space.hi[fit]) {
            ++fit;
        }
        if (fit > best || (fit == best && space.bytes < bestBytes)) {
            best = fit;
            bestBytes = space.bytes;
        }
    }
    out.bytes = static_cast<int>(std::min<size_t>(left, static_cast<size_t>(std::max(bestBytes, 1))));
    out.code = 0;
    for (int i = 0; i < out.bytes; ++i) out.code = (out.code << 8) | byte(static_cast<size_t>(i));
    out.valid = false;
    return out;
}

bool CMap::cidOf(uint32_t code, int bytes, uint32_t& cid) const {
    if (bytes < 1 || bytes > 4) return false;
    for (const Spans* spans : {&cids_[bytes], &notdefs_[bytes]}) {
        auto it = spans->upper_bound(code);
        if (it == spans->begin()) continue;
        --it;
        if (code > it->second.hi) continue;
        cid = spans == &cids_[bytes] ? it->second.cid + (code - it->first) : it->second.cid;
        return true;
    }
    return false;
}

std::string CMap::codeLengths() const {
    bool has[5] = {};
    for (const Space& space : spaces_) has[space.bytes] = true;
    std::string out;
    for (int bytes = 1; bytes <= 4; ++bytes) {
        if (!has[bytes]) continue;
        if (!out.empty()) out += " or ";
        out += std::to_string(bytes);
    }
    return out;
}

}  // namespace minipdf::pdf
