#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "base/inflate.h"
#include "check.h"
#include "deflate.h"
#include "pdf/filters.h"
#include "zlib_vectors.h"

#ifdef MINIPDF_TESTS_HAVE_ZLIB
#include <zlib.h>
#endif

using namespace minipdf;
using pdfwriter::DeflateBlocks;

namespace {

const size_t kNoLimit = size_t(1) << 30;

// Text that looks like PDF content: words from a small list, with now and
// then a byte of any value. tests/zlib_vectors.h was made from the same
// generator, so it must not change.
std::string generate(size_t n, uint32_t seed) {
    static const char* const words[] = {"the", "page", "stream", "object", "0 0 1 rg", "BT /F1 12 Tf", "Td", "(Hello) Tj",
                                        "ET", "endobj", "72 700", "<<", ">>", "/Length", "q 1 0 0 1 0 0 cm Q", "\n"};
    std::string out;
    uint32_t state = seed;
    while (out.size() < n) {
        state = state * 1103515245u + 12345u;
        const uint32_t r = (state >> 16) & 0x7FFF;
        if (r % 23 == 0) {
            out += static_cast<char>(r & 0xFF);
        } else {
            out += words[r % 16];
            out += ' ';
        }
    }
    out.resize(n);
    return out;
}

// Bytes with no pattern to them.
std::string noise(size_t n, uint32_t seed) {
    std::string out;
    uint32_t state = seed;
    for (size_t i = 0; i < n; ++i) {
        state = state * 1664525u + 1013904223u;
        out += static_cast<char>(state >> 24);
    }
    return out;
}

std::string fromHex(const char* hex) {
    std::string out;
    auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) out += static_cast<char>(digit(hex[i]) * 16 + digit(hex[i + 1]));
    return out;
}

const uint8_t* bytes(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

std::string unpack(const std::string& packed, InflateResult* result = nullptr, size_t limit = kNoLimit) {
    std::string out;
    const InflateResult r = inflateZlib(bytes(packed), packed.size(), out, limit);
    if (result) *result = r;
    return out;
}

// The kinds of data a compressor has to cope with.
std::vector<std::string> samples() {
    std::vector<std::string> all = {"", "a", "ab", "abc", "aaaa", std::string(5000, 'x'), std::string(70000, '\0'),
                                    generate(200, 7), generate(5000, 8), generate(150000, 9), noise(1, 3), noise(300, 4),
                                    noise(70000, 5)};
    // A few very common bytes and many rare ones: the plain Huffman code for
    // this is deeper than the 15 bits a code may have.
    std::string skewed;
    uint32_t a = 1, b = 1;
    for (int symbol = 0; symbol < 24; ++symbol) {
        skewed.append(a, static_cast<char>('A' + symbol));
        const uint32_t next = a + b;
        a = b;
        b = next;
    }
    // Shuffled, so that it is the byte counts and not runs that get coded.
    uint32_t state = 99;
    for (size_t i = skewed.size() - 1; i > 0; --i) {
        state = state * 1664525u + 1013904223u;
        std::swap(skewed[i], skewed[(state >> 8) % (i + 1)]);
    }
    all.push_back(skewed);
    return all;
}

}  // namespace

TEST(inflate_reads_what_zlib_wrote) {
    for (const ZlibVector& v : kZlibVectors) {
        const std::string plain = v.generated >= 0 ? generate(static_cast<size_t>(v.generated), v.seed) : fromHex(v.plain);
        const std::string packed = fromHex(v.packed);
        InflateResult r;
        const std::string got = unpack(packed, &r);
        if (!r.complete || got != plain || !r.checksumPresent || !r.checksumOk || r.consumed != packed.size()) {
            testing::fail(__FILE__, __LINE__, std::string("zlib vector \"") + v.name + "\": " + r.error);
        }
    }
    CHECK(sizeof kZlibVectors / sizeof kZlibVectors[0] >= 10);
}

