#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "app/script.h"
#include "check.h"
#include "helpers.h"
#include "pdf/error.h"
#include "pdf/text.h"
#include "render/glyphcache.h"
#include "render/imagecache.h"
#include "render/renderer.h"

using namespace minipdf;
using namespace minipdf::pdf;
using pdfwriter::Filter;
using pdfwriter::Picture;

namespace {

// A picture of grey samples, or of red, green and blue ones, given as
// numbers from 0 to 255.
Picture greyPicture(int width, int height, const std::vector<int>& values, int bits = 8) {
    Picture picture;
    picture.width = width;
    picture.height = height;
    picture.colorSpace = "/DeviceGray";
    picture.bits = bits;
    picture.samples = pdfwriter::packSamples(values, width, 1, bits);
    return picture;
}

Picture rgbPicture(int width, int height, const std::vector<int>& values, int bits = 8) {
    Picture picture;
    picture.width = width;
    picture.height = height;
    picture.bits = bits;
    picture.samples = pdfwriter::packSamples(values, width, 3, bits);
    return picture;
}

// The colours of a picture with something to tell every pixel by.
std::vector<int> blend(int width, int height) {
    std::vector<int> rgb;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            rgb.push_back(20 + 200 * x / std::max(1, width - 1));
            rgb.push_back(30 + 180 * y / std::max(1, height - 1));
            rgb.push_back((x * 37 + y * 91) % 256);
        }
    }
    return rgb;
}

// A file of one page, `size` points each way, which `build` fills.
template <typename Build>
std::string pageOf(double size, Build&& build, pdfwriter::Writer* settings = nullptr) {
    pdfwriter::Writer own;
    pdfwriter::Writer& writer = settings ? *settings : own;
    pdfwriter::Page& page = writer.addPage(size, size);
    build(writer, page);
    return writer.build();
}

// The first page of a file, read. The document is gone when this returns,
// which an image has to get over: it keeps the file it reads from.
PageContent read(const std::string& bytes) {
    auto doc = Document::fromBytes(bytes);
    return interpretPage(*doc, 0);
}

// The first page drawn at `scale` pixels to the point.
Pixmap draw(const std::string& bytes, double scale = 1) {
    auto doc = Document::fromBytes(bytes);
    PageContent c = interpretPage(*doc, 0);
    CHECK(c.error.empty());
    int w, h;
    const Matrix m = pageToDevice(doc->page(0), scale, &w, &h);
    Pixmap out(w, h, 0xFFFFFFFF);
    GlyphCache cache;
    drawDisplayList(c.list, m, out, cache);
    return out;
}

uint32_t rgbAt(const Pixmap& p, int x, int y) { return p.at(x, y) & 0xFFFFFF; }

// The pixels of the page's only image.
ImagePixels onlyImage(const std::string& bytes) {
    const PageContent c = read(bytes);
    CHECK(c.error.empty());
    CHECK_EQ(c.list.images.size(), size_t(1));
    if (c.list.images.size() != 1) return {};
    return c.list.images[0].image->pixels();
}

std::vector<int> values(const ImagePixels& pixels) { return std::vector<int>(pixels.data.begin(), pixels.data.end()); }

// The object of the page's image with this resource name.
int imageObject(const std::string& bytes, const std::string& name) {
    auto doc = Document::fromBytes(bytes);
    const Object xobjects = doc->get(doc->page(0).resources.asDict(), "XObject");
    return xobjects.asDict().get(name).asRef().num;
}

struct ScriptResult {
    bool ok;
    std::string out, error;
};

ScriptResult scriptOn(const std::string& name, const std::string& bytes, const std::string& commands) {
    const std::string path = tempPath(name);
    std::ofstream(path, std::ios::binary) << bytes;
    Session session;
    session.useWindow = false;
    std::ostringstream out;
    ScriptResult result;
    result.ok = runScript(session, "open " + path + "; " + commands, out, &result.error);
    result.out = out.str();
    std::remove(path.c_str());
    return result;
}

// A small repeatable random number generator, so a failure can be rerun.
struct Random {
    uint64_t state;
    uint32_t next() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(state >> 33);
    }
    size_t below(size_t n) { return n ? next() % n : 0; }
};

}  // namespace

TEST(image_samples_of_every_size_become_bytes) {
    // Five pixels to a row, so that rows of 1, 2 and 4 bits end inside a byte.
    const std::vector<int> grey = {0, 255, 85, 170, 255, 255, 0, 170, 85, 0};
    const std::vector<int> want[] = {{0, 255, 0, 255, 255, 255, 0, 255, 0, 0},   // 1 bit: black or white
                                     grey,                                       // 2 bits: four levels, which these are
                                     grey, grey, grey};
    const int bits[] = {1, 2, 4, 8, 16};
    for (int i = 0; i < 5; ++i) {
        const ImagePixels pixels = onlyImage(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
            p.image(w.addImage(greyPicture(5, 2, grey, bits[i])), 0, 0, 20, 20);
        }));
        CHECK_EQ(pixels.width, 5);
        CHECK_EQ(pixels.height, 2);
        CHECK_EQ(pixels.rows, 2);
        CHECK_EQ(pixels.components, 1);
        CHECK_EQ(pixels.problem, std::string());
        CHECK(values(pixels) == want[i]);
    }

    // Levels between: 4 bits have sixteen, 17 apart; of 16 bits the first byte counts.
    Picture fine = greyPicture(4, 1, {0, 0, 0, 0}, 4);
    fine.samples = std::string("\x01\x7F", 2);
    CHECK(values(onlyImage(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) { p.image(w.addImage(fine), 0, 0, 20, 20); }))) ==
          (std::vector<int>{0, 17, 119, 255}));
    Picture wide = greyPicture(2, 1, {0, 0}, 16);
    wide.samples = std::string("\x12\x34\xFE\x01", 4);
    CHECK(values(onlyImage(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) { p.image(w.addImage(wide), 0, 0, 20, 20); }))) ==
          (std::vector<int>{0x12, 0xFE}));

    // Red, green and blue, three samples to a pixel.
    const std::vector<int> colours = {255, 0, 0, 0, 255, 0, 0, 0, 255, 17, 34, 51};
    for (int depth : {4, 8, 16}) {
        const ImagePixels pixels = onlyImage(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
            p.image(w.addImage(rgbPicture(2, 2, colours, depth)), 0, 0, 20, 20);
        }));
        CHECK_EQ(pixels.components, 3);
        CHECK(values(pixels) == colours);
    }
}

