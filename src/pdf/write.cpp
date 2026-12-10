#include "pdf/write.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "pdf/lexer.h"

namespace minipdf::pdf {

std::string realText(double v) {
    if (!std::isfinite(v) || v == 0) return "0.0";
    const int exponent = static_cast<int>(std::floor(std::log10(std::fabs(v))));
    char buf[700];
    std::snprintf(buf, sizeof buf, "%.*f", std::clamp(13 - exponent, 1, 340), v);
    std::string out = buf;
    while (out.back() == '0' && out[out.size() - 2] != '.') out.pop_back();
    return out == "-0.0" ? "0.0" : out;
}

std::string nameText(const std::string& name) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out = "/";
    for (char ch : name) {
        const uint8_t c = static_cast<uint8_t>(ch);
        if (c < 33 || c > 126 || c == '#' || isDelimiter(c)) {
            out += '#';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        } else {
            out += ch;
        }
    }
    return out;
}

std::string stringText(const std::string& s) {
    static const char kHex[] = "0123456789ABCDEF";
    bool plain = true;
    for (char ch : s) {
        const uint8_t c = static_cast<uint8_t>(ch);
        if (c < 32 || c > 126) plain = false;
    }
    std::string out;
    if (plain) {
        out = "(";
        for (char ch : s) {
            if (ch == '(' || ch == ')' || ch == '\\') out += '\\';
            out += ch;
        }
        return out + ")";
    }
    out = "<";
    for (char ch : s) {
        const uint8_t c = static_cast<uint8_t>(ch);
        out += kHex[c >> 4];
        out += kHex[c & 15];
    }
    return out + ">";
}

std::string valueText(const Object& o, const std::function<std::string(const Object&)>& reference) {
    switch (o.type()) {
        case Object::Type::Null: return "null";
        case Object::Type::Bool: return o.asBool() ? "true" : "false";
        case Object::Type::Int: return std::to_string(o.asInt());
        case Object::Type::Real: return realText(o.asNumber());
        case Object::Type::String: return stringText(o.asString());
        case Object::Type::Name: return nameText(o.asName());
        case Object::Type::Array: {
            std::string out = "[";
            for (const Object& item : o.asArray()) {
                if (out.size() > 1) out += ' ';
                out += valueText(item, reference);
            }
            return out + "]";
        }
        case Object::Type::Dict:
        case Object::Type::Stream: {
            std::string out = "<<";
            for (const auto& [key, value] : o.asDict().items()) out += " " + nameText(key) + " " + valueText(value, reference);
            return out + " >>";
        }
        case Object::Type::Ref: return reference(o);
    }
    return "null";
}

}  // namespace minipdf::pdf
