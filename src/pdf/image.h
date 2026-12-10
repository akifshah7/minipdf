#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "base/file.h"
#include "pdf/filters.h"
#include "pdf/object.h"

namespace minipdf::pdf {

class Document;

// The samples of an image made ready to draw: a byte for each component of
// each pixel, rows from the top down, with /Decode applied.
struct ImagePixels {
    int width = 0, height = 0;
    int components = 1;          // 1 for grey, 3 for red, green and blue
    // The rows the data had, `width * components` bytes each. They are
    // fewer than `height` when the data is damaged or cut short: the rows
    // after them cannot be drawn.
    int rows = 0;
    std::vector<uint8_t> data;
    std::string problem;         // what is wrong with the data, when something is
};

// An image of a file: what its dictionary says, and where its data lies.
// Nothing of the data is read until the image is drawn, and what is read
// then is not kept here (see render/imagecache.h), so a page with large
// pictures costs their memory only while they are in the window.
//
// An image keeps what it needs to unpack its data by itself: the file, the
// place of the data in it and the filters. It does not need its Document
// for it, and can be drawn after that is gone.
struct Image {
    int width = 0, height = 0;
    int bits = 8;                // per component: 1, 2, 4, 8 or 16
    int components = 1;          // 1 for grey, 3 for red, green and blue
    std::string colorSpace;      // as the file names it: DeviceRGB, ICCBased, ...
    // /Decode: for each component, what its smallest and its largest sample
    // stand for, between 0 (none of it) and 1.
    std::vector<double> decode;
    std::vector<std::string> filters;  // the names of the filters its data is packed with
    // Why it cannot be drawn yet: worded to follow "images ", as in "packed
    // with DCTDecode (JPEG)". Empty for one that can.
    std::string notDrawn;
    // It has a mask (/SMask or /Mask) that says where it lets the page show
    // through. Masks are not read yet, so it is drawn whole.
    bool masked = false;
    bool inlined = false;        // written into the page's content, between BI and EI
    // A number no two images read by the process share, for caches.
    uint64_t id = 0;

    // Where the data is: in the file, or for an inline image a copy of it.
    std::shared_ptr<const FileData> file;
    size_t offset = 0, length = 0;
    std::string key;             // of an encrypted file: what the data is encrypted with
    std::string inlineData;
    std::vector<FilterStep> steps;

    // Unpacks the data. Never throws: an image whose data cannot be read
    // comes back with no rows and the reason.
    ImagePixels pixels() const;
    // How many bytes its pixels take when they are all there.
    size_t pixelBytes() const { return static_cast<size_t>(width) * static_cast<size_t>(height) * static_cast<size_t>(components); }
};

// An image may have this many bytes of pixels: more is not drawn.
const size_t kMaxImageBytes = size_t(1) << 28;

// The image of an image XObject (a stream), or of the entries of an inline
// image with its data. `resources` is where an inline image's colour space
// is looked up when it is given by a name of the page's own. Never throws:
// what cannot be drawn says why in `notDrawn`.
std::shared_ptr<const Image> loadImage(Document& doc, const Object& stream);
std::shared_ptr<const Image> loadInlineImage(Document& doc, const Dict& entries, const Object& resources, std::string data);

// How many bytes of data an image of this size has when it is not packed:
// each row is filled up to a whole byte. 0 when the numbers make no image.
size_t imageDataBytes(int width, int height, int components, int bits);

}  // namespace minipdf::pdf
