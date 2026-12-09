#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "pdf/content.h"

namespace minipdf::pdf {

// The characters of one run as UTF-8, exactly as shown, with U+FFFD for
// characters the font does not name.
std::string runText(const TextRun& run);

// The text of a page as UTF-8. Spaces and line breaks that the page makes by
// moving the text position are put back in. The lines are in the order they
// are read in where the page shows what that is (text in columns, a page of
// running text), and in the order the page draws them where it does not (a
// table, a chart, labels beside their text).
std::string extractText(const DisplayList& list);

// The same text character by character, each with the glyph it came from, so
// that a place in the text can be found on the page again.
struct PageText {
    // Where a character is in the display list. A glyph that stands for
    // several characters (a ligature) is the source of each of them. A space
    // or a line break that was put back in has no glyph: both are -1.
    struct Source {
        int32_t run = -1;    // into DisplayList::runs
        int32_t glyph = -1;  // into that run's glyphs
    };
    std::u32string text;
    std::vector<Source> source;  // one for each character of `text`
};
PageText pageText(const DisplayList& list);

}  // namespace minipdf::pdf
