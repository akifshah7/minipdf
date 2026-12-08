#pragma once

#include <string>

#include "pdf/content.h"

namespace minipdf::pdf {

// The characters of one run as UTF-8, exactly as shown, with U+FFFD for
// characters the font does not name.
std::string runText(const TextRun& run);

// The text of a page as UTF-8, in the order the page draws it. Spaces and line
// breaks that the page makes by moving the text position are put back in.
std::string extractText(const DisplayList& list);

}  // namespace minipdf::pdf
