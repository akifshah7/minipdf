#include "render/imagecache.h"

namespace minipdf {

std::shared_ptr<const pdf::ImagePixels> ImageCache::get(const pdf::Image& image) {
    for (auto it = kept_.begin(); it != kept_.end(); ++it) {
        if (it->first != image.id) continue;
        kept_.splice(kept_.begin(), kept_, it);
        return kept_.front().second;
    }
    auto pixels = std::make_shared<const pdf::ImagePixels>(image.pixels());
    const size_t size = pixels->data.size();
    if (image.inlined || size > maxBytes_) return pixels;
    while (!kept_.empty() && bytes_ + size > maxBytes_) {
        bytes_ -= kept_.back().second->data.size();
        kept_.pop_back();
    }
    kept_.emplace_front(image.id, pixels);
    bytes_ += size;
    return pixels;
}

void ImageCache::clear() {
    kept_.clear();
    bytes_ = 0;
}

}  // namespace minipdf