TEST(inflate_and_deflate_round_trip) {
    for (const std::string& plain : samples()) {
        size_t best = 0, smallestOther = SIZE_MAX;
        for (DeflateBlocks kind : {DeflateBlocks::Best, DeflateBlocks::Stored, DeflateBlocks::Fixed, DeflateBlocks::Dynamic}) {
            const std::string packed = pdfwriter::deflate(plain, kind);
            InflateResult r;
            const std::string got = unpack(packed, &r);
            CHECK(r.complete);
            CHECK(r.checksumPresent && r.checksumOk);
            CHECK_EQ(r.consumed, packed.size());
            CHECK(got == plain);
            if (kind == DeflateBlocks::Best) best = packed.size();
            else smallestOther = std::min(smallestOther, packed.size());
        }
        // Picking block by block is never worse than one kind throughout,
        // give or take the bits of padding between blocks.
        CHECK(best <= smallestOther + 8);
    }
    const std::string text = generate(150000, 9);
    CHECK(pdfwriter::deflate(text).size() < text.size() / 4);
    CHECK(pdfwriter::deflate(std::string(70000, '\0')).size() < 200);
    const std::string random = noise(70000, 5);
    CHECK(pdfwriter::deflate(random).size() < random.size() + 40);   // stored, not made larger
}

#ifdef MINIPDF_TESTS_HAVE_ZLIB
TEST(inflate_and_deflate_agree_with_zlib) {
    for (const std::string& plain : samples()) {
        // What zlib packs, at every level and strategy, this unpacks.
        for (int level : {0, 1, 6, 9}) {
            for (int strategy : {Z_DEFAULT_STRATEGY, Z_FIXED, Z_HUFFMAN_ONLY, Z_RLE}) {
                z_stream z;
                std::memset(&z, 0, sizeof z);
                CHECK_EQ(deflateInit2(&z, level, Z_DEFLATED, 15, 8, strategy), Z_OK);
                std::string packed(deflateBound(&z, plain.size()), '\0');
                z.next_in = const_cast<Bytef*>(bytes(plain));
                z.avail_in = static_cast<uInt>(plain.size());
                z.next_out = reinterpret_cast<Bytef*>(packed.data());
                z.avail_out = static_cast<uInt>(packed.size());
                CHECK_EQ(::deflate(&z, Z_FINISH), Z_STREAM_END);
                packed.resize(z.total_out);
                deflateEnd(&z);

                InflateResult r;
                const std::string got = unpack(packed, &r);
                CHECK(r.complete && r.checksumOk && got == plain);
                CHECK_EQ(r.consumed, packed.size());
            }
        }
        // What this packs, zlib unpacks.
        for (DeflateBlocks kind : {DeflateBlocks::Best, DeflateBlocks::Stored, DeflateBlocks::Fixed, DeflateBlocks::Dynamic}) {
            const std::string packed = pdfwriter::deflate(plain, kind);
            std::string got(plain.size() + 16, '\0');
            uLongf size = got.size();
            CHECK_EQ(uncompress(reinterpret_cast<Bytef*>(got.data()), &size, bytes(packed), packed.size()), Z_OK);
            got.resize(size);
            CHECK(got == plain);
        }
    }
}
#endif

TEST(inflate_says_what_is_wrong_and_keeps_what_it_has) {
    const std::string plain = generate(3000, 3);
    const std::string packed = pdfwriter::deflate(plain);

    // Cut short anywhere: what came out is the start of the data.
    for (size_t length = 0; length + 4 < packed.size(); length += 3) {
        InflateResult r;
        const std::string got = unpack(packed.substr(0, length), &r);
        CHECK(!r.complete);
        CHECK(!r.error.empty());
        CHECK(got.size() <= plain.size() && plain.compare(0, got.size(), got) == 0);
    }
    InflateResult r;
    unpack(packed.substr(0, packed.size() / 2), &r);
    CHECK_EQ(r.error, std::string("the data ends before its end marker"));

    // The checksum: missing, and wrong.
    std::string got = unpack(packed.substr(0, packed.size() - 4), &r);
    CHECK(r.complete && !r.checksumPresent && got == plain);
    std::string wrong = packed;
    wrong.back() = static_cast<char>(wrong.back() ^ 1);
    got = unpack(wrong, &r);
    CHECK(r.complete && r.checksumPresent && !r.checksumOk && got == plain);

    // Not Flate data at all.
    unpack("not really deflate", &r);
    CHECK(!r.complete);
    CHECK_EQ(r.error, std::string("no Flate header at its start"));
    unpack("", &r);
    CHECK(!r.complete);
    unpack(std::string("\x78\xBB", 2) + "abcd", &r);   // asks for a preset dictionary
    CHECK(!r.complete);

    // Particular kinds of damage, as raw deflate data.
    auto raw = [](std::initializer_list<int> list) {
        std::string data;
        for (int b : list) data += static_cast<char>(b);
        std::string out;
        return inflateRaw(bytes(data), data.size(), out, kNoLimit).error;
    };
    CHECK_EQ(raw({0x07}), std::string("a block of an unknown kind"));
    CHECK_EQ(raw({0x01, 0x05, 0x00, 0x00, 0x00}), std::string("a stored block with a wrong length"));
    CHECK_EQ(raw({0x03, 0x00}), std::string(""));                                   // an empty fixed block
    CHECK_EQ(raw({0x4B, 0x04, 0x00}), std::string(""));                             // the letter a
    CHECK_EQ(raw({0x03, 0x02}), std::string("a copy from before the start of the data"));
    CHECK(raw({0x05, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}).find("a block with") == 0);     // nonsense dynamic header
}

