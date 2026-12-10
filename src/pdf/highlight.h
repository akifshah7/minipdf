#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "pdf/document.h"
#include "pdf/search.h"
#include "pdf/text.h"

namespace minipdf::pdf {

// A stretch of a page's text marked as with a highlighter: one annotation
// of the page, which every PDF viewer draws and lists.
struct Highlight {
    // What is marked on one line, in page units: the corners at the start
    // and at the end of the line along its top, then the same two along its
    // foot, which is the order a PDF file gives them in. In vertical writing
    // the top is the right-hand side of the column.
    struct Quad {
        double x[4] = {}, y[4] = {};
    };
    int page = 0;             // counted from 0
    std::vector<Quad> quads;  // one for each line the text is on
};

// The highlight over a place where a page has some text: `list` and `text`
// are the page's and `hit` is one of findText's. On each line it lies over
// the glyphs of the hit, from a little under their baseline to the height
// of their tall letters, straight along the line whichever way that runs;
// where some of them are raised, lowered or larger it is as high as takes
// them all in. It has no quads when the hit has no glyphs with a place on
// the page.
Highlight highlightOf(int page, const DisplayList& list, const PageText& text, const TextHit& hit);

// True for two highlights over the same place of the same page.
bool sameHighlight(const Highlight& a, const Highlight& b);

// True when the file already has a highlight over that place.
bool hasHighlight(Document& doc, const Highlight& highlight);

// What is put after the bytes of a file to add something to it.
struct Update {
    std::string bytes;
    int objects = 0;  // how many objects it holds
};

// The highlights as an update of the file: the bytes that, written after
// the file's own, give a file with the highlights in it. Nothing of the
// file is changed or left out, so everything it has stays as it is; the
// update holds each highlight with the picture of it that a viewer draws,
// the pages they are on with the highlights added to their lists, and a
// cross-reference section of the kind the file has. A locked file stays
// locked. `date` is when the highlights were made, as PDF writes a date
// ("D:20261210093000Z"). No highlights give no bytes.
//
// Throws PdfError when the file cannot take an update: its cross-reference
// data had to be rebuilt or corrected to read it, it is locked against
// notes being added, or one of the pages has no object of its own to add
// to.
Update highlightUpdate(Document& doc, const std::vector<Highlight>& highlights, std::string_view date);

}  // namespace minipdf::pdf
