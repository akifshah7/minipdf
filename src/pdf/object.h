#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace minipdf::pdf {

struct Ref {
    int num = 0;
    int gen = 0;
};

class Object;
class Dict;
struct Stream;
using Array = std::vector<Object>;

// One PDF value. Arrays, dictionaries and streams are shared and immutable, so
// copying an Object is cheap. The accessors never fail: asking for the wrong
// type gives the fallback or an empty value, which keeps code that walks
// damaged files short.
class Object {
public:
    enum class Type { Null, Bool, Int, Real, String, Name, Array, Dict, Stream, Ref };

    Object() = default;
    static Object boolean(bool v);
    static Object integer(int64_t v);
    static Object real(double v);
    static Object string(std::string v);
    static Object name(std::string v);
    static Object array(Array v);
    static Object dict(Dict v);
    static Object stream(Stream v);
    static Object ref(Ref v);

    Type type() const { return static_cast<Type>(value_.index()); }
    bool isNull() const { return type() == Type::Null; }
    bool isInt() const { return type() == Type::Int; }
    bool isNumber() const { return type() == Type::Int || type() == Type::Real; }
    bool isString() const { return type() == Type::String; }
    bool isName() const { return type() == Type::Name; }
    bool isName(std::string_view n) const { return isName() && asName() == n; }
    bool isArray() const { return type() == Type::Array; }
    bool isDict() const { return type() == Type::Dict; }
    bool isStream() const { return type() == Type::Stream; }
    bool isRef() const { return type() == Type::Ref; }

    bool asBool(bool fallback = false) const;
    int64_t asInt(int64_t fallback = 0) const;  // a real is truncated
    double asNumber(double fallback = 0) const;
    const std::string& asString() const;
    const std::string& asName() const;
    const Array& asArray() const;
    const Dict& asDict() const;  // a stream gives its dictionary
    const Stream* asStream() const;
    Ref asRef() const;

    // PDF syntax for the value, shortened below `depth` levels of nesting.
    std::string repr(int depth = 2) const;

private:
    struct Str { std::string s; };
    struct Nm { std::string s; };
    // The alternatives are in the order of Type.
    std::variant<std::monostate, bool, int64_t, double, Str, Nm, std::shared_ptr<const Array>,
                 std::shared_ptr<const Dict>, std::shared_ptr<const Stream>, Ref>
        value_;
};

class Dict {
public:
    // Null when the key is absent.
    const Object& get(std::string_view key) const;
    bool has(std::string_view key) const;
    void set(std::string key, Object value);
    const std::vector<std::pair<std::string, Object>>& items() const { return items_; }
    bool empty() const { return items_.empty(); }

private:
    std::vector<std::pair<std::string, Object>> items_;
};

// A stream's data stays in the file buffer; this records where.
struct Stream {
    Dict dict;
    size_t offset = 0;
    size_t length = 0;
    bool cutOff = false;  // the file ends before the stream does
    // In an encrypted file: the RC4 key the data is encrypted with, which is
    // the object's own. Empty for data that is stored as it is.
    std::string key;
};

// Formats a number the way PDF writes it: no exponent, no trailing zeros.
std::string formatNumber(double v, int decimals = 4);

}  // namespace minipdf::pdf