TEST(inflate_never_misbehaves_on_damaged_data) {
    const std::string plain = generate(20000, 11);
    uint32_t state = 4242;
    auto next = [&] {
        state = state * 1664525u + 1013904223u;
        return state >> 8;
    };
    size_t complete = 0, stopped = 0;
    for (DeflateBlocks kind : {DeflateBlocks::Best, DeflateBlocks::Fixed, DeflateBlocks::Dynamic}) {
        const std::string good = pdfwriter::deflate(plain, kind);
        for (int round = 0; round < 1500; ++round) {
            std::string packed = good;
            for (uint32_t edits = 1 + next() % 3; edits > 0; --edits) {
                const size_t at = 2 + next() % (packed.size() - 2);
                switch (next() % 4) {
                    case 0: packed[at] = static_cast<char>(next()); break;
                    case 1: packed[at] = static_cast<char>(packed[at] ^ (1 << (next() % 8))); break;
                    case 2: packed.erase(at, 1 + next() % 5); break;
                    case 3: packed.insert(at, 1 + next() % 5, static_cast<char>(next())); break;
                }
            }
            InflateResult r;
            const std::string got = unpack(packed, &r, 100000);
            CHECK(got.size() <= 100000);
            CHECK(r.complete == r.error.empty());
            CHECK(r.consumed <= packed.size());
            (r.complete ? complete : stopped) += 1;
        }
    }
    // Both outcomes happen: damage that is caught, and damage that still
    // decodes to something (which the checksum is there to catch).
    CHECK(stopped > 1000);
    CHECK(complete > 10);
}

TEST(inflate_stops_at_its_limit) {
    // A megabyte of zeros packs into about a kilobyte.
    const std::string packed = pdfwriter::deflate(std::string(1 << 20, '\0'));
    CHECK(packed.size() < 2000);
    InflateResult r;
    std::string got = unpack(packed, &r, 5000);
    CHECK(!r.complete);
    CHECK(got.size() <= 5000);
    CHECK(r.error.find("more data than") == 0);
    got = unpack(packed, &r, 1 << 20);
    CHECK(r.complete && got.size() == (1u << 20));
    // Stored blocks and literals count against it as well.
    unpack(pdfwriter::deflate(noise(9000, 1), DeflateBlocks::Stored), &r, 5000);
    CHECK(!r.complete);
    unpack(pdfwriter::deflate(noise(9000, 1), DeflateBlocks::Fixed), &r, 5000);
    CHECK(!r.complete);

    // What was already in the output is kept and does not count.
    std::string out = "before:";
    const std::string small = pdfwriter::deflate("abcabcabc");
    CHECK(inflateZlib(bytes(small), small.size(), out, 9).complete);
    CHECK_EQ(out, std::string("before:abcabcabc"));
}

TEST(adler32_matches_known_values) {
    CHECK_EQ(adler32(nullptr, 0), 1u);
    const std::string wikipedia = "Wikipedia";
    CHECK_EQ(adler32(bytes(wikipedia), wikipedia.size()), 0x11E60398u);
    // Long enough for the sums to need reducing along the way.
    const std::string many(100000, '\xFF');
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < many.size(); ++i) {
        a = (a + 255) % 65521;
        b = (b + a) % 65521;
    }
    CHECK_EQ(adler32(bytes(many), many.size()), (b << 16) | a);
}

namespace {

// The forward direction of the PNG predictor, for making test data: each row
// gets the filter named in `filters`, taken in turn.
std::string applyPng(const std::string& data, size_t rowBytes, size_t pixelBytes, const std::vector<int>& filters) {
    std::string out;
    for (size_t start = 0, row = 0; start < data.size(); start += rowBytes, ++row) {
        const int filter = filters[row % filters.size()];
        out += static_cast<char>(filter);
        for (size_t i = 0; i < rowBytes && start + i < data.size(); ++i) {
            auto at = [&](size_t index, bool ok) { return ok ? static_cast<uint8_t>(data[index]) : 0; };
            const int left = at(start + i - pixelBytes, i >= pixelBytes);
            const int up = at(start + i - rowBytes, start >= rowBytes);
            const int upLeft = at(start + i - rowBytes - pixelBytes, start >= rowBytes && i >= pixelBytes);
            int predicted = 0;
            if (filter == 1) predicted = left;
            else if (filter == 2) predicted = up;
            else if (filter == 3) predicted = (left + up) / 2;
            else if (filter == 4) {
                const int p = left + up - upLeft;
                const int a = std::abs(p - left), b = std::abs(p - up), c = std::abs(p - upLeft);
                predicted = a <= b && a <= c ? left : (b <= c ? up : upLeft);
            }
            out += static_cast<char>(static_cast<uint8_t>(data[start + i]) - predicted);
        }
    }
    return out;
}

}  // namespace

