#pragma once

#include <ostream>

#include "view/viewer.h"

namespace minipdf {

// What the script mode prints about a document: these show what the parser
// understood, in words.

// The file as a whole: version, objects, trailer, page sizes, warnings.
void printDocumentInfo(Viewer& viewer, std::ostream& out);

// One page: boxes, fonts, counts, and every text run with its position.
void printPageDump(Viewer& viewer, int pageIndex, std::ostream& out);

// One line for each glyph of the page, in drawing order: where its origin is
// (points from the bottom-left of the page), how far it advances along its
// baseline (its width and the character and word spacing after it), the
// height of its type, its font, its code and its text.
void printPageGlyphs(Viewer& viewer, int pageIndex, std::ostream& out);

// How long opening the file took, and how long reading and drawing one page takes.
void printTiming(Viewer& viewer, int pageIndex, std::ostream& out);

}  // namespace minipdf
