#include "pdf/parser.h"

#include <climits>

#include "pdf/error.h"

namespace minipdf::pdf {

namespace {

const int kMaxDepth = 100;

// A keyword that can only appear after the end of the object being read, so a
// container left open by a damaged file stops here instead of at end of file.
bool endsObject(const Token& t) {
    return t.type == Tok::Keyword && (t.text == "endobj" || t.text == "stream" || t.text == "endstream" ||
                                      t.text == "obj" || t.text == "xref" || t.text == "trailer");
}

}  // namespace

const Token& Parser::peek(int ahead) {
    while (count_ <= ahead) buffer_[count_++] = lexer_.next();
    return buffer_[ahead];
}

Token Parser::take() {
    peek(0);
    Token t = buffer_[0];
    for (int i = 1; i < count_; ++i) buffer_[i - 1] = buffer_[i];
    --count_;
    return t;
}

Object Parser::parseValue(int depth) {
    if (depth > kMaxDepth) throw PdfError("arrays and dictionaries are nested too deeply");
    Token t = take();
    switch (t.type) {
        case Tok::Int: {
            // "12 0 R" is a reference; it takes two tokens of lookahead to tell.
            if (t.i >= 0 && t.i <= INT_MAX && peek(0).type == Tok::Int && peek(0).i >= 0 &&
                peek(0).i <= 65535 && peek(1).isKeyword("R")) {
                Ref ref{static_cast<int>(t.i), static_cast<int>(peek(0).i)};
                take();
                take();
                return Object::ref(ref);
            }
            return Object::integer(t.i);
        }
        case Tok::Real:
            return Object::real(t.r);
        case Tok::String:
        case Tok::HexString: {
            std::string scratch;
            return Object::string(std::string(Lexer::stringBytes(t, scratch)));
        }
        case Tok::Name:
            return Object::name(Lexer::nameOf(t));
        case Tok::ArrayOpen: {
            Array items;
            for (;;) {
                const Token& p = peek(0);
                if (p.type == Tok::Eof || endsObject(p)) break;
                if (p.type == Tok::ArrayClose) {
                    take();
                    break;
                }
                items.push_back(parseValue(depth + 1));
            }
            return Object::array(std::move(items));
        }
        case Tok::DictOpen: {
            Dict dict;
            for (;;) {
                const Token& p = peek(0);
                if (p.type == Tok::Eof || endsObject(p)) break;
                Token key = take();
                if (key.type == Tok::DictClose) break;
                if (key.type != Tok::Name) continue;  // skip junk between entries
                const Token& v = peek(0);
                if (v.type == Tok::DictClose || v.type == Tok::Eof || endsObject(v)) continue;
                dict.set(Lexer::nameOf(key), parseValue(depth + 1));
            }
            return Object::dict(std::move(dict));
        }
        case Tok::Keyword:
            if (t.text == "true") return Object::boolean(true);
            if (t.text == "false") return Object::boolean(false);
            return {};
        default:
            return {};
    }
}

}  // namespace minipdf::pdf
