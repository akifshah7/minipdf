#include "pdf/repair.h"

#include <string_view>

#include "pdf/error.h"
#include "pdf/lexer.h"
#include "pdf/parser.h"

namespace minipdf::pdf {

namespace {

const int kMaxObjectNumber = (1 << 23) - 1;

bool isRegular(uint8_t c) { return !isSpace(c) && !isDelimiter(c); }
bool isDigit(uint8_t c) { return c >= '0' && c <= '9'; }

// How many times the word "endstream" is looked at for the end of one stream
// before the first is taken. A file of streams that never end properly would
// otherwise be read through once for each of them.
const int kMaxEndsTried = 64;

// True when what stands at `p`, after an "endstream", is what follows the end
// of a stream: "endobj", the header of the next object, the cross-reference
// data, or the end of the file.
bool objectEndsAt(const uint8_t* data, size_t size, size_t p) {
    const std::string_view all(reinterpret_cast<const char*>(data), size);
    while (p < size && isSpace(data[p])) ++p;
    if (p == size) return true;
    for (const std::string_view word : {"endobj", "xref", "trailer", "startxref"}) {
        if (all.substr(p, word.size()) == word && (p + word.size() == size || !isRegular(data[p + word.size()]))) {
            return true;
        }
    }
    for (int number = 0; number < 2; ++number) {
        const size_t digits = p;
        while (p < size && isDigit(data[p])) ++p;
        const size_t spaces = p;
        while (p < size && isSpace(data[p])) ++p;
        if (spaces == digits || p == spaces) return false;
    }
    return all.substr(p, 3) == "obj" && (p + 3 >= size || !isRegular(data[p + 3]));
}

// Given where the keyword "obj" starts, finds the "N G" before it. Returns
// false when the keyword is not the end of an object header.
bool headerBefore(const uint8_t* data, size_t size, size_t start, size_t keyword, FileScan::Found& out) {
    if (keyword + 3 < size && isRegular(data[keyword + 3])) return false;  // "object", "objs"
    size_t p = keyword;
    auto spaces = [&] {
        const size_t from = p;
        while (p > start && isSpace(data[p - 1])) --p;
        return from - p;
    };
    auto digits = [&] {
        const size_t from = p;
        while (p > start && isDigit(data[p - 1])) --p;
        return from - p;
    };
    if (spaces() == 0) return false;
    const size_t generation = digits();
    if (generation == 0 || generation > 5) return false;
    if (spaces() == 0) return false;
    const size_t number = digits();
    if (number == 0 || number > 8) return false;
    if (p > start && isRegular(data[p - 1])) return false;  // "x12 0 obj", "-1 0 obj", "1.5 0 obj"

    int value = 0;
    for (size_t i = 0; i < number; ++i) value = value * 10 + (data[p + i] - '0');
    // A file has no room for more objects than it has bytes, so a larger
    // number is damage, and not one to make room for.
    if (value <= 0 || value > kMaxObjectNumber || static_cast<size_t>(value) > size) return false;
    out.num = value;
    out.offset = p;
    return true;
}

bool isKeywordAt(const uint8_t* data, size_t size, size_t start, size_t at, size_t length) {
    if (at > start && isRegular(data[at - 1])) return false;
    return at + length >= size || !isRegular(data[at + length]);
}

}  // namespace

ObjectKind kindOf(const Object& object, bool isStream) {
    if (!object.isDict()) return ObjectKind::Other;
    const Dict& dict = object.asDict();
    const Object& type = dict.get("Type");
    if (isStream) {
        if (type.isName("ObjStm")) return ObjectKind::ObjectStream;
        if (type.isName("XRef")) return ObjectKind::XrefStream;
        return ObjectKind::Other;
    }
    if (type.isName("Catalog")) return ObjectKind::Catalog;
    if (type.isName("Page")) return ObjectKind::Page;
    // The dictionary of the standard security handler: the file is encrypted.
    if (dict.get("Filter").isName("Standard") && dict.has("O") && dict.has("U")) return ObjectKind::Encryption;
    // Document information has no /Type; it is known by what it holds.
    if (type.isNull() && (dict.has("Producer") || dict.has("Creator") || dict.has("CreationDate"))) {
        return ObjectKind::Info;
    }
    return ObjectKind::Other;
}

Dict trailerOf(const Dict& xrefStream) {
    Dict trailer;
    for (const auto& [key, value] : xrefStream.items()) {
        if (key != "Type" && key != "Length" && key != "Filter" && key != "DecodeParms" && key != "W" &&
            key != "Index") {
            trailer.set(key, value);
        }
    }
    return trailer;
}

bool objectIsAt(const uint8_t* data, size_t size, size_t offset, int num) {
    if (offset >= size) return false;
    Lexer lexer(data, size, offset);
    const Token number = lexer.next();
    const Token generation = lexer.next();
    const Token keyword = lexer.next();
    return number.type == Tok::Int && number.i == num && generation.type == Tok::Int && keyword.isKeyword("obj");
}

size_t findStreamEnd(const uint8_t* data, size_t size, size_t dataStart, const Object& length, bool* byLength,
                     bool* found) {
    const std::string_view all(reinterpret_cast<const char*>(data), size);
    if (byLength) *byLength = false;
    if (found) *found = true;
    if (dataStart > size) dataStart = size;
    if (length.isInt() && length.asInt() >= 0 && static_cast<uint64_t>(length.asInt()) <= size - dataStart) {
        const size_t end = dataStart + static_cast<size_t>(length.asInt());
        size_t p = end;
        while (p < size && isSpace(data[p])) ++p;
        if (all.substr(p, 9) == "endstream") {
            if (byLength) *byLength = true;
            return end;
        }
    }
    size_t at = all.find("endstream", dataStart);
    if (at == std::string_view::npos) {
        if (found) *found = false;
        return size;
    }
    // The word can stand in the data too, as in a page of text about PDF. The
    // end is where the object ends after it; failing that, the first.
    size_t next = at;
    for (int tried = 0; tried < kMaxEndsTried && next != std::string_view::npos; ++tried) {
        if (objectEndsAt(data, size, next + 9)) {
            at = next;
            break;
        }
        next = all.find("endstream", next + 9);
    }
    // The end of line before the keyword is not part of the data.
    if (at > dataStart && data[at - 1] == '\n') --at;
    if (at > dataStart && data[at - 1] == '\r') --at;
    return at;
}

FileScan scanFile(const uint8_t* data, size_t size, size_t start) {
    FileScan scan;
    const std::string_view all(reinterpret_cast<const char*>(data), size);
    const size_t none = std::string_view::npos;

    // Reading an object can run far through a damaged file (an unclosed
    // string reads to the end), so the reading has an allowance. Past it,
    // objects are still found, only not looked into.
    size_t allowance = 4 * size + (1u << 20);

    size_t pos = start;
    size_t nextObject = all.find("obj", pos), nextTrailer = all.find("trailer", pos);
    for (;;) {
        if (nextObject != none && nextObject < pos) nextObject = all.find("obj", pos);
        if (nextTrailer != none && nextTrailer < pos) nextTrailer = all.find("trailer", pos);
        if (nextObject == none && nextTrailer == none) break;

        if (nextTrailer < nextObject) {
            const size_t at = nextTrailer;
            pos = at + 7;
            if (allowance == 0 || !isKeywordAt(data, size, start, at, 7)) continue;
            Lexer lexer(data, size, pos);
            Parser parser(lexer);
            try {
                const Object dict = parser.parseObject();
                if (dict.isDict() && !dict.asDict().empty()) {
                    for (const auto& [key, value] : dict.asDict().items()) scan.trailer.set(key, value);
                    ++scan.trailers;
                }
            } catch (const PdfError&) {
            }
            const size_t read = lexer.pos() - pos;
            allowance -= read < allowance ? read : allowance;
            continue;
        }

        const size_t keyword = nextObject;
        pos = keyword + 3;
        FileScan::Found found;
        if (!headerBefore(data, size, start, keyword, found)) continue;
        scan.objects.push_back(found);

        if (allowance == 0) continue;
        Lexer lexer(data, size, pos);
        Parser parser(lexer);
        Object object;
        Token after;
        bool parsed = true;
        try {
            object = parser.parseObject();
            after = parser.peek(0);
        } catch (const PdfError&) {
            parsed = false;
        }
        const size_t read = lexer.pos() - pos;
        allowance -= read < allowance ? read : allowance;
        if (!parsed) continue;
        const ObjectKind kind = kindOf(object, after.isKeyword("stream"));
        scan.objects.back().kind = kind;
        scan.objects.back().cutOff = after.type == Tok::Eof;
        if (kind == ObjectKind::XrefStream) {
            const Dict trailer = trailerOf(object.asDict());
            for (const auto& [key, value] : trailer.items()) scan.trailer.set(key, value);
            ++scan.trailers;
        }
        // Carry on after the object when it is clear where it ends, and right
        // after its header when it is not.
        if (object.isDict() && after.isKeyword("stream")) {
            size_t dataStart = after.end;
            if (dataStart < size && data[dataStart] == '\r') ++dataStart;
            if (dataStart < size && data[dataStart] == '\n') ++dataStart;
            bool ended = true;
            pos = findStreamEnd(data, size, dataStart, object.asDict().get("Length"), nullptr, &ended);
            scan.objects.back().cutOff = !ended;
        } else if (after.isKeyword("endobj")) {
            pos = after.end;
        }
    }
    return scan;
}

}  // namespace minipdf::pdf
