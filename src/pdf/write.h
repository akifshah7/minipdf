#pragma once

#include <functional>
#include <string>

#include "pdf/object.h"

namespace minipdf::pdf {

// Values in PDF syntax, for the files minipdf writes itself (pages taken
// out of a file, highlights added to one).

// A real number with 14 significant digits and no exponent, which PDF does
// not have. That is a digit or two less than the number holds: what is cut
// off is what reading the digits of the source file added to them.
std::string realText(double v);

// A name with its slash, the bytes a name cannot hold as they are written
// as #xx.
std::string nameText(const std::string& name);

// Text as a literal string; anything else in hexadecimal, so that no byte
// of it can be taken for an end of line or an escape.
std::string stringText(const std::string& s);

// Any value, with what `reference` gives for each reference in it. A
// stream is written as its dictionary.
std::string valueText(const Object& o, const std::function<std::string(const Object&)>& reference);

}  // namespace minipdf::pdf
