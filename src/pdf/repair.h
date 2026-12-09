#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "pdf/object.h"

namespace minipdf::pdf {

// What a file holds, found by reading it from start to end instead of
// trusting its cross-reference table. This is how a file is opened when the
// table is missing or wrong.
// What an object says it is, as far as repair cares.
enum class ObjectKind : uint8_t { Other, Catalog, Page, Info, ObjectStream, XrefStream, Encryption };

// Tells by an object's own entries. `isStream` is whether stream data follows it.
ObjectKind kindOf(const Object& object, bool isStream);

// A cross-reference stream's dictionary does a trailer's job next to entries
// of its own; this is the trailer's part of it.
Dict trailerOf(const Dict& xrefStream);

struct FileScan {
    struct Found {
        int num = 0;
        size_t offset = 0;  // where "N G obj" starts
        ObjectKind kind = ObjectKind::Other;
        // The file ends before the object does: inside it, or inside the
        // data of its stream.
        bool cutOff = false;
    };
    // Every object, in file order. A number that comes up again later in the
    // file is a newer version of the object. Objects packed inside object
    // streams are not here; the object streams are, for the caller to open.
    std::vector<Found> objects;
    // The trailer dictionaries, and what cross-reference streams hold in
    // their place, merged with later ones winning.
    Dict trailer;
    int trailers = 0;
};

// Reads the file from `start`. Never throws. Stream data is skipped, so
// "1 0 obj" inside a stream is not taken for an object.
FileScan scanFile(const uint8_t* data, size_t size, size_t start);

// True when "N G obj" for object `num` starts at `offset`.
bool objectIsAt(const uint8_t* data, size_t size, size_t offset, int num);

// Where the data of a stream ends, given where it starts: at /Length when it
// is a number in the dictionary and "endstream" follows, otherwise at the
// next "endstream" after which the object ends, or at the next one of all
// when none is. `found` says whether there was one.
size_t findStreamEnd(const uint8_t* data, size_t size, size_t dataStart, const Object& length, bool* byLength,
                     bool* found);

}  // namespace minipdf::pdf
