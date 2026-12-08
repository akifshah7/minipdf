#include "pdf/lexer.h"

namespace minipdf::pdf {

namespace {

int hexValue(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Reads a PDF number: an optional sign, digits, and an optional fraction.
bool parseNumber(std::string_view s, Token& t) {
    size_t i = 0;
    bool negative = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
        negative = s[i] == '-';
        ++i;
    }
    int64_t whole = 0;
    double value = 0;
    int digits = 0;
    bool fitsInt = true;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; ++i, ++digits) {
        if (digits < 18) whole = whole * 10 + (s[i] - '0');
        else fitsInt = false;
        value = value * 10 + (s[i] - '0');
    }
    bool real = false;
    if (i < s.size() && s[i] == '.') {
        real = true;
        ++i;
        double place = 0.1;
        for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; ++i, ++digits) {
            value += (s[i] - '0') * place;
            place *= 0.1;
        }
    }
    if (i != s.size() || digits == 0) return false;
    if (real || !fitsInt) {
        t.type = Tok::Real;
        t.r = negative ? -value : value;
    } else {
        t.type = Tok::Int;
        t.i = negative ? -whole : whole;
        t.r = static_cast<double>(t.i);
    }
    return true;
}

}  // namespace

void Lexer::skipSpace() {
    while (pos_ < size_) {
        uint8_t c = data_[pos_];
        if (isSpace(c)) {
            ++pos_;
        } else if (c == '%') {
            while (pos_ < size_ && data_[pos_] != '\n' && data_[pos_] != '\r') ++pos_;
        } else {
            break;
        }
    }
}

Token Lexer::next() {
    skipSpace();
    Token t;
    t.start = pos_;
    if (pos_ >= size_) {
        t.end = pos_;
        return t;
    }
    const char* base = reinterpret_cast<const char*>(data_);
    uint8_t c = data_[pos_];
    switch (c) {
        case '[':
            ++pos_;
            t.type = Tok::ArrayOpen;
            break;
        case ']':
            ++pos_;
            t.type = Tok::ArrayClose;
            break;
        case '(':
            lexString(t);
            break;
        case '<':
            if (pos_ + 1 < size_ && data_[pos_ + 1] == '<') {
                pos_ += 2;
                t.type = Tok::DictOpen;
            } else {
                lexHexString(t);
            }
            break;
        case '>':
            if (pos_ + 1 < size_ && data_[pos_ + 1] == '>') {
                pos_ += 2;
                t.type = Tok::DictClose;
            } else {
                t.type = Tok::Keyword;
                t.text = std::string_view(base + pos_, 1);
                ++pos_;
            }
            break;
        case '/':
            lexName(t);
            break;
        case ')': case '{': case '}':
            t.type = Tok::Keyword;
            t.text = std::string_view(base + pos_, 1);
            ++pos_;
            break;
        default:
            lexRegular(t);
            break;
    }
    t.end = pos_;
    return t;
}

void Lexer::lexString(Token& t) {
    const size_t begin = ++pos_;
    int depth = 1;
    while (pos_ < size_) {
        uint8_t c = data_[pos_];
        if (c == '\\') {
            t.escaped = true;
            pos_ += 2;
            continue;
        }
        if (c == '\r') t.escaped = true;
        if (c == '(') {
            ++depth;
        } else if (c == ')') {
            if (--depth == 0) break;
        }
        ++pos_;
    }
    if (pos_ > size_) pos_ = size_;
    t.type = Tok::String;
    t.text = std::string_view(reinterpret_cast<const char*>(data_) + begin, pos_ - begin);
    if (pos_ < size_) ++pos_;
}

void Lexer::lexHexString(Token& t) {
    const size_t begin = ++pos_;
    while (pos_ < size_ && data_[pos_] != '>') ++pos_;
    t.type = Tok::HexString;
    t.text = std::string_view(reinterpret_cast<const char*>(data_) + begin, pos_ - begin);
    if (pos_ < size_) ++pos_;
}

void Lexer::lexName(Token& t) {
    const size_t begin = ++pos_;
    while (pos_ < size_ && !isSpace(data_[pos_]) && !isDelimiter(data_[pos_])) {
        if (data_[pos_] == '#') t.escaped = true;
        ++pos_;
    }
    t.type = Tok::Name;
    t.text = std::string_view(reinterpret_cast<const char*>(data_) + begin, pos_ - begin);
}

void Lexer::lexRegular(Token& t) {
    const size_t begin = pos_;
    while (pos_ < size_ && !isSpace(data_[pos_]) && !isDelimiter(data_[pos_])) ++pos_;
    t.text = std::string_view(reinterpret_cast<const char*>(data_) + begin, pos_ - begin);
    uint8_t c = data_[begin];
    if ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.') {
        if (parseNumber(t.text, t)) return;
    }
    t.type = Tok::Keyword;
}

std::string_view Lexer::stringBytes(const Token& t, std::string& scratch) {
    const std::string_view s = t.text;
    if (t.type == Tok::HexString) {
        scratch.clear();
        int high = -1;
        for (char ch : s) {
            int v = hexValue(static_cast<uint8_t>(ch));
            if (v < 0) continue;
            if (high < 0) {
                high = v;
            } else {
                scratch += static_cast<char>(high * 16 + v);
                high = -1;
            }
        }
        if (high >= 0) scratch += static_cast<char>(high * 16);
        return scratch;
    }
    if (t.type != Tok::String) return {};
    if (!t.escaped) return s;

    scratch.clear();
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '\r') {  // a bare end of line inside a string reads as \n
            scratch += '\n';
            if (i + 1 < s.size() && s[i + 1] == '\n') ++i;
            continue;
        }
        if (c != '\\') {
            scratch += c;
            continue;
        }
        if (++i >= s.size()) break;
        c = s[i];
        switch (c) {
            case 'n': scratch += '\n'; break;
            case 'r': scratch += '\r'; break;
            case 't': scratch += '\t'; break;
            case 'b': scratch += '\b'; break;
            case 'f': scratch += '\f'; break;
            case '\r':  // backslash + end of line: the line is continued
                if (i + 1 < s.size() && s[i + 1] == '\n') ++i;
                break;
            case '\n':
                break;
            default:
                if (c >= '0' && c <= '7') {
                    int v = c - '0';
                    for (int k = 0; k < 2 && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '7'; ++k) {
                        v = v * 8 + (s[++i] - '0');
                    }
                    scratch += static_cast<char>(v & 0xFF);
                } else {
                    scratch += c;
                }
                break;
        }
    }
    return scratch;
}

std::string Lexer::nameOf(const Token& t) {
    if (!t.escaped) return std::string(t.text);
    std::string out;
    const std::string_view s = t.text;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '#' && i + 2 < s.size() && hexValue(static_cast<uint8_t>(s[i + 1])) >= 0 &&
            hexValue(static_cast<uint8_t>(s[i + 2])) >= 0) {
            out += static_cast<char>(hexValue(static_cast<uint8_t>(s[i + 1])) * 16 +
                                     hexValue(static_cast<uint8_t>(s[i + 2])));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

}  // namespace minipdf::pdf
