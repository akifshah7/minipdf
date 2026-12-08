#include "pdf/object.h"

#include <cmath>
#include <cstdio>

namespace minipdf::pdf {

namespace {
const std::string kEmptyString;
const Array kEmptyArray;
const Dict kEmptyDict;
const Object kNull;
}  // namespace

Object Object::boolean(bool v) { Object o; o.value_ = v; return o; }
Object Object::integer(int64_t v) { Object o; o.value_ = v; return o; }
Object Object::real(double v) { Object o; o.value_ = v; return o; }
Object Object::string(std::string v) { Object o; o.value_ = Str{std::move(v)}; return o; }
Object Object::name(std::string v) { Object o; o.value_ = Nm{std::move(v)}; return o; }
Object Object::array(Array v) { Object o; o.value_ = std::make_shared<const Array>(std::move(v)); return o; }
Object Object::dict(Dict v) { Object o; o.value_ = std::make_shared<const Dict>(std::move(v)); return o; }
Object Object::stream(Stream v) { Object o; o.value_ = std::make_shared<const Stream>(std::move(v)); return o; }
Object Object::ref(Ref v) { Object o; o.value_ = v; return o; }

bool Object::asBool(bool fallback) const {
    if (const bool* b = std::get_if<bool>(&value_)) return *b;
    return fallback;
}

int64_t Object::asInt(int64_t fallback) const {
    if (const int64_t* i = std::get_if<int64_t>(&value_)) return *i;
    if (const double* d = std::get_if<double>(&value_)) {
        if (std::isfinite(*d) && std::fabs(*d) < 9e18) return static_cast<int64_t>(*d);
    }
    return fallback;
}

double Object::asNumber(double fallback) const {
    if (const int64_t* i = std::get_if<int64_t>(&value_)) return static_cast<double>(*i);
    if (const double* d = std::get_if<double>(&value_)) return *d;
    return fallback;
}

const std::string& Object::asString() const {
    if (const Str* s = std::get_if<Str>(&value_)) return s->s;
    return kEmptyString;
}

const std::string& Object::asName() const {
    if (const Nm* n = std::get_if<Nm>(&value_)) return n->s;
    return kEmptyString;
}

const Array& Object::asArray() const {
    if (const auto* a = std::get_if<std::shared_ptr<const Array>>(&value_)) return **a;
    return kEmptyArray;
}

const Dict& Object::asDict() const {
    if (const auto* d = std::get_if<std::shared_ptr<const Dict>>(&value_)) return **d;
    if (const auto* s = std::get_if<std::shared_ptr<const Stream>>(&value_)) return (*s)->dict;
    return kEmptyDict;
}

const Stream* Object::asStream() const {
    if (const auto* s = std::get_if<std::shared_ptr<const Stream>>(&value_)) return s->get();
    return nullptr;
}

Ref Object::asRef() const {
    if (const Ref* r = std::get_if<Ref>(&value_)) return *r;
    return {};
}

std::string Object::repr(int depth) const {
    switch (type()) {
        case Type::Null: return "null";
        case Type::Bool: return asBool() ? "true" : "false";
        case Type::Int: return std::to_string(asInt());
        case Type::Real: return formatNumber(asNumber());
        case Type::String: {
            std::string out = "(";
            const std::string& s = asString();
            for (size_t i = 0; i < s.size() && i < 40; ++i) {
                unsigned char c = static_cast<unsigned char>(s[i]);
                if (c == '(' || c == ')' || c == '\\') {
                    out += '\\';
                    out += static_cast<char>(c);
                } else if (c < 32 || c > 126) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\%03o", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
            }
            if (s.size() > 40) out += "...";
            return out + ")";
        }
        case Type::Name: return "/" + asName();
        case Type::Array: {
            if (depth <= 0) return "[...]";
            std::string out = "[";
            for (const Object& o : asArray()) {
                if (out.size() > 1) out += ' ';
                out += o.repr(depth - 1);
            }
            return out + "]";
        }
        case Type::Dict:
        case Type::Stream: {
            std::string out;
            if (depth <= 0) {
                out = "<<...>>";
            } else {
                out = "<<";
                for (const auto& [key, value] : asDict().items()) {
                    out += " /" + key + " " + value.repr(depth - 1);
                }
                out += " >>";
            }
            if (const Stream* s = asStream()) out += " stream(" + std::to_string(s->length) + " bytes)";
            return out;
        }
        case Type::Ref: return std::to_string(asRef().num) + " " + std::to_string(asRef().gen) + " R";
    }
    return "?";
}

const Object& Dict::get(std::string_view key) const {
    for (const auto& item : items_) {
        if (item.first == key) return item.second;
    }
    return kNull;
}

bool Dict::has(std::string_view key) const {
    for (const auto& item : items_) {
        if (item.first == key) return true;
    }
    return false;
}

void Dict::set(std::string key, Object value) {
    for (auto& item : items_) {
        if (item.first == key) {
            item.second = std::move(value);
            return;
        }
    }
    items_.emplace_back(std::move(key), std::move(value));
}

std::string formatNumber(double v, int decimals) {
    if (!std::isfinite(v)) return "0";
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

}  // namespace minipdf::pdf
