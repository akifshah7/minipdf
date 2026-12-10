#include "pdf/image.h"

#include <algorithm>
#include <atomic>
#include <cmath>

#include "base/rc4.h"
#include "pdf/document.h"
#include "pdf/error.h"

namespace minipdf::pdf {

namespace {

const int kMaxSide = 1 << 20;  // pixels along one side of an image

uint64_t nextId() {
    static std::atomic<uint64_t> last{0};
    return ++last;
}

// The value of an entry by its name or, in an inline image, the short form
// of it.
Object entry(Document& doc, const Dict& dict, const char* name, const char* shortName) {
    Object value = doc.get(dict, name);
    if (value.isNull() && shortName) value = doc.get(dict, shortName);
    return value;
}

// What a colour space is to an image: how many components a pixel has, when
// it is one of grey or of red, green and blue, and its name. A space with a
// profile or a white point (ICCBased, CalGray, CalRGB) is taken by the
// number of its components, as the plain space of that many.
struct Space {
    int components = 0;  // 0 for a space that is not drawn yet
    std::string name;
};

Space spaceOf(Document& doc, const Object& space, const Object& resources, int depth = 0) {
    Space out;
    if (space.isName()) {
        const std::string& name = space.asName();
        out.name = name;
        if (name == "DeviceGray" || name == "G" || name == "CalGray") {
            out.components = 1;
            if (name == "G") out.name = "DeviceGray";
        } else if (name == "DeviceRGB" || name == "RGB" || name == "CalRGB") {
            out.components = 3;
            if (name == "RGB") out.name = "DeviceRGB";
        } else if (name == "CMYK") {
            out.name = "DeviceCMYK";
        } else if (name == "I") {
            out.name = "Indexed";
        } else if (depth == 0 && name != "DeviceCMYK" && name != "Indexed" && name != "Pattern") {
            // A name of the page's own, for a space in its resources.
            const Object spaces = doc.get(resources.asDict(), "ColorSpace");
            const Object named = doc.get(spaces.asDict(), name);
            if (!named.isNull()) return spaceOf(doc, named, resources, depth + 1);
        }
        return out;
    }
    if (space.isArray() && !space.asArray().empty()) {
        const Array& parts = space.asArray();
        const Object family = doc.resolve(parts[0]);
        if (!family.isName()) return out;
        out.name = family.asName();
        if (parts.size() == 1) return spaceOf(doc, family, resources, depth + 1);
        if (out.name == "CalGray") {
            out.components = 1;
        } else if (out.name == "CalRGB") {
            out.components = 3;
        } else if (out.name == "ICCBased") {
            const int64_t n = doc.get(doc.resolve(parts[1]).asDict(), "N").asInt(0);
            if (n == 1 || n == 3) out.components = static_cast<int>(n);
            else out.name += " with " + std::to_string(n) + " components";
        }
    }
    return out;
}

// The filters that only pack images, by what they are known as.
std::string filterLabel(const std::string& name) {
    if (name == "DCTDecode" || name == "DCT") return "DCTDecode (JPEG)";
    if (name == "JPXDecode") return "JPXDecode (JPEG 2000)";
    if (name == "CCITTFaxDecode" || name == "CCF") return "CCITTFaxDecode (fax)";
    return name;
}

// Fills in what the entries of an image say. `inlined` allows the short
// names an inline image may use.
void readEntries(Document& doc, const Dict& dict, const Object& resources, bool inlined, Image& image) {
    image.id = nextId();
    image.inlined = inlined;
    image.masked = !doc.get(dict, "SMask").isNull() || !doc.get(dict, "Mask").isNull();
    for (const FilterStep& step : image.steps) image.filters.push_back(step.name);

    const int64_t width = entry(doc, dict, "Width", inlined ? "W" : nullptr).asInt(0);
    const int64_t height = entry(doc, dict, "Height", inlined ? "H" : nullptr).asInt(0);
    if (width >= 1 && width <= kMaxSide) image.width = static_cast<int>(width);
    if (height >= 1 && height <= kMaxSide) image.height = static_cast<int>(height);

    // In this order: what the image is before what is wrong with it.
    if (entry(doc, dict, "ImageMask", inlined ? "IM" : nullptr).asBool(false)) {
        image.notDrawn = "that are masks to paint a colour through";
        return;
    }
    for (const FilterStep& step : image.steps) {
        if (step.kind == FilterKind::Unknown) {
            image.notDrawn = "packed with " + filterLabel(step.name);
            return;
        }
    }
    const Object space = entry(doc, dict, "ColorSpace", inlined ? "CS" : nullptr);
    if (space.isNull()) {
        image.notDrawn = "that name no colour space";
        return;
    }
    const Space found = spaceOf(doc, space, resources);
    image.colorSpace = found.name;
    image.components = found.components;
    if (found.components == 0) {
        image.notDrawn = "in the colour space " + (found.name.empty() ? std::string("they name, which cannot be read") : found.name);
        return;
    }
    const int64_t bits = entry(doc, dict, "BitsPerComponent", inlined ? "BPC" : nullptr).asInt(0);
    if (bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16) {
        image.notDrawn = "with " + std::to_string(bits) + " bits to a component";
        return;
    }
    image.bits = static_cast<int>(bits);
    if (image.width == 0 || image.height == 0) {
        image.notDrawn = "whose size cannot be read (" + std::to_string(width) + " by " + std::to_string(height) + ")";
        return;
    }
    if (image.pixelBytes() > kMaxImageBytes) {
        image.notDrawn = "of more than " + std::to_string((kMaxImageBytes / static_cast<size_t>(image.components)) >> 20) + " million pixels";
        return;
    }

    // Each component from none of it to all of it, unless /Decode says
    // otherwise: numbers that are no numbers leave it at that.
    for (int c = 0; c < image.components; ++c) {
        image.decode.push_back(0);
        image.decode.push_back(1);
    }
    const Object decode = entry(doc, dict, "Decode", inlined ? "D" : nullptr);
    if (decode.isArray() && decode.asArray().size() >= image.decode.size()) {
        bool sound = true;
        std::vector<double> given;
        for (size_t i = 0; i < image.decode.size(); ++i) {
            const Object number = doc.resolve(decode.asArray()[i]);
            const double value = number.asNumber(0);
            sound = sound && number.isNumber() && std::isfinite(value);
            given.push_back(value);
        }
        if (sound) image.decode = given;
    }
}

}  // namespace

size_t imageDataBytes(int width, int height, int components, int bits) {
    if (width < 1 || height < 1 || components < 1 || bits < 1) return 0;
    const size_t row = (static_cast<size_t>(width) * static_cast<size_t>(components) * static_cast<size_t>(bits) + 7) / 8;
    return row * static_cast<size_t>(height);
}

std::shared_ptr<const Image> loadImage(Document& doc, const Object& stream) {
    auto image = std::make_shared<Image>();
    const Stream* data = stream.asStream();
    if (!data) {
        image->id = nextId();
        image->notDrawn = "that are missing from the file or cannot be read";
        return image;
    }
    try {
        image->steps = doc.filterSteps(stream);
        image->file = doc.file();
        image->offset = data->offset;
        image->length = data->length;
        image->key = data->key;
        readEntries(doc, data->dict, Object(), false, *image);
    } catch (const PdfError& problem) {
        image->notDrawn = std::string("that cannot be read (") + problem.what() + ")";
    }
    return image;
}

std::shared_ptr<const Image> loadInlineImage(Document& doc, const Dict& entries, const Object& resources, std::string data) {
    auto image = std::make_shared<Image>();
    try {
        Object filter = doc.get(entries, "Filter");
        if (filter.isNull()) filter = doc.get(entries, "F");
        Object params = doc.get(entries, "DecodeParms");
        if (params.isNull()) params = doc.get(entries, "DP");
        image->steps = doc.filterSteps(filter, params);
        image->inlineData = std::move(data);
        readEntries(doc, entries, resources, true, *image);
    } catch (const PdfError& problem) {
        image->notDrawn = std::string("that cannot be read (") + problem.what() + ")";
    }
    return image;
}

ImagePixels Image::pixels() const {
    ImagePixels out;
    out.width = width;
    out.height = height;
    out.components = components;
    if (!notDrawn.empty() || width < 1 || height < 1 || (components != 1 && components != 3)) {
        out.problem = notDrawn.empty() ? "it is no image that can be drawn" : "it is one of the images " + notDrawn;
        return out;
    }

    // The data as the file stores it, then with the lock of a locked file
    // taken off, then unpacked.
    std::string_view stored = inlineData;
    if (file) {
        const size_t from = std::min(offset, file->size());
        stored = std::string_view(reinterpret_cast<const char*>(file->data()) + from, std::min(length, file->size() - from));
    }
    std::string plain, storage;
    if (!key.empty()) {
        plain = rc4(key, stored);
        stored = plain;
    }
    std::string_view samples;
    try {
        samples = undoFilters(stored, steps, storage, out.problem);
    } catch (const PdfError& problem) {
        out.problem = problem.what();
        return out;
    }

    const size_t rowBytes = imageDataBytes(width, 1, components, bits);
    const size_t perRow = static_cast<size_t>(width) * static_cast<size_t>(components);
    out.rows = static_cast<int>(std::min<size_t>(static_cast<size_t>(height), samples.size() / rowBytes));
    if (out.rows < height && out.problem.empty()) {
        out.problem = "its data ends after " + std::to_string(out.rows) + " of its " + std::to_string(height) + " rows";
    }
    out.data.resize(static_cast<size_t>(out.rows) * perRow);

    // What each sample of each component stands for, as a byte. Samples of
    // 16 bits are taken by their first byte, which is as fine as the
    // picture is drawn.
    const int levels = bits == 16 ? 256 : 1 << bits;
    std::vector<uint8_t> table(static_cast<size_t>(levels) * static_cast<size_t>(components));
    bool asIs = bits == 8 || bits == 16;
    for (int c = 0; c < components; ++c) {
        const double low = decode.size() > static_cast<size_t>(2 * c + 1) ? decode[static_cast<size_t>(2 * c)] : 0;
        const double high = decode.size() > static_cast<size_t>(2 * c + 1) ? decode[static_cast<size_t>(2 * c + 1)] : 1;
        for (int s = 0; s < levels; ++s) {
            const double value = low + (high - low) * s / (levels - 1);
            const uint8_t byte = static_cast<uint8_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255));
            table[static_cast<size_t>(c) * static_cast<size_t>(levels) + static_cast<size_t>(s)] = byte;
            asIs = asIs && byte == s;
        }
    }

    const uint8_t* in = reinterpret_cast<const uint8_t*>(samples.data());
    for (int row = 0; row < out.rows; ++row) {
        const uint8_t* from = in + static_cast<size_t>(row) * rowBytes;
        uint8_t* to = out.data.data() + static_cast<size_t>(row) * perRow;
        if (bits == 8 && asIs) {
            std::copy(from, from + perRow, to);
        } else if (bits >= 8) {
            const size_t step = bits == 16 ? 2 : 1;
            for (size_t i = 0; i < perRow; ++i) {
                to[i] = table[(i % static_cast<size_t>(components)) * static_cast<size_t>(levels) + from[i * step]];
            }
        } else {
            // Samples of 1, 2 or 4 bits, the first in the high bits of a byte.
            for (size_t i = 0; i < perRow; ++i) {
                const size_t bit = i * static_cast<size_t>(bits);
                const int sample = (from[bit / 8] >> (8 - bits - static_cast<int>(bit % 8))) & (levels - 1);
                to[i] = table[(i % static_cast<size_t>(components)) * static_cast<size_t>(levels) + static_cast<size_t>(sample)];
            }
        }
    }
    return out;
}

}  // namespace minipdf::pdf