TEST(image_decode_arrays_say_what_the_samples_stand_for) {
    auto with = [](Picture picture, const std::string& entries) {
        picture.entries = entries;
        return values(onlyImage(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) { p.image(w.addImage(picture), 0, 0, 20, 20); })));
    };
    const Picture grey = greyPicture(4, 1, {0, 85, 170, 255});
    CHECK(with(grey, "/Decode [0 1]") == (std::vector<int>{0, 85, 170, 255}));
    CHECK(with(grey, "/Decode [1 0]") == (std::vector<int>{255, 170, 85, 0}));
    CHECK(with(grey, "/Decode [0.2 0.6]") == (std::vector<int>{51, 85, 119, 153}));
    // Beyond none and all of a colour there is nothing.
    CHECK(with(grey, "/Decode [-1 2]") == (std::vector<int>{0, 0, 255, 255}));
    // A bitmap the other way round, as scans often are.
    CHECK(with(greyPicture(3, 1, {0, 255, 0}, 1), "/Decode [1 0]") == (std::vector<int>{255, 0, 255}));
    // Each colour by itself: here the green is turned round.
    CHECK(with(rgbPicture(2, 1, {10, 20, 30, 250, 240, 230}), "/Decode [0 1 1 0 0 1]") == (std::vector<int>{10, 235, 30, 250, 15, 230}));
    // An array that is none is not used.
    CHECK(with(grey, "/Decode [1]") == (std::vector<int>{0, 85, 170, 255}));
    CHECK(with(grey, "/Decode [/a /b]") == (std::vector<int>{0, 85, 170, 255}));
}

TEST(images_are_drawn_where_their_matrix_puts_them) {
    // Red and green in the first row, blue and yellow in the second.
    const std::vector<int> four = {255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 0};
    const uint32_t red = 0xFF0000, green = 0x00FF00, blue = 0x0000FF, yellow = 0xFFFF00, paper = 0xFFFFFF;
    auto page = [&](const std::string& matrix) {
        return draw(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
            p.raw("q " + matrix + " cm /" + w.addImage(rgbPicture(2, 2, four)) + " Do Q");
        }));
    };
    // The corners of the four quarters of the box from (4, 6) to (12, 14),
    // which in the picture is 6 to 14 from the top: left to right, top down.
    auto quarters = [&](const Pixmap& p, uint32_t topLeft, uint32_t topRight, uint32_t bottomLeft, uint32_t bottomRight) {
        const uint32_t want[2][2] = {{topLeft, topRight}, {bottomLeft, bottomRight}};
        for (int qy = 0; qy < 2; ++qy) {
            for (int qx = 0; qx < 2; ++qx) {
                for (int dy : {0, 3}) {
                    for (int dx : {0, 3}) CHECK_EQ(rgbAt(p, 4 + 4 * qx + dx, 6 + 4 * qy + dy), want[qy][qx]);
                }
            }
        }
        // And nothing around it.
        for (int i = 3; i <= 12; ++i) {
            CHECK_EQ(rgbAt(p, i, 5), paper);
            CHECK_EQ(rgbAt(p, i, 14), paper);
            CHECK_EQ(rgbAt(p, 3, i + 2), paper);
            CHECK_EQ(rgbAt(p, 12, i + 2), paper);
        }
    };
    // Upright: the first row of the image is at the top.
    quarters(page("8 0 0 8 4 6"), red, green, blue, yellow);
    // A quarter turn against the clock: its top is on the left.
    quarters(page("0 8 -8 0 12 6"), green, yellow, red, blue);
    // Half a turn.
    quarters(page("-8 0 0 -8 12 14"), yellow, blue, green, red);
    // Mirrored, left to right, and upside down.
    quarters(page("-8 0 0 8 12 6"), green, red, yellow, blue);
    quarters(page("8 0 0 -8 4 14"), blue, yellow, red, green);
    // Through a matrix set before it.
    quarters(page("2 0 0 2 0 0 cm 4 0 0 4 2 3"), red, green, blue, yellow);

    // A page that is turned turns its pictures with it.
    const Pixmap turned = draw(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
        p.rotate(90);
        p.image(w.addImage(rgbPicture(2, 2, four)), 4, 6, 8, 8);
    }));
    // A quarter turn with the clock: the box is now 6 to 14 across and 4 to 12 down.
    CHECK_EQ(rgbAt(turned, 6, 4), blue);
    CHECK_EQ(rgbAt(turned, 13, 4), red);
    CHECK_EQ(rgbAt(turned, 6, 11), yellow);
    CHECK_EQ(rgbAt(turned, 13, 11), green);

    // What the page keeps: the image and the matrix of the moment.
    const PageContent c = read(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
        p.raw("q 2 0 0 2 1 1 cm 4 0 0 3 2 3 cm /" + w.addImage(rgbPicture(2, 2, four)) + " Do Q");
    }));
    CHECK_EQ(c.list.images.size(), size_t(1));
    CHECK_EQ(c.list.order.size(), size_t(1));
    CHECK_EQ(c.list.order[0].kind, DisplayList::Item::Image);
    const Matrix m = c.list.images[0].matrix;
    CHECK_NEAR(m.a, 8, 1e-9);
    CHECK_NEAR(m.d, 6, 1e-9);
    CHECK_NEAR(m.e, 5, 1e-9);
    CHECK_NEAR(m.f, 7, 1e-9);
    CHECK_EQ(c.list.images[0].image->width, 2);
    CHECK_EQ(c.list.images[0].image->colorSpace, std::string("DeviceRGB"));
    CHECK(c.notDrawn.empty());
    CHECK(c.warnings.empty());
}

