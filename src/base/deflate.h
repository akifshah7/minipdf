#pragma once

#include <string>

namespace minipdf {

// Flate compression (RFC 1950 and 1951), written here like the rest. The
// viewer packs the pictures it saves with it, and the test writer the files
// it makes; the viewer's own decompression is tested against what this
// produces, and both against zlib where the tests can use it.

// Which kind of block to write. Best picks, block by block, whichever of the
// three comes out smallest, as a real compressor does.
enum class DeflateBlocks { Best, Stored, Fixed, Dynamic };

// The data in zlib format (RFC 1950), which is what /FlateDecode and PNG hold.
std::string deflate(const std::string& data, DeflateBlocks blocks = DeflateBlocks::Best);

}  // namespace minipdf
