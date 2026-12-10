#pragma once

#include "base/deflate.h"

// Flate compression for the test writer. It is the viewer's own compressor
// (src/base/deflate), under the names the writer and the tests know it by.
namespace pdfwriter {

using minipdf::deflate;
using minipdf::DeflateBlocks;

}  // namespace pdfwriter
