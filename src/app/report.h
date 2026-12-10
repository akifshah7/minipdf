#pragma once

#include <ostream>
#include <string>

#include "pdf/search.h"
#include "pdf/text.h"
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

// What was read from the program a font of the page embeds: its tables, its
// code maps, and the glyph each code of the font draws. `name` is the font's
// name in the page's resources, as `dump` lists it ("F1" or "/F1"). False,
// with the reason, when the page has no such font or the font no program
// that could be read.
bool printFontProgram(Viewer& viewer, int pageIndex, const std::string& name, std::ostream& out, std::string* error);

// The outlines of the glyphs of that program, in the units of the font:
// all of them in the order the font has them, or only glyph number `glyph`
// (-1 for all). Each contour is one line of M (start), L (straight piece),
// Q (curve: control point and end) and Z (back to the start). False, with
// the reason, as above, and when the one glyph asked for cannot be read.
bool printOutlines(Viewer& viewer, int pageIndex, const std::string& name, int glyph, std::ostream& out,
                   std::string* error);

// Every place in the document where its text has `word`, whichever case its
// letters are in: one line for each with the page, where on it the hit
// starts (as `glyphs` gives the place of a glyph), how far it runs along its
// line, the height of its type, and the text as the page has it. Then how
// many there are, and what text could not be searched. False, with the
// reason, when a page cannot be shown and so was not searched; the hits on
// the other pages are printed all the same.
bool printHits(Viewer& viewer, const std::string& word, std::ostream& out, std::string* error);

// The heading of those lines and the line for one hit, without a line end:
// `list` and `text` are the page's, and the page is counted from 0.
std::string hitHeading();
std::string hitLine(int pageIndex, const pdf::DisplayList& list, const pdf::PageText& text, const pdf::TextHit& hit);

// How long opening the file took, and how long reading and drawing one page takes.
void printTiming(Viewer& viewer, int pageIndex, std::ostream& out);

}  // namespace minipdf