TEST(images_shown_larger_keep_their_pixels_and_smaller_are_their_mean) {
    auto grey = [&](int width, int height, const std::vector<int>& samples, const std::string& matrix, double size = 12) {
        return draw(pageOf(size, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
            p.raw("q " + matrix + " cm /" + w.addImage(greyPicture(width, height, samples)) + " Do Q");
        }));
    };
    // Two pixels in ten: five black, five white, and no grey between.
    Pixmap p = grey(2, 1, {0, 255}, "10 0 0 4 1 1");
    for (int x = 1; x < 11; ++x) CHECK_EQ(rgbAt(p, x, 8), x < 6 ? 0x000000u : 0xFFFFFFu);

    // Four by four pixels of black and white in two by two: each is half of each.
    p = grey(4, 4, {0, 255, 0, 255, 255, 0, 255, 0, 0, 255, 0, 255, 255, 0, 255, 0}, "2 0 0 2 1 1");
    for (int y = 9; y < 11; ++y) {
        for (int x = 1; x < 3; ++x) {
            const int level = static_cast<int>(rgbAt(p, x, y) & 0xFF);
            CHECK(level == 127 || level == 128);
            CHECK_EQ(rgbAt(p, x, y), static_cast<uint32_t>(level * 0x010101));
        }
    }
    // Three pixels in two: each has one whole and half of the white one in the middle.
    p = grey(3, 1, {0, 255, 0}, "2 0 0 1 1 1");
    CHECK_EQ(rgbAt(p, 1, 10), 0x555555u);
    CHECK_EQ(rgbAt(p, 2, 10), 0x555555u);
    CHECK_EQ(rgbAt(p, 3, 10), 0xFFFFFFu);
    // The same turned a quarter, which goes the general way.
    p = grey(3, 1, {0, 255, 0}, "0 2 -1 0 2 1");
    CHECK_EQ(rgbAt(p, 1, 9), 0x555555u);
    CHECK_EQ(rgbAt(p, 1, 10), 0x555555u);
    CHECK_EQ(rgbAt(p, 1, 8), 0xFFFFFFu);
    // Smaller across and larger down: the mean across, the rows as they are.
    p = grey(4, 2, {0, 255, 0, 255, 255, 255, 255, 255}, "2 0 0 6 1 1");
    for (int y = 5; y < 8; ++y) CHECK((rgbAt(p, 1, y) & 0xFF) == 127 || (rgbAt(p, 1, y) & 0xFF) == 128);
    for (int y = 8; y < 11; ++y) CHECK_EQ(rgbAt(p, 1, y), 0xFFFFFFu);

    // A picture of one colour is that colour at any size, to the edge, and
    // covers as many pixels as its area on the page has: 9 to the square
    // point here.
    const struct {
        const char* matrix;
        double area;   // in square points
    } placed[] = {{"7.3 0 0 5.1 2.2 3.4", 7.3 * 5.1}, {"3 1 -1 3 5 2", 10}, {"0.4 0 0 0.4 3 3", 0.16}, {"0.9 0 0 4 6 2", 3.6}};
    for (const auto& k : placed) {
        p = draw(pageOf(12, [&](pdfwriter::Writer& w, pdfwriter::Page& page) {
            page.raw(std::string("q ") + k.matrix + " cm /" + w.addImage(rgbPicture(9, 7, std::vector<int>(9 * 7 * 3, 100))) + " Do Q");
        }), 3);
        long painted = 0;
        for (uint32_t v : p.px) {
            if ((v & 0xFFFFFF) == 0xFFFFFF) continue;
            ++painted;
            if ((v & 0xFFFFFF) != 0x646464) {
                testing::fail(__FILE__, __LINE__, std::string("a pixel of another colour with ") + k.matrix);
                break;
            }
        }
        // (A pixel is painted when its middle is in the picture, so along
        // the outline it is one more or one less.)
        CHECK_NEAR(static_cast<double>(painted), 9 * k.area, 0.08 * 9 * k.area + 8);
    }
}

TEST(a_picture_in_strips_is_the_picture_whole) {
    const int width = 12, height = 10, strips = 5;
    const std::vector<int> whole = blend(width, height);
    auto page = [&](bool cut, double boxW, double boxH, double scale) {
        return draw(pageOf(40, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
            // On a red ground, which must not show through anywhere.
            p.raw("1 0 0 rg 3.3 4.7 " + pdfwriter::num(boxW) + " " + pdfwriter::num(boxH) + " re f");
            if (!cut) {
                p.image(w.addImage(rgbPicture(width, height, whole)), 3.3, 4.7, boxW, boxH);
                return;
            }
            const int rows = height / strips;
            for (int s = 0; s < strips; ++s) {
                const std::vector<int> part(whole.begin() + s * rows * width * 3, whole.begin() + (s + 1) * rows * width * 3);
                p.image(w.addImage(rgbPicture(width, rows, part)), 3.3, 4.7 + boxH - boxH * (s + 1) / strips, boxW, boxH / strips);
            }
        }), scale);
    };
    // Shown larger, every pixel is the one the whole picture has there.
    for (double scale : {1.0, 100 / 72.0, 2.37}) {
        const Pixmap one = page(false, 30, 25, scale), cut = page(true, 30, 25, scale);
        CHECK(one.px == cut.px);
    }
    // Shown smaller, a pixel where two strips meet is the mean of what one
    // of them has under it: not the same number, but never the ground.
    for (double scale : {0.21, 0.3, 0.37}) {
        const Pixmap cut = page(true, 30, 25, scale), one = page(false, 30, 25, scale);
        long red = 0;
        for (uint32_t v : cut.px) red += (v & 0xFFFFFF) == 0xFF0000;
        CHECK_EQ(red, 0L);
        // What was painted is what the whole picture paints.
        for (size_t i = 0; i < cut.px.size(); ++i) CHECK_EQ((cut.px[i] & 0xFFFFFF) == 0xFFFFFF, (one.px[i] & 0xFFFFFF) == 0xFFFFFF);
    }
}

