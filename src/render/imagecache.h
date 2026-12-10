#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <utility>

#include "pdf/image.h"

namespace minipdf {

// The pixels of the images that were drawn last, so that drawing a page
// again, or the next tile of it, does not unpack its pictures again. What
// is kept is counted in bytes and the image used longest ago goes first.
// An image that would not fit by itself is unpacked each time it is drawn
// and never kept, and so are inline images, which are small.
class ImageCache {
public:
    static const size_t kMaxBytes = size_t(64) << 20;

    explicit ImageCache(size_t maxBytes = kMaxBytes) : maxBytes_(maxBytes) {}

    // The image's pixels: kept ones, or unpacked now.
    std::shared_ptr<const pdf::ImagePixels> get(const pdf::Image& image);
    void clear();

    size_t bytes() const { return bytes_; }
    size_t entries() const { return kept_.size(); }
    size_t maxBytes() const { return maxBytes_; }

private:
    size_t maxBytes_;
    size_t bytes_ = 0;
    // Most recently used first.
    std::list<std::pair<uint64_t, std::shared_ptr<const pdf::ImagePixels>>> kept_;
};

}  // namespace minipdf
