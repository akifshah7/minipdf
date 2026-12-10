#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "pdf/content.h"
#include "pdf/text.h"

namespace minipdf::pdf {

// One place where a page has the text that was looked for.
struct TextHit {
    size_t begin = 0, end = 0;  // the characters of PageText::text it covers
    // The part of it that lies on one line, in page units.
    struct Stretch {
        double x = 0, y = 0;    // where it starts: the text position of its first glyph
        double dx = 0, dy = 0;  // from there to where its last glyph ends, without the spacing after that
        double size = 0;        // the height of its type on the page
    };
    std::vector<Stretch> lines;  // one, or more when the hit runs over a line break
};

// What text is compared as: letters in their small form (Latin, Greek and
// Cyrillic; other scripts have their case left as it is), the ligature
// characters as their letters, and every stretch of spaces and line breaks
// as one space, with none at either end.
std::u32string foldForSearch(std::u32string_view text);

// Every place on a page where its text has `needle`, in the order of the
// text: `text` is pageText(list). Text is compared as foldForSearch has it,
// so a capital finds a small letter and a space in the needle a line break
// on the page. The needle is found anywhere, also inside a word; a hit
// starts no earlier than where the one before it ended. A word that the
// page divides at the end of a line ("compres-", "sion") is found by the
// word: a hyphen that ends a line between two letters, and the line break
// after it, may be passed over, and the hit then covers both. A needle
// with the hyphen in it ("well-known") is found where the line ends at the
// hyphen. A needle without a
// space is also found where the page sets its letters apart and the text
// has them as single letters ("w o r d"), each standing by itself with a
// space between that was put in for the gap. A needle with nothing but
// spaces in it finds nothing.
std::vector<TextHit> findText(const DisplayList& list, const PageText& text, std::u32string_view needle);

}  // namespace minipdf::pdf