TEST(images_are_clipped_by_text_and_lie_in_the_paint_order) {
    // A black picture through the letters of a word is the word in black.
    const std::vector<int> black(4 * 4 * 3, 0);
    const Pixmap clipped = draw(pageOf(40, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
        const std::string font = p.font("Helvetica-Bold", 20).fontName();
        p.raw("q BT /" + font + " 20 Tf 7 Tr 3 10 Td (Mo) Tj ET 40 0 0 40 0 0 cm /" + w.addImage(rgbPicture(4, 4, black)) + " Do Q");
    }), 2);
    const Pixmap written = draw(pageOf(40, [&](pdfwriter::Writer&, pdfwriter::Page& p) {
        const std::string font = p.font("Helvetica-Bold", 20).fontName();
        p.raw("BT /" + font + " 20 Tf 3 10 Td (Mo) Tj ET");
    }), 2);
    long inked = 0;
    for (size_t i = 0; i < clipped.px.size(); ++i) {
        const int a = static_cast<int>(clipped.px[i] & 0xFF), b = static_cast<int>(written.px[i] & 0xFF);
        if (std::abs(a - b) > 1) {
            testing::fail(__FILE__, __LINE__, "the clipped picture is not the text at pixel " + std::to_string(i));
            break;
        }
        inked += b < 128;
    }
    CHECK(inked > 300);

    // Painted in the order the page has them: text under a picture is
    // covered, a shape after it covers the picture.
    const Pixmap p = draw(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& page) {
        page.raw("0 0 1 rg 0 0 20 20 re f");
        page.image(w.addImage(rgbPicture(1, 1, {255, 255, 0})), 5, 5, 10, 10);
        page.raw("1 0 0 rg 8 8 4 4 re f");
    }));
    CHECK_EQ(rgbAt(p, 2, 2), 0x0000FFu);
    CHECK_EQ(rgbAt(p, 6, 6), 0xFFFF00u);
    CHECK_EQ(rgbAt(p, 10, 10), 0xFF0000u);
    const PageContent c = read(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& page) {
        page.raw("0 0 1 rg 0 0 20 20 re f");
        page.image(w.addImage(rgbPicture(1, 1, {255, 255, 0})), 5, 5, 10, 10);
        page.raw("1 0 0 rg 8 8 4 4 re f");
    }));
    CHECK_EQ(c.list.order.size(), size_t(3));
    CHECK_EQ(c.list.order[1].kind, DisplayList::Item::Image);
}

TEST(images_packed_and_locked_every_way_have_the_same_pixels) {
    const int width = 23, height = 17;
    const std::vector<int> colours = blend(width, height);
    Filter png(Filter::Kind::Flate), tiff(Filter::Kind::Lzw), up(Filter::Kind::Flate);
    png.predictor = 15;
    tiff.predictor = 2;
    up.predictor = 12;
    for (Filter* f : {&png, &tiff, &up}) {
        f->colors = 3;
        f->columns = width;
    }
    const std::vector<std::vector<Filter>> ways = {{},
                                                   {Filter::Kind::Flate},
                                                   {png},
                                                   {up},
                                                   {Filter::Kind::Lzw},
                                                   {tiff},
                                                   {Filter::Kind::RunLength},
                                                   {Filter::Kind::AsciiHex},
                                                   {Filter::Kind::Ascii85, Filter::Kind::Flate},
                                                   {Filter::Kind::AsciiHex, Filter::Kind::RunLength, png}};
    // 0 an open file; 1 its content compressed, and the images with it; 2
    // and 3 locked both ways; 4 with its objects packed as well.
    for (int file = 0; file < 5; ++file) {
        for (const std::vector<Filter>& filters : ways) {
            pdfwriter::Writer writer;
            writer.flate = file == 1 || file == 4;
            writer.layout.objectStreams = file == 4;
            if (file == 2 || file == 3) {
                writer.layout.lock.revision = file;
                writer.layout.lock.keyBits = file == 2 ? 40 : 128;
            }
            const std::string bytes = pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
                Picture picture = rgbPicture(width, height, colours);
                picture.filters = filters;
                p.image(w.addImage(picture), 0, 0, 20, 20);
            }, &writer);
            const PageContent c = read(bytes);
            CHECK_EQ(c.list.images.size(), size_t(1));
            if (c.list.images.size() != 1) continue;
            const Image& image = *c.list.images[0].image;
            const size_t named = filters.empty() ? (writer.flate ? 1 : 0) : filters.size();
            CHECK_EQ(image.filters.size(), named);
            const ImagePixels pixels = image.pixels();
            CHECK_EQ(pixels.problem, std::string());
            CHECK_EQ(pixels.rows, height);
            if (values(pixels) != colours) {
                testing::fail(__FILE__, __LINE__, "other pixels in file " + std::to_string(file) + " with " + std::to_string(filters.size()) + " filters");
            }
        }
    }
}

TEST(a_locked_stream_with_an_empty_list_of_filters_is_read) {
    // /Filter [] is no filter. The data still has the lock to take off, and
    // what is handed out has to be there afterwards.
    pdfwriter::Writer writer;
    writer.layout.lock.revision = 3;
    writer.layout.lock.keyBits = 128;
    const std::vector<int> colours = blend(7, 5);
    const std::string bytes = pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
        Picture picture = rgbPicture(7, 5, colours);
        picture.entries = "/Filter []";
        p.image(w.addImage(picture), 0, 0, 20, 20);
    }, &writer);
    auto doc = Document::fromBytes(bytes);
    CHECK(!doc->encryption().empty());
    const Object image = doc->get(doc->get(doc->page(0).resources.asDict(), "XObject").asDict(), "Im1");
    CHECK(image.isStream());
    std::string storage;
    const std::string_view data = doc->streamData(image, storage);
    std::string other(4096, 'x');   // something else on the heap in between
    CHECK(std::string(data) == pdfwriter::packSamples(colours, 7, 3, 8));
    CHECK(other.size() == 4096);
    CHECK(values(onlyImage(bytes)) == colours);
}

