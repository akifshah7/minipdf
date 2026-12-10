#include "pdf/search.h"

#include <algorithm>
#include <cmath>

namespace minipdf::pdf {

namespace {

bool isSpace(char32_t c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == 0xA0; }

// The small form of a letter, one character for one, for the scripts the
// viewer has text in so far.
char32_t lower(char32_t c) {
    if (c < 0x80) return c >= 'A' && c <= 'Z' ? c + 32 : c;
    if (c == 0xB5) return 0x3BC;  // the micro sign is the Greek letter
    if (c >= 0xC0 && c <= 0xDE) return c == 0xD7 ? c : c + 32;
    if (c >= 0x100 && c <= 0x17F) {
        if (c == 0x130) return 'i';   // the capital I with a dot
        if (c == 0x178) return 0xFF;  // the capital of y with a diaeresis, which Latin-1 has
        if (c == 0x17F) return 's';   // the long s
        if (c == 0x138 || c == 0x149) return c;  // small letters without a capital
        // Capital and small letter side by side: the capital even up to
        // U+0137 and from U+014A, odd in the two stretches between.
        const bool capitalIsOdd = (c >= 0x139 && c <= 0x148) || c >= 0x179;
        return (c & 1) == (capitalIsOdd ? 1u : 0u) ? c + 1 : c;
    }
    if (c == 0x218 || c == 0x21A) return c + 1;  // the Romanian S and T with a comma below
    if (c == 0x386) return 0x3AC;
    if (c >= 0x388 && c <= 0x38A) return c + 37;
    if (c == 0x38C) return 0x3CC;
    if (c == 0x38E || c == 0x38F) return c + 63;
    if (c >= 0x391 && c <= 0x3AB) return c == 0x3A2 ? c : c + 32;
    if (c == 0x3C2) return 0x3C3;  // the sigma that ends a word
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    if (c >= 0x410 && c <= 0x42F) return c + 32;
    if (c == 0x2126) return 0x3C9;  // the ohm sign is a capital omega,
    if (c == 0x212A) return 'k';    // the kelvin sign a K
    if (c == 0x212B) return 0xE5;   // and the angstrom sign an A with a ring
    return c;
}

// The text as it is compared, and for each of its characters the character
// of `text` it came from when `from` is given.
std::u32string fold(std::u32string_view text, std::vector<size_t>* from) {
    static const char32_t* const kLigatures[] = {U"ff", U"fi", U"fl", U"ffi", U"ffl", U"st", U"st"};
    std::u32string out;
    auto add = [&](char32_t c, size_t i) {
        out += c;
        if (from) from->push_back(i);
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const char32_t c = text[i];
        if (isSpace(c)) {
            if (!out.empty() && out.back() != ' ') add(' ', i);
        } else if (c >= 0xFB00 && c <= 0xFB06) {
            for (const char32_t* letter = kLigatures[c - 0xFB00]; *letter; ++letter) add(*letter, i);
        } else {
            add(lower(c), i);
        }
    }
    if (!out.empty() && out.back() == ' ') {
        out.pop_back();
        if (from) from->pop_back();
    }
    return out;
}

}  // namespace

std::u32string foldForSearch(std::u32string_view text) { return fold(text, nullptr); }

namespace {

// What can be part of a word, roughly: letters and digits, as far as the
// case table above knows scripts, and everything beyond that but spaces and
// punctuation.
bool isWordCharacter(char32_t c) {
    if (c < 0x80) return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (c < 0xC0) return c == 0xAA || c == 0xB5 || c == 0xBA;
    if (c == 0xD7 || c == 0xF7 || c == 0xFFFD) return false;
    return !(c >= 0x2000 && c <= 0x206F) && !(c >= 0x3000 && c <= 0x303F);
}

bool isLetter(char32_t c) { return isWordCharacter(c) && !(c >= '0' && c <= '9'); }

// The characters a word is divided or joined with: the hyphen of the
// keyboard, the soft hyphen and the hyphen proper.
bool isHyphen(char32_t c) { return c == '-' || c == 0xAD || c == 0x2010; }

// What a hyphen at the end of a line may be to a search.
enum class Joint : uint8_t {
    None,
    Joined,    // it joins what stands either side of the line break: the break is no space
    Divided    // and it may only divide a word there, so the word is found without it too
};

// For each character of the folded text, whether it is a hyphen at the end
// of a line with the word going on in the next: the text has it as a hyphen,
// one space for the line break, and the rest of the word. A hyphen between
// two letters may be the division of one word ("compres-", "sion") or part
// of how a word is written ("well-", "known"), and nothing on the page says
// which; one with a digit either side ("pages 3-", "5") is never a division.
// A dash with a space before it joins nothing.
std::vector<Joint> lineEndHyphens(const std::u32string& text, const std::u32string& have,
                                  const std::vector<size_t>& from) {
    std::vector<Joint> joints(have.size(), Joint::None);
    for (size_t i = 1; i + 2 < have.size(); ++i) {
        if (!isHyphen(have[i]) || have[i + 1] != U' ') continue;
        const size_t hyphen = from[i], next = from[i + 2];
        if (std::find(text.begin() + static_cast<long>(hyphen), text.begin() + static_cast<long>(next), U'\n') ==
            text.begin() + static_cast<long>(next)) {
            continue;   // a hyphen and a space within a line
        }
        const char32_t before = text[hyphen - 1], after = text[next];
        if (!isWordCharacter(before) || !isWordCharacter(after)) continue;
        joints[i] = isLetter(before) && isLetter(after) ? Joint::Divided : Joint::Joined;
    }
    return joints;
}

// Where the needle ends when the folded text has it from `at` on, or npos.
// Besides character for character, a hyphen at the end of a line is passed
// over with its line break where the needle goes on with the word, and its
// line break alone where the needle has the hyphen and no space after it.
size_t matchEnd(const std::u32string& have, const std::vector<Joint>& joints, const std::u32string& wanted, size_t at) {
    size_t i = at;
    for (size_t j = 0; j < wanted.size();) {
        if (i >= have.size()) return std::u32string::npos;
        if (joints[i] != Joint::None && isHyphen(wanted[j])) {
            ++i;
            ++j;
            if (j < wanted.size() && wanted[j] != U' ') ++i;
        } else if (joints[i] == Joint::Divided && j > 0) {
            i += 2;
        } else if (have[i] == wanted[j]) {
            ++i;
            ++j;
        } else {
            return std::u32string::npos;
        }
    }
    return i;
}

// The hit that covers the characters from `begin` up to `end` of the page's
// text, with where they are on the page.
TextHit hitAt(const DisplayList& list, const PageText& text, size_t begin, size_t end) {
    TextHit hit;
    hit.begin = begin;
    hit.end = end;
    bool onLine = false;
    for (size_t i = hit.begin; i < hit.end && i < text.source.size(); ++i) {
        const PageText::Source source = text.source[i];
        if (source.run < 0 || static_cast<size_t>(source.run) >= list.runs.size()) {
            if (text.text[i] == '\n') onLine = false;
            continue;
        }
        const TextRun& run = list.runs[static_cast<size_t>(source.run)];
        if (source.glyph < 0 || static_cast<size_t>(source.glyph) >= run.glyphs.size()) continue;
        const Glyph& g = run.glyphs[static_cast<size_t>(source.glyph)];
        // From the glyph's text position to where its own advance ends,
        // which in vertical writing is down the column.
        const double startX = g.x + (g.vx * run.a + g.vy * run.c) / 1000.0;
        const double startY = g.y + (g.vx * run.b + g.vy * run.d) / 1000.0;
        const double endX = startX + (run.vertical ? g.advance * run.c : g.width * run.a) / 1000.0;
        const double endY = startY + (run.vertical ? g.advance * run.d : g.width * run.b) / 1000.0;
        if (!onLine) {
            TextHit::Stretch line;
            line.x = startX;
            line.y = startY;
            hit.lines.push_back(line);
            onLine = true;
        }
        TextHit::Stretch& line = hit.lines.back();
        line.dx = endX - line.x;
        line.dy = endY - line.y;
        line.size = std::max(line.size, std::hypot(run.c, run.d));
    }
    return hit;
}

}  // namespace

std::vector<TextHit> findText(const DisplayList& list, const PageText& text, std::u32string_view needle) {
    std::vector<TextHit> hits;
    const std::u32string wanted = foldForSearch(needle);
    if (wanted.empty()) return hits;
    std::vector<size_t> from;
    const std::u32string have = fold(text.text, &from);

    const std::vector<Joint> joints = lineEndHyphens(text.text, have, from);
    for (size_t at = have.find(wanted[0]); at != std::u32string::npos;) {
        const size_t end = matchEnd(have, joints, wanted, at);
        if (end != std::u32string::npos) hits.push_back(hitAt(list, text, from[at], from[end - 1] + 1));
        at = have.find(wanted[0], end != std::u32string::npos ? end : at + 1);
    }

    // A word that the page sets with its letters apart, too short for the
    // text to have taken it for one word: every letter stands by itself,
    // with a space between each two that was put in for the gap and is no
    // space of the file's own.
    if (wanted.size() >= 2 && wanted.find(U' ') == std::u32string::npos) {
        std::u32string apart;
        for (char32_t c : wanted) {
            if (!apart.empty()) apart += U' ';
            apart += c;
        }
        const size_t plain = hits.size();
        for (size_t at = have.find(apart); at != std::u32string::npos;) {
            const size_t end = at + apart.size();
            bool alone = (at == 0 || !isWordCharacter(have[at - 1])) && (end == have.size() || !isWordCharacter(have[end]));
            for (size_t i = at + 1; alone && i < end; i += 2) {
                const size_t space = from[i];
                alone = text.text[space] == U' ' && text.source[space].run < 0;
            }
            if (alone) hits.push_back(hitAt(list, text, from[at], from[end - 1] + 1));
            at = have.find(apart, alone ? end : at + 1);
        }
        std::inplace_merge(hits.begin(), hits.begin() + static_cast<long>(plain), hits.end(),
                           [](const TextHit& a, const TextHit& b) { return a.begin < b.begin; });
    }
    return hits;
}

}  // namespace minipdf::pdf