TEST(predictors_are_undone) {
    using pdf::PredictorParams;
    using pdf::undoPredictor;
    std::string error;

    // PNG "Up" by hand: three rows of four bytes, each stored as its
    // difference from the row above.
    std::string up = std::string("\x02\x01\x02\x03\x04", 5) + std::string("\x02\x01\x01\x01\x01", 5) +
                     std::string("\x02\x00\x00\x00\xFF", 5);
    CHECK(undoPredictor(up, PredictorParams{12, 1, 8, 4}, &error));
    CHECK(up == std::string("\x01\x02\x03\x04\x02\x03\x04\x05\x02\x03\x04\x04", 12));

    // Every PNG filter, for several shapes of row, against the forward direction.
    const std::string data = noise(600, 21) + generate(600, 22);
    struct Shape {
        int colors, bits, columns;
    };
    for (const Shape& shape : {Shape{1, 8, 7}, Shape{3, 8, 5}, Shape{4, 8, 16}, Shape{1, 16, 9}, Shape{3, 4, 6}, Shape{1, 1, 37}}) {
        const size_t rowBytes = (static_cast<size_t>(shape.colors * shape.bits * shape.columns) + 7) / 8;
        const size_t pixelBytes = std::max<size_t>(1, static_cast<size_t>(shape.colors * shape.bits + 7) / 8);
        for (const std::vector<int>& filters : {std::vector<int>{0}, std::vector<int>{1}, std::vector<int>{2}, std::vector<int>{3},
                                                std::vector<int>{4}, std::vector<int>{4, 3, 2, 1, 0}}) {
            // Whole rows, and a last row that is cut short.
            for (size_t length : {rowBytes * 12, rowBytes * 12 + rowBytes / 2}) {
                const std::string plain = data.substr(0, length);
                std::string stored = applyPng(plain, rowBytes, pixelBytes, filters);
                CHECK(undoPredictor(stored, PredictorParams{15, shape.colors, shape.bits, shape.columns}, &error));
                CHECK(stored == plain);
            }
        }
    }

    // TIFF: each sample is stored as its difference from the one to its left.
    std::string tiff = std::string("\x0A\x14\x01\x01\x01\x01", 6) + std::string("\xFF\x00\x02\x00\x02\x00", 6);
    CHECK(undoPredictor(tiff, PredictorParams{2, 2, 8, 3}, &error));
    CHECK(tiff == std::string("\x0A\x14\x0B\x15\x0C\x16\xFF\x00\x01\x00\x03\x00", 12));
    std::string wide = std::string("\x01\x00\x00\xFF\x00\x02", 6);   // 16-bit samples: 256, +255, +2
    CHECK(undoPredictor(wide, PredictorParams{2, 1, 16, 3}, &error));
    CHECK(wide == std::string("\x01\x00\x01\xFF\x02\x01", 6));

    // No predictor, and settings that make no sense or are not handled.
    std::string same = "unchanged";
    CHECK(undoPredictor(same, PredictorParams{1, 1, 8, 1}, &error));
    CHECK_EQ(same, std::string("unchanged"));
    CHECK(!undoPredictor(same, PredictorParams{7, 1, 8, 1}, &error));
    CHECK(!undoPredictor(same, PredictorParams{12, 0, 8, 1}, &error));
    CHECK(!undoPredictor(same, PredictorParams{12, 1, 3, 1}, &error));
    CHECK(!undoPredictor(same, PredictorParams{12, 1, 8, 0}, &error));
    CHECK(!undoPredictor(same, PredictorParams{2, 1, 4, 4}, &error));
    CHECK(!error.empty());
    CHECK_EQ(same, std::string("unchanged"));
    std::string empty;
    CHECK(undoPredictor(empty, PredictorParams{12, 1, 8, 4}, &error));
    CHECK(empty.empty());
}
