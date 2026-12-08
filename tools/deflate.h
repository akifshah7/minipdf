#pragma once

#include <string>

// Flate compression for the test writer, written here like the rest: the
// viewer's own decompression is tested against what this produces, and both
// against zlib where the tests can use it.
namespace pdfwriter {

// Which kind of block to write. Best picks, block by block, whichever of the
// three comes out smallest, as a real compressor does.
enum class DeflateBlocks { Best, Stored, Fixed, Dynamic };

// The data in zlib format (RFC 1950), which is what /FlateDecode holds.
std::string deflate(const std::string& data, DeflateBlocks blocks = DeflateBlocks::Best);

}  // namespace pdfwriter
