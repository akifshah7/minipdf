#pragma once

#include "pdf/lexer.h"
#include "pdf/object.h"

namespace minipdf::pdf {

// Builds objects from tokens. Used for file structure (objects, trailers);
// page content is read straight from the lexer instead.
class Parser {
public:
    explicit Parser(Lexer& lexer) : lexer_(lexer) {}

    const Token& peek(int ahead = 0);
    Token take();

    // Reads one object. Gives null at the end of input or for a token that is
    // not a value. Throws PdfError when arrays and dictionaries nest too deeply.
    Object parseObject() { return parseValue(0); }

private:
    Object parseValue(int depth);

    Lexer& lexer_;
    Token buffer_[3];
    int count_ = 0;
};

}  // namespace minipdf::pdf