TEST(colour_spaces_with_a_profile_are_taken_by_their_components) {
    struct Case {
        const char* space;    // with %s for a reference to a stream that says /N
        const char* n;        // of that stream
        int components;       // 0 for one that is not drawn
        const char* name;
    };
    const Case cases[] = {{"/DeviceRGB", "", 3, "DeviceRGB"},
                          {"/DeviceGray", "", 1, "DeviceGray"},
                          {"[/DeviceRGB]", "", 3, "DeviceRGB"},
                          {"[/ICCBased %s]", "3", 3, "ICCBased"},
                          {"[/ICCBased %s]", "1", 1, "ICCBased"},
                          {"[/CalRGB << /WhitePoint [0.9505 1 1.089] >>]", "", 3, "CalRGB"},
                          {"[/CalGray << /WhitePoint [0.9505 1 1.089] /Gamma 2.2 >>]", "", 1, "CalGray"},
                          {"[/ICCBased %s]", "4", 0, "ICCBased with 4 components"},
                          {"/DeviceCMYK", "", 0, "DeviceCMYK"},
                          {"[/Indexed /DeviceRGB 1 <000000FFFFFF>]", "", 0, "Indexed"},
                          {"[/Lab << /WhitePoint [0.9505 1 1.089] >>]", "", 0, "Lab"},
                          {"[/Separation /Spot /DeviceGray << /FunctionType 2 /Domain [0 1] /N 1 >>]", "", 0, "Separation"},
                          {"/Pattern", "", 0, "Pattern"}};
    for (const Case& k : cases) {
        const std::string bytes = pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
            std::string space = k.space;
            const size_t at = space.find("%s");
            if (at != std::string::npos) space.replace(at, 2, w.addStream(std::string("/N ") + k.n, "no profile at all"));
            // Samples enough for three components, whatever it turns out to have.
            Picture picture = rgbPicture(2, 2, {10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120});
            picture.colorSpace = space;
            p.image(w.addImage(picture), 0, 0, 20, 20);
        });
        const PageContent c = read(bytes);
        CHECK(c.error.empty());
        if (k.components == 0) {
            CHECK(c.list.images.empty());
            CHECK_EQ(c.notDrawn.size(), size_t(1));
            if (c.notDrawn.size() == 1) CHECK_EQ(c.notDrawn.begin()->first, std::string("images in the colour space ") + k.name);
            continue;
        }
        CHECK(c.notDrawn.empty());
        CHECK_EQ(c.list.images.size(), size_t(1));
        if (c.list.images.size() != 1) continue;
        const Image& image = *c.list.images[0].image;
        CHECK_EQ(image.components, k.components);
        CHECK_EQ(image.colorSpace, std::string(k.name));
        const ImagePixels pixels = image.pixels();
        CHECK_EQ(pixels.rows, 2);
        if (k.components == 3) CHECK(values(pixels) == (std::vector<int>{10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120}));
        else CHECK(values(pixels) == (std::vector<int>{10, 20, 30, 40}));   // a byte to a pixel: the first four
    }
}

TEST(images_that_cannot_be_drawn_are_counted_by_what_they_are) {
    struct Case {
        const char* entries;
        int bits;
        int width;
        const char* counted;
    };
    const Case cases[] = {{"/Filter /DCTDecode", 8, 2, "images packed with DCTDecode (JPEG)"},
                          {"/Filter [/ASCII85Decode /DCTDecode]", 8, 2, "images packed with DCTDecode (JPEG)"},
                          {"/Filter /JPXDecode", 8, 2, "images packed with JPXDecode (JPEG 2000)"},
                          {"/Filter /CCITTFaxDecode", 1, 2, "images packed with CCITTFaxDecode (fax)"},
                          {"/Filter /JBIG2Decode", 1, 2, "images packed with JBIG2Decode"},
                          {"/ImageMask true", 1, 2, "images that are masks to paint a colour through"},
                          {"", 3, 2, "images with 3 bits to a component"},
                          {"", 0, 2, "images with 0 bits to a component"},
                          {"", 8, 0, "images whose size cannot be read (0 by 2)"},
                          {"", 8, -5, "images whose size cannot be read (-5 by 2)"},
                          {"", 8, 2000000, "images whose size cannot be read (2000000 by 2)"}};
    for (const Case& k : cases) {
        const PageContent c = read(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
            Picture picture = rgbPicture(2, 2, std::vector<int>(12, 128));
            picture.width = k.width;
            picture.bits = k.bits;
            picture.entries = k.entries;
            const std::string name = w.addImage(picture);
            p.image(name, 0, 0, 10, 10).image(name, 10, 10, 10, 10);
            p.font("Helvetica", 8).text(2, 2, "still here");
        }));
        // The page is shown, with its text; the images are left out and said to be.
        CHECK(c.error.empty());
        CHECK(c.list.images.empty());
        CHECK_EQ(c.list.runs.size(), size_t(1));
        CHECK_EQ(c.notDrawn.size(), size_t(1));
        if (c.notDrawn.size() == 1) {
            CHECK_EQ(c.notDrawn.begin()->first, std::string(k.counted));
            CHECK_EQ(c.notDrawn.begin()->second, 2);
        }
    }

    // Too many pixels to unpack: a million each way.
    PageContent c = read(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
        Picture picture = rgbPicture(2, 2, std::vector<int>(12, 128));
        picture.width = picture.height = 1000000;
        p.image(w.addImage(picture), 0, 0, 20, 20);
    }));
    CHECK(c.list.images.empty());
    CHECK_EQ(c.notDrawn.count("images of more than 85 million pixels"), size_t(1));

    // A mask says where a picture lets the page show through. It is not
    // read, so the picture is drawn whole, and that is counted.
    c = read(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
        Picture picture = rgbPicture(2, 2, std::vector<int>(12, 128));
        picture.entries = "/Mask [0 10 0 10 0 10]";
        p.image(w.addImage(picture), 0, 0, 20, 20);
    }));
    CHECK_EQ(c.list.images.size(), size_t(1));
    CHECK(c.list.images[0].image->masked);
    CHECK_EQ(c.notDrawn.count("masks of images (the images are drawn whole)"), size_t(1));

    // A page of nothing but a picture that cannot be drawn is blank, and is
    // not taken for one that failed.
    c = read(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
        Picture picture = rgbPicture(2, 2, std::vector<int>(12, 128));
        picture.entries = "/Filter /DCTDecode";
        p.image(w.addImage(picture), 0, 0, 20, 20);
    }));
    CHECK(c.error.empty());
    CHECK(c.list.order.empty());

    // Placed by numbers that are none: skipped with a warning.
    c = read(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
        p.raw("q 20000000000 0 0 20000000000 0 0 cm /" + w.addImage(rgbPicture(1, 1, {1, 2, 3})) + " Do Q");
    }));
    CHECK(c.list.images.empty());
    CHECK(!c.warnings.empty());
}

