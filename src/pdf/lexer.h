#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace minipdf::pdf {

enum class Tok : uint8_t {
    Eof, Int, Real, String, HexString, Name, ArrayOpen, ArrayClose, DictOpen, DictClose, Keyword
};

// A token that points into the buffer being read; nothing is copied.
struct Token {
    Tok type = Tok::Eof;
    bool escaped = false;       // String or Name: `text` still holds escapes
    int64_t i = 0;              // Int
    double r = 0;               // Int and Real
    std::string_view text;      // String/HexString contents, Name without '/', Keyword
    size_t start = 0, end = 0;  // byte range of the token

    bool isNumber() const { return type == Tok::Int || type == Tok::Real; }
    bool isString() const { return type == Tok::String || type == Tok::HexString; }
    bool isKeyword(std::string_view k) const { return type == Tok::Keyword && text == k; }
};

inline bool isSpace(uint8_t c) {
    return c == 0 || c == 9 || c == 10 || c == 12 || c == 13 || c == 32;
}

inline bool isDelimiter(uint8_t c) {
    switch (c) {
        case '(': case ')': case '<': case '>': case '[': case ']':
        case '{': case '}': case '/': case '%':
            return true;
        default:
            return false;
    }
}

// Splits PDF syntax into tokens. The same lexer reads file structure and page
// content streams. It never fails: malformed input comes out as keywords or
// runs to the end of the buffer.
class Lexer {
public:
    Lexer(const uint8_t* data, size_t size, size_t pos = 0) : data_(data), size_(size), pos_(pos) {}
    explicit Lexer(std::string_view bytes)
        : Lexer(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()) {}

    Token next();

    size_t pos() const { return pos_; }
    void seek(size_t pos) { pos_ = pos < size_ ? pos : size_; }
    const uint8_t* data() const { return data_; }
    size_t size() const { return size_; }

    // The bytes a String or HexString token stands for. `scratch` is used only
    // when the token needs decoding.
    static std::string_view stringBytes(const Token& t, std::string& scratch);
    static std::string nameOf(const Token& t);

private:
    void skipSpace();
    void lexString(Token& t);
    void lexHexString(Token& t);
    void lexName(Token& t);
    void lexRegular(Token& t);

    const uint8_t* data_;
    size_t size_;
    size_t pos_;
};

}  // namespace minipdf::pdf
