#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace minipdf {

// Flate decompression (RFC 1950 and 1951), which PDF calls FlateDecode.

struct InflateResult {
    // The data ran to its end marker. When false, `out` holds what was
    // unpacked before the problem and `error` says what the problem was.
    bool complete = false;
    // The checksum that follows the data is there and matches. Only
    // meaningful when `complete`.
    bool checksumPresent = false, checksumOk = false;
    size_t consumed = 0;  // bytes of input used
    std::string error;
};

// Unpacks zlib-wrapped deflate data, appending to `out`. Stops with an error
// once more than `maxOutput` bytes have come out, so that a few bytes of
// input cannot fill the memory. Never throws.
InflateResult inflateZlib(const uint8_t* data, size_t size, std::string& out, size_t maxOutput);

// The same for deflate data without the zlib header and checksum.
InflateResult inflateRaw(const uint8_t* data, size_t size, std::string& out, size_t maxOutput);

uint32_t adler32(const uint8_t* data, size_t size, uint32_t start = 1);

}  // namespace minipdf