TEST(damaged_image_data_gives_the_rows_before_the_damage) {
    // Data that stops early: two of four rows and a bit.
    const std::vector<int> colours = blend(6, 4);
    Picture picture = rgbPicture(6, 4, colours);
    picture.samples.resize(2 * 6 * 3 + 5);
    const std::string shortData = pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) { p.image(w.addImage(picture), 4, 4, 12, 12); });
    ImagePixels pixels = onlyImage(shortData);
    CHECK_EQ(pixels.rows, 2);
    CHECK_EQ(pixels.height, 4);
    CHECK_EQ(pixels.problem, std::string("its data ends after 2 of its 4 rows"));
    CHECK(values(pixels) == std::vector<int>(colours.begin(), colours.begin() + 2 * 6 * 3));
    // The rows that are there are drawn, and the rest is grey, not paper.
    Pixmap p = draw(shortData);
    CHECK_EQ(rgbAt(p, 4, 4), static_cast<uint32_t>((colours[0] << 16) | (colours[1] << 8) | colours[2]));
    CHECK_EQ(rgbAt(p, 15, 9), static_cast<uint32_t>((colours[33] << 16) | (colours[34] << 8) | colours[35]));
    for (int y = 10; y < 16; ++y) {
        for (int x = 4; x < 16; ++x) CHECK_EQ(rgbAt(p, x, y), 0xD0D0D0u);
    }
    CHECK_EQ(rgbAt(p, 4, 16), 0xFFFFFFu);
    // Shown smaller, the same: grey where the rows are missing.
    p = draw(shortData, 0.25);
    CHECK_EQ(rgbAt(p, 2, 3), 0xD0D0D0u);

    // Compressed data overwritten half way: what unpacks before that.
    const std::vector<int> large = blend(40, 30);
    pdfwriter::Writer writer;
    writer.flate = true;
    const std::string sound = pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& page) {
        page.image(w.addImage(rgbPicture(40, 30, large)), 0, 0, 20, 20);
    }, &writer);
    const std::string damaged = pdfwriter::corruptStream(sound, imageObject(sound, "Im1"));
    CHECK(damaged != sound);
    pixels = onlyImage(damaged);
    CHECK(pixels.rows < 30);
    CHECK(pixels.problem.find("its compressed data is damaged") != std::string::npos);
    // The rows well before the damage are the picture's. (Damaged bytes
    // can unpack to something before they are found out, so the rows near
    // it are not held to that.)
    CHECK(pixels.rows >= 10);
    for (int i = 0; i < 10 * 40 * 3; ++i) {
        if (pixels.data[static_cast<size_t>(i)] != large[static_cast<size_t>(i)]) {
            testing::fail(__FILE__, __LINE__, "a wrong sample before the damage, at " + std::to_string(i));
            break;
        }
    }
    // All of it overwritten: no rows, a reason, and a grey box on the page.
    const std::string gone = pdfwriter::corruptStream(sound, imageObject(sound, "Im1"), true);
    pixels = onlyImage(gone);
    CHECK_EQ(pixels.rows, 0);
    CHECK(!pixels.problem.empty());
    p = draw(gone);
    CHECK_EQ(rgbAt(p, 0, 0), 0xD0D0D0u);
    CHECK_EQ(rgbAt(p, 19, 19), 0xD0D0D0u);

    // `dump` says it of the image, and how much of it there is.
    const ScriptResult r = scriptOn("images_damaged.pdf", shortData, "dump");
    CHECK(r.ok);
    CHECK(r.out.find("  images     1\n") != std::string::npos);
    CHECK(r.out.find("  images         x0        y0        x1        y1  picture\n"
                     "               4.00      4.00     16.00     16.00  6 x 4 pixels, DeviceRGB, 8 bits a sample"
                     "  (damaged: its data ends after 2 of its 4 rows; 2 of its 4 rows are drawn)\n") != std::string::npos);
}

TEST(inline_images_are_read_from_the_content) {
    // Red, a pixel whose bytes say " EI ", and yellow, blue: the data of an
    // image that is not packed is as long as its size says, whatever it holds.
    const std::string samples = std::string("\xFF\x00\x00", 3) + " EI" + std::string("\xFF\xFF\x00", 3) + std::string("\x00\x00\xFF", 3);
    auto page = [](const std::string& content, const std::string& resources = "") {
        pdfwriter::RawPdf pdf;
        const int catalog = pdf.reserve(), pages = pdf.reserve(), pageObject = pdf.reserve();
        const int contents = pdf.addStream("", content);
        pdf.define(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R >>");
        pdf.define(pages, "<< /Type /Pages /Kids [" + std::to_string(pageObject) + " 0 R] /Count 1 >>");
        pdf.define(pageObject, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [0 0 20 20] /Contents " +
                                   std::to_string(contents) + " 0 R /Resources << /Font << " + standardFonts() + ">> " + resources + " >> >>");
        return pdf.build(catalog);
    };
    const std::string after = " BT /F1 6 Tf 1 1 Td (after) Tj ET";
    std::string bytes = page("q 8 0 0 8 4 6 cm BI /W 2 /H 2 /BPC 8 /CS /RGB ID " + samples + "\nEI Q" + after);
    PageContent c = read(bytes);
    CHECK(c.error.empty());
    CHECK(c.warnings.empty());
    CHECK(c.notDrawn.empty());
    CHECK_EQ(c.list.images.size(), size_t(1));
    CHECK_EQ(c.list.runs.size(), size_t(1));
    CHECK_EQ(runText(c.list.runs[0]), std::string("after"));
    CHECK(c.list.images[0].image->inlined);
    CHECK_EQ(c.list.images[0].image->colorSpace, std::string("DeviceRGB"));
    ImagePixels pixels = c.list.images[0].image->pixels();
    CHECK_EQ(pixels.problem, std::string());
    CHECK(std::string(pixels.data.begin(), pixels.data.end()) == samples);
    Pixmap p = draw(bytes);
    CHECK_EQ(rgbAt(p, 4, 6), 0xFF0000u);
    CHECK_EQ(rgbAt(p, 8, 6), 0x204549u);    // the bytes of " EI"
    CHECK_EQ(rgbAt(p, 4, 10), 0xFFFF00u);
    CHECK_EQ(rgbAt(p, 8, 10), 0x0000FFu);

    // The names in full, and grey of one bit, the other way round.
    c = read(page("q 8 0 0 8 4 6 cm BI /Width 3 /Height 1 /BitsPerComponent 1 /ColorSpace /DeviceGray /Decode [1 0] ID \xA0\nEI Q" + after));
    CHECK_EQ(c.list.images.size(), size_t(1));
    CHECK(values(c.list.images[0].image->pixels()) == (std::vector<int>{0, 255, 0}));
    CHECK_EQ(c.list.runs.size(), size_t(1));

    // Packed: as text, and compressed and then as text. The data ends at EI.
    const std::string grey = std::string("\x00\x40\x80\xFF", 4);
    const struct {
        const char* filter;
        std::vector<Filter> filters;
    } packed[] = {{"/F /AHx", {Filter::Kind::AsciiHex}},
                  {"/F /A85", {Filter::Kind::Ascii85}},
                  {"/Filter [/A85 /Fl]", {Filter::Kind::Ascii85, Filter::Kind::Flate}},
                  {"/F [/AHx /LZW]", {Filter::Kind::AsciiHex, Filter::Kind::Lzw}},
                  {"/F /RL", {Filter::Kind::RunLength}}};
    for (const auto& k : packed) {
        c = read(page(std::string("q 8 0 0 8 4 6 cm BI /W 2 /H 2 /BPC 8 /CS /G ") + k.filter + " ID " + pdfwriter::pack(grey, k.filters).data +
                      "\nEI Q" + after));
        CHECK_EQ(c.list.images.size(), size_t(1));
        CHECK_EQ(c.list.runs.size(), size_t(1));
        if (c.list.images.size() != 1) continue;
        pixels = c.list.images[0].image->pixels();
        CHECK_EQ(pixels.problem, std::string());
        CHECK(std::string(pixels.data.begin(), pixels.data.end()) == grey);
    }

    // A colour space by a name of the page's own.
    c = read(page("q 8 0 0 8 4 6 cm BI /W 1 /H 1 /BPC 8 /CS /Mine ID " + std::string("\x0A\x14\x1E", 3) + "\nEI Q" + after,
                  "/ColorSpace << /Mine [/CalRGB << /WhitePoint [0.95 1 1.09] >>] >>"));
    CHECK_EQ(c.list.images.size(), size_t(1));
    if (c.list.images.size() == 1) {
        CHECK_EQ(c.list.images[0].image->colorSpace, std::string("CalRGB"));
        CHECK(values(c.list.images[0].image->pixels()) == (std::vector<int>{10, 20, 30}));
    }

    // What cannot be drawn is counted like any image, and the text after it read.
    const struct {
        const char* entries;
        const char* counted;
    } left[] = {{"/W 1 /H 1 /BPC 8 /CS /CMYK", "images in the colour space DeviceCMYK"},
                {"/W 1 /H 1 /BPC 8 /CS /I", "images in the colour space Indexed"},
                {"/W 1 /H 1 /BPC 8 /CS /Nowhere", "images in the colour space Nowhere"},
                {"/W 1 /H 1 /IM true", "images that are masks to paint a colour through"},
                {"/W 1 /H 1 /BPC 8 /CS /G /F /DCT", "images packed with DCTDecode (JPEG)"},
                {"/W 1 /H 1 /BPC 8", "images that name no colour space"}};
    for (const auto& k : left) {
        c = read(page(std::string("q 8 0 0 8 4 6 cm BI ") + k.entries + " ID " + std::string("\x01(\xFF\x80", 4) + "\nEI Q" + after));
        CHECK(c.error.empty());
        CHECK(c.list.images.empty());
        CHECK_EQ(c.list.runs.size(), size_t(1));
        CHECK_EQ(c.notDrawn.size(), size_t(1));
        if (c.notDrawn.size() == 1) CHECK_EQ(c.notDrawn.begin()->first, std::string(k.counted));
    }

    // An image that never ends takes the rest of the content with it and no more.
    c = read(page("BT /F1 6 Tf 1 1 Td (before) Tj ET q 8 0 0 8 4 6 cm BI /W 2 /H 2 /BPC 8 /CS /G ID \x01\x02"));
    CHECK(c.error.empty());
    CHECK_EQ(c.list.runs.size(), size_t(1));
    CHECK_EQ(c.list.images.size(), size_t(1));
    CHECK_EQ(c.list.images[0].image->pixels().rows, 1);
}

TEST(image_cache_keeps_what_fits_and_drops_the_oldest) {
    // Four pictures of 300 bytes of pixels each, and one of 1200.
    std::vector<std::shared_ptr<const Image>> images;
    const PageContent c = read(pageOf(20, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
        for (int i = 0; i < 4; ++i) p.image(w.addImage(rgbPicture(10, 10, std::vector<int>(300, 40 * i))), 0, 0, 5, 5);
        p.image(w.addImage(rgbPicture(20, 20, std::vector<int>(1200, 7))), 0, 0, 5, 5);
        p.raw("q 5 0 0 5 0 0 cm BI /W 2 /H 1 /BPC 8 /CS /G ID ab\nEI Q");
    }));
    CHECK_EQ(c.list.images.size(), size_t(6));
    for (const PlacedImage& placed : c.list.images) images.push_back(placed.image);
    // No two images have one number.
    for (size_t i = 0; i < images.size(); ++i) {
        for (size_t k = i + 1; k < images.size(); ++k) CHECK(images[i]->id != images[k]->id);
    }

    ImageCache cache(1000);
    const auto first = cache.get(*images[0]);
    CHECK_EQ(first->data.size(), size_t(300));
    CHECK_EQ(cache.entries(), size_t(1));
    CHECK_EQ(cache.bytes(), size_t(300));
    // Asked for again, it is the same pixels and not unpacked anew.
    CHECK(cache.get(*images[0]).get() == first.get());
    cache.get(*images[1]);
    cache.get(*images[2]);
    CHECK_EQ(cache.entries(), size_t(3));
    // A fourth does not fit with the three: the one used longest ago goes,
    // which is the second, since the first was asked for after it.
    CHECK(cache.get(*images[0]).get() == first.get());
    cache.get(*images[3]);
    CHECK_EQ(cache.entries(), size_t(3));
    CHECK_EQ(cache.bytes(), size_t(900));
    CHECK(cache.get(*images[0]).get() == first.get());
    const auto second = cache.get(*images[1]);
    CHECK_EQ(second->data[0], 40);
    CHECK_EQ(cache.entries(), size_t(3));
    CHECK(cache.bytes() <= cache.maxBytes());
    // One that is larger than all the cache may hold is unpacked and not kept,
    // and neither is one written into the content.
    const auto large = cache.get(*images[4]);
    CHECK_EQ(large->data.size(), size_t(1200));
    CHECK(cache.get(*images[4]).get() != large.get());
    CHECK_EQ(cache.get(*images[5])->data.size(), size_t(2));
    CHECK_EQ(cache.entries(), size_t(3));
    CHECK_EQ(cache.bytes(), size_t(900));
    cache.clear();
    CHECK_EQ(cache.entries(), size_t(0));
    CHECK_EQ(cache.bytes(), size_t(0));

    // An image used on two pages is one image, so its pixels are kept once.
    pdfwriter::Writer writer;
    const std::string name = writer.addImage(rgbPicture(4, 4, std::vector<int>(48, 9)));
    writer.addPage(20, 20).image(name, 0, 0, 20, 20);
    writer.addPage(20, 20).image(name, 5, 5, 10, 10);
    auto doc = Document::fromBytes(writer.build());
    const PageContent one = interpretPage(*doc, 0), two = interpretPage(*doc, 1), again = interpretPage(*doc, 0);
    CHECK(one.list.images[0].image.get() == two.list.images[0].image.get());
    CHECK(one.list.images[0].image.get() == again.list.images[0].image.get());
}

TEST(a_page_of_images_in_parts_is_the_page_drawn_whole) {
    // Pictures shown larger, smaller and turned, drawn in parts of 41 by 37
    // pixels, as the viewer draws a page in tiles.
    const std::string bytes = pageOf(60, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
        p.image(w.addImage(rgbPicture(9, 7, blend(9, 7))), 3.3, 30.2, 25.1, 21.7);
        p.image(w.addImage(rgbPicture(80, 60, blend(80, 60))), 31.4, 33.3, 24, 18);
        p.raw("q 20 9 -7 16 14 4 cm /" + w.addImage(rgbPicture(31, 23, blend(31, 23))) + " Do Q");
        std::vector<int> grey = blend(90, 70);
        grey.resize(90 * 70);
        p.raw("q 14 3 -2 9 38 6 cm /" + w.addImage(greyPicture(90, 70, grey)) + " Do Q");
    });
    auto doc = Document::fromBytes(bytes);
    const PageContent c = interpretPage(*doc, 0);
    CHECK_EQ(c.list.images.size(), size_t(4));
    for (double scale : {1.0, 2.31, 5.0}) {
        int w, h;
        const Matrix m = pageToDevice(doc->page(0), scale, &w, &h);
        Pixmap whole(w, h, 0xFFFFFFFF);
        GlyphCache glyphs;
        ImageCache images;
        drawDisplayList(c.list, m, whole, glyphs, &images);
        CHECK_EQ(images.entries(), size_t(4));
        long differing = 0;
        for (int y = 0; y < h; y += 37) {
            for (int x = 0; x < w; x += 41) {
                Matrix moved = m;
                moved.e -= x;
                moved.f -= y;
                Pixmap part(std::min(41, w - x), std::min(37, h - y), 0xFFFFFFFF);
                drawDisplayList(c.list, moved, part, glyphs, &images);
                for (int py = 0; py < part.h; ++py) {
                    for (int px = 0; px < part.w; ++px) differing += part.at(px, py) != whole.at(x + px, y + py);
                }
            }
        }
        CHECK_EQ(differing, 0L);
    }
}

TEST(damaged_files_with_images_neither_crash_nor_hang) {
    pdfwriter::Writer writer;
    writer.flate = true;
    Filter png(Filter::Kind::Flate);
    png.predictor = 15;
    png.colors = 3;
    png.columns = 16;
    const std::string sound = pageOf(60, [&](pdfwriter::Writer& w, pdfwriter::Page& p) {
        Picture packed = rgbPicture(16, 12, blend(16, 12));
        packed.filters = {png};
        p.image(w.addImage(packed), 2, 30, 26, 20);
        p.image(w.addImage(greyPicture(40, 30, std::vector<int>(1200, 90), 4)), 30, 30, 28, 22);
        p.image(w.addImage(rgbPicture(5, 5, blend(5, 5), 16)), 4, 4, 20, 20);
        p.raw("q 20 5 -5 20 34 4 cm BI /W 4 /H 2 /BPC 8 /CS /G /F /AHx ID 0010203040506070>\nEI Q");
        p.font("Helvetica", 6).text(2, 54, "pictures");
    }, &writer);
    CHECK_EQ(read(sound).list.images.size(), size_t(4));

    Random random{20261210};
    GlyphCache glyphs;
    long drawn = 0;
    for (int round = 0; round < 3000; ++round) {
        std::string bytes = sound;
        const int changes = 1 + static_cast<int>(random.below(3));
        for (int k = 0; k < changes; ++k) {
            const size_t at = random.below(bytes.size());
            switch (random.below(5)) {
                case 0: bytes[at] = static_cast<char>(random.next()); break;
                case 1: bytes.erase(at, 1 + random.below(40)); break;
                case 2: bytes.insert(at, std::string(1 + random.below(8), static_cast<char>(random.next()))); break;
                case 3: bytes.resize(at); break;
                default: {
                    // A number made large or small, which is what sizes and matrices are.
                    const size_t digit = bytes.find_first_of("0123456789", at);
                    if (digit != std::string::npos) bytes.insert(digit, random.below(2) ? "99999999" : "-0.000");
                    break;
                }
            }
        }
        try {
            auto doc = Document::fromBytes(bytes);
            for (int i = 0; i < doc->pageCount() && i < 4; ++i) {
                const PageContent c = interpretPage(*doc, i);
                for (const PlacedImage& placed : c.list.images) {
                    const ImagePixels pixels = placed.image->pixels();
                    CHECK(pixels.rows <= pixels.height);
                    CHECK_EQ(pixels.data.size(), static_cast<size_t>(pixels.rows) * static_cast<size_t>(pixels.width) * static_cast<size_t>(pixels.components));
                }
                int w, h;
                const Matrix m = pageToDevice(doc->page(i), 1.5, &w, &h);
                if (w > 2000 || h > 2000) continue;
                Pixmap page(w, h, 0xFFFFFFFF);
                drawDisplayList(c.list, m, page, glyphs);
                drawn += static_cast<long>(c.list.images.size());
            }
        } catch (const PdfError&) {
        }
    }
    // Most of them still have their pictures.
    CHECK(drawn > 3000);
}
