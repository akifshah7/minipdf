#include <algorithm>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "app/script.h"
#include "base/inflate.h"
#include "check.h"
#include "deflate.h"
#include "encoders.h"
#include "filter_vectors.h"
#include "helpers.h"
#include "pdf/error.h"
#include "pdf/filters.h"
#include "pdf/text.h"

using namespace minipdf;
using namespace minipdf::pdf;
using pdfwriter::Filter;
using pdfwriter::RawPdf;
using pdfwriter::Writer;

namespace {

const size_t kNoLimit = size_t(1) << 30;

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

bool startsWith(const std::string& s, const std::string& prefix) { return s.compare(0, prefix.size(), prefix) == 0; }

std::vector<Filter> filters(const std::string& list) {
    std::vector<Filter> out;
    std::string error;
    if (!pdfwriter::parseFilters(list, out, &error)) testing::fail(__FILE__, __LINE__, "bad filter list in a test: " + error);
    return out;
}

// The four filters by one interface, in both directions.
struct Codec {
    const char* name;
    std::string (*encode)(const std::string&);
    DecodeResult (*decode)(std::string_view, std::string&, size_t);
};

const Codec kCodecs[] = {
    {"ASCIIHex", pdfwriter::asciiHexEncode, decodeAsciiHex},
    {"ASCII85", pdfwriter::ascii85Encode, decodeAscii85},
    {"RunLength", pdfwriter::runLengthEncode, decodeRunLength},
    {"LZW", [](const std::string& data) { return pdfwriter::lzwEncode(data); },
     [](std::string_view data, std::string& out, size_t limit) { return decodeLzw(data, true, out, limit); }},
    {"LZW with late change", [](const std::string& data) { return pdfwriter::lzwEncode(data, false); },
     [](std::string_view data, std::string& out, size_t limit) { return decodeLzw(data, false, out, limit); }},
    {"LZW with a table left full", [](const std::string& data) { return pdfwriter::lzwEncode(data, true, false); },
     [](std::string_view data, std::string& out, size_t limit) { return decodeLzw(data, true, out, limit); }},
};

// Data of the kinds that matter to one filter or another.
std::vector<std::string> samples() {
    std::vector<std::string> all;
    all.push_back("");
    all.push_back("a");
    all.push_back("ab");
    all.push_back("abc");
    all.push_back("BT /F1 12 Tf 72 700 Td (Hello, world) Tj ET\n");
    all.push_back(std::string(7, '\0'));
    all.push_back(std::string(3000, '\0'));     // one long run; z groups in ASCII85
    all.push_back(std::string(129, 'x') + "y");  // a run one longer than a run can be
    all.push_back(std::string(9, '\xFF'));
    all.push_back(generate(30000, 51));          // text: LZW goes through every code width
    all.push_back(noise(30000, 52));             // LZW fills its table several times over
    all.push_back(runsOf(20000, 53));
    std::string every;
    for (int round = 0; round < 3; ++round) {
        for (int c = 0; c < 256; ++c) every += static_cast<char>(c);
    }
    all.push_back(every);
    return all;
}

// LZW codes written out by hand, each with the width given.
std::string codes(const std::vector<std::pair<int, int>>& list) {
    std::string out;
    uint32_t buffer = 0;
    int bits = 0;
    for (const auto& [code, width] : list) {
        buffer = (buffer << width) | static_cast<uint32_t>(code);
        bits += width;
        while (bits >= 8) {
            out += static_cast<char>(buffer >> (bits - 8));
            bits -= 8;
        }
    }
    if (bits > 0) out += static_cast<char>(buffer << (8 - bits));
    return out;
}

struct Decoded {
    std::string out;
    DecodeResult result;
};

Decoded run(DecodeResult (*decode)(std::string_view, std::string&, size_t), const std::string& packed, size_t limit = kNoLimit) {
    Decoded d;
    d.result = decode(packed, d.out, limit);
    return d;
}

Decoded lzw(const std::string& packed, bool earlyChange = true) {
    Decoded d;
    d.result = decodeLzw(packed, earlyChange, d.out, kNoLimit);
    return d;
}

// Four pages with a heading and a paragraph each, the content packed as given.
std::string sample(const std::vector<Filter>& contentFilters, void (*adjust)(Writer&) = nullptr) {
    Writer w;
    w.setInfo("Filter sample", "test");
    w.filters = contentFilters;
    for (int i = 1; i <= 4; ++i) {
        pdfwriter::Page& p = w.addPage();
        p.font("Helvetica-Bold", 20).text(72, 700, "Page " + std::to_string(i));
        p.font("Times-Roman", 11).paragraph(72, 670, 300, 14,
                                            "Some running text for page " + std::to_string(i) +
                                                ", long enough to wrap onto several lines of the page so that "
                                                "damage in the middle of it leaves some lines and loses others. "
                                                "A second sentence follows the first to make the content longer, and "
                                                "a third one after it for good measure.");
    }
    if (adjust) adjust(w);
    return w.build();
}

std::vector<std::string> pageTexts(Document& doc) {
    std::vector<std::string> out;
    for (int i = 0; i < doc.pageCount(); ++i) {
        PageContent c = interpretPage(doc, i);
        out.push_back(c.error.empty() ? extractText(c.list) : "error: " + c.error);
    }
    return out;
}

int contentObject(const std::string& pdf, int pageIndex) {
    auto doc = Document::fromBytes(pdf);
    return doc->page(pageIndex).dict.asDict().get("Contents").asRef().num;
}

// Where the data of a stream object starts and ends in a file from the writer.
std::pair<size_t, size_t> streamRange(const std::string& pdf, int number) {
    const size_t from = pdf.find("\nstream\n", pdfwriter::objectStart(pdf, number)) + 8;
    return {from, pdf.find("\nendstream\nendobj\n", from)};
}

// A one-page file whose content stream has the given dictionary entries and
// stored bytes.
std::string onePageWith(const std::string& entries, const std::string& stored) {
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add(std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << ") +
            standardFonts() + ">> >> >>");
    pdf.add("<< /Length " + std::to_string(stored.size()) + " " + entries + " >>\nstream\n" + stored + "\nendstream");
    return pdf.build(catalog);
}

std::string textOf(const std::string& pdf) {
    PageContent c = interpretPage(*Document::fromBytes(pdf), 0);
    if (!c.error.empty()) return "error: " + c.error;
    return extractText(c.list) + (c.damage.empty() ? "" : "damage: " + c.damage);
}

struct TempFile {
    std::string path;
    TempFile(const std::string& name, const std::string& bytes) : path(tempPath(name)) {
        std::ofstream(path, std::ios::binary) << bytes;
    }
    ~TempFile() { std::remove(path.c_str()); }
};

struct ScriptResult {
    bool ok;
    std::string out, error;
};

ScriptResult script(const std::string& commands) {
    Session session;
    session.useWindow = false;
    std::ostringstream out;
    ScriptResult result;
    result.ok = runScript(session, commands, out, &result.error);
    result.out = out.str();
    return result;
}

const char* const kHello = "BT /F1 12 Tf 72 700 Td (Hello) Tj ET\n";

}  // namespace

TEST(filters_known_values) {
    // The example in the PDF reference: 45 45 45 45 45 65 45 45 45 66 as the
    // codes 256 45 258 258 65 259 66 257.
    const std::string example = std::string("\x80\x0B\x60\x50\x22\x0C\x0C\x85\x01", 9);
    Decoded d = lzw(example);
    CHECK(d.result.complete);
    CHECK_EQ(d.out, std::string("-----A---B"));
    CHECK_EQ(d.result.consumed, size_t(9));
    CHECK(pdfwriter::lzwEncode("-----A---B") == example);
    CHECK(codes({{256, 9}, {45, 9}, {258, 9}, {258, 9}, {65, 9}, {259, 9}, {66, 9}, {257, 9}}) == example);

    d = run(decodeAsciiHex, "48656C6c6F>");
    CHECK(d.result.complete);
    CHECK_EQ(d.out, std::string("Hello"));
    d = run(decodeAsciiHex, " 4 8\n65\t6C 6c 6F\r\n> \n");   // white space anywhere, and after the end
    CHECK(d.result.complete);
    CHECK_EQ(d.out, std::string("Hello"));
    d = run(decodeAsciiHex, "487>");                          // a last digit alone is the high half
    CHECK(d.result.complete);
    CHECK_EQ(d.out, std::string("Hp"));
    d = run(decodeAsciiHex, ">");
    CHECK(d.result.complete && d.out.empty());

    d = run(decodeAscii85, "87cURD]i,\"Ebo80~>");
    CHECK(d.result.complete);
    CHECK_EQ(d.out, std::string("Hello World!"));
    d = run(decodeAscii85, "87cURD]i,\"Ebo7~>");              // a last group of four characters is three bytes
    CHECK(d.result.complete);
    CHECK_EQ(d.out, std::string("Hello World"));
    d = run(decodeAscii85, "<~87cUR\nD]i,\"\n Ebo80~\n>\n");    // the opening mark of other formats, and line ends
    CHECK(d.result.complete);
    CHECK_EQ(d.out, std::string("Hello World!"));
    d = run(decodeAscii85, "zz!!~>");
    CHECK(d.result.complete);
    CHECK(d.out == std::string(9, '\0'));
    d = run(decodeAscii85, "s8W-!~>");                        // the largest group there is
    CHECK(d.result.complete);
    CHECK(d.out == std::string(4, '\xFF'));
    d = run(decodeAscii85, "~>");
    CHECK(d.result.complete && d.out.empty());

    d = run(decodeRunLength, std::string("\x02" "abc" "\xFE" "x" "\x00" "y" "\x80", 9));
    CHECK(d.result.complete);
    CHECK_EQ(d.out, std::string("abcxxxy"));
    d = run(decodeRunLength, std::string("\x81" "z" "\x80", 3));   // the longest run: 128
    CHECK(d.result.complete);
    CHECK(d.out == std::string(128, 'z'));
    d = run(decodeRunLength, std::string("\x80", 1));
    CHECK(d.result.complete && d.out.empty());
}

TEST(filters_read_what_other_programs_wrote) {
    for (const Ascii85Vector& v : kAscii85Vectors) {
        const std::string plain = fromHex(v.plain), packed = fromHex(v.packed);
        const Decoded d = run(decodeAscii85, packed);
        if (!d.result.complete || d.out != plain || d.result.consumed != packed.size()) {
            testing::fail(__FILE__, __LINE__, std::string("ASCII85 vector \"") + v.name + "\": " + d.result.error);
        }
        // And the writer agrees with Python, line breaks aside.
        auto unbroken = [](std::string s) {
            s.erase(std::remove(s.begin(), s.end(), '\n'), s.end());
            return startsWith(s, "<~") ? s.substr(2) : s;
        };
        CHECK(unbroken(pdfwriter::ascii85Encode(plain)) == unbroken(packed));
    }
    CHECK(sizeof kAscii85Vectors / sizeof kAscii85Vectors[0] >= 10);

    // Files from ImageMagick: the first PDF files here that minipdf's own
    // writer did not make. Each has one image, whose samples are known.
    struct Case {
        const char* pdf;
        const char* filter;
        std::string samples;
    };
    const Case cases[] = {{kImageMagickLzwPdf, "LZWDecode", generate(8000, 31) + noise(4000, 32)},
                          {kImageMagickRunLengthPdf, "RunLengthDecode", runsOf(6000, 33)}};
    for (const Case& c : cases) {
        auto doc = Document::fromBytes(fromHex(c.pdf));
        CHECK(!doc->rebuilt());
        CHECK(doc->warnings().empty());
        CHECK_EQ(doc->pageCount(), 1);
        PageContent content = interpretPage(*doc, 0);
        CHECK(content.error.empty());
        // Its image is drawn: one image, whose pixels are the samples.
        CHECK(content.notDrawn.empty());
        CHECK_EQ(content.list.images.size(), size_t(1));
        if (content.list.images.size() == 1) {
            const Image& placed = *content.list.images[0].image;
            CHECK_EQ(placed.colorSpace, std::string("DeviceGray"));
            CHECK_EQ(placed.bits, 8);
            CHECK_EQ(static_cast<size_t>(placed.width) * static_cast<size_t>(placed.height), c.samples.size());
            const ImagePixels pixels = placed.pixels();
            CHECK_EQ(pixels.problem, std::string());
            CHECK_EQ(pixels.rows, placed.height);
            CHECK(std::string(pixels.data.begin(), pixels.data.end()) == c.samples);
        }

        const Object image = doc->get(doc->get(doc->page(0).resources.asDict(), "XObject").asDict(), "Im0");
        CHECK(image.isStream());
        CHECK_EQ(doc->streamFilters(image).size(), size_t(1));
        CHECK_EQ(doc->streamFilters(image).front(), std::string(c.filter));
        std::string storage, problem;
        const std::string_view data = doc->streamData(image, storage, &problem);
        CHECK_EQ(problem, std::string());
        CHECK_EQ(data.size(), c.samples.size());
        CHECK(data == c.samples);

        // The small copy of the page the file carries is packed the same way.
        const Object thumb = doc->get(doc->page(0).dict.asDict(), "Thumb");
        CHECK(thumb.isStream());
        const std::string_view small = doc->streamData(thumb, storage, &problem);
        CHECK_EQ(problem, std::string());
        const Dict& dict = thumb.asStream()->dict;
        CHECK_EQ(static_cast<int64_t>(small.size()), doc->get(dict, "Width").asInt() * doc->get(dict, "Height").asInt());
    }
}

TEST(filters_read_what_ghostscript_wrote) {
    // Every filter, both settings of /EarlyChange and every predictor at
    // every sample size, packed by Ghostscript: nothing of the writer's is
    // involved, so a misreading shared by its encoders and the decoders
    // would show here.
    int late = 0, smallSamples = 0, rowKinds[5] = {0, 0, 0, 0, 0};
    for (const GhostscriptVector& v : kGhostscriptVectors) {
        const std::string label = std::string("Ghostscript ") + v.filter + " vector \"" + v.name + "\", predictor " +
                                  std::to_string(v.predictor);
        const std::string plain = v.kind == 't'   ? generate(static_cast<size_t>(v.size), v.seed)
                                  : v.kind == 'n' ? noise(static_cast<size_t>(v.size), v.seed)
                                                  : runsOf(static_cast<size_t>(v.size), v.seed);
        const std::string packed = fromHex(v.packed);
        const std::string filter = v.filter;
        std::string out;
        bool complete = false;
        std::string error;
        if (filter == "Flate") {
            const InflateResult r = inflateZlib(reinterpret_cast<const uint8_t*>(packed.data()), packed.size(), out, kNoLimit);
            complete = r.complete && r.checksumOk;
            error = r.error;
        } else {
            const DecodeResult r = filter == "LZW"        ? decodeLzw(packed, v.earlyChange != 0, out, kNoLimit)
                                   : filter == "ASCII85"  ? decodeAscii85(packed, out, kNoLimit)
                                   : filter == "ASCIIHex" ? decodeAsciiHex(packed, out, kNoLimit)
                                                          : decodeRunLength(packed, out, kNoLimit);
            complete = r.complete;
            error = r.error;
        }
        if (!complete) {
            testing::fail(__FILE__, __LINE__, label + ": " + error);
            continue;
        }
        if (filter == "LZW" && v.earlyChange == 0 && v.predictor == 1) {
            ++late;
            // Long enough that the other way of counting gives something else.
            std::string other;
            decodeLzw(packed, true, other, kNoLimit);
            CHECK(other != plain);
        }

        std::string expected = plain;
        if (v.predictor != 1) {
            const size_t rowBytes = (static_cast<size_t>(v.colors * v.bits * v.columns) + 7) / 8;
            if (v.predictor >= 10) {
                for (size_t at = 0; at < out.size(); at += rowBytes + 1) ++rowKinds[std::min<int>(4, static_cast<uint8_t>(out[at]))];
            }
            std::string why;
            CHECK(undoPredictor(out, PredictorParams{v.predictor, v.colors, v.bits, v.columns}, &why));
            // The bits that fill a row up to a whole byte are not samples.
            const int spare = static_cast<int>(rowBytes * 8) - v.colors * v.bits * v.columns;
            for (std::string* data : {&out, &expected}) {
                for (size_t end = rowBytes; spare > 0 && end <= data->size(); end += rowBytes) {
                    (*data)[end - 1] = static_cast<char>(static_cast<uint8_t>((*data)[end - 1]) & (0xFF << spare));
                }
            }
            smallSamples += v.predictor == 2 && v.bits < 8 ? 1 : 0;
        }
        if (out != expected) testing::fail(__FILE__, __LINE__, label + ": unpacked, but to other data");
    }
    CHECK(late >= 3);
    CHECK(smallSamples >= 9);
    for (int kind = 0; kind < 5; ++kind) CHECK(rowKinds[kind] > 0 || kind == 0);   // every kind of PNG row is among them
}

TEST(filters_round_trip) {
    for (const Codec& codec : kCodecs) {
        for (const std::string& plain : samples()) {
            const std::string packed = codec.encode(plain);
            const Decoded d = run(codec.decode, packed);
            if (!d.result.complete || d.out != plain || d.result.consumed != packed.size()) {
                testing::fail(__FILE__, __LINE__,
                              std::string(codec.name) + " on " + std::to_string(plain.size()) + " bytes: " + d.result.error);
            }
        }
    }
    // What is appended goes after what is already there.
    std::string out = "before ";
    CHECK(decodeLzw(pdfwriter::lzwEncode("after"), true, out, kNoLimit).complete);
    CHECK_EQ(out, std::string("before after"));

    // The two ways of counting code widths are not interchangeable: read the
    // wrong way, data long enough to reach 10-bit codes comes out wrong.
    const std::string plain = generate(3000, 54);
    CHECK(lzw(pdfwriter::lzwEncode(plain, true), false).out != plain);
    CHECK(lzw(pdfwriter::lzwEncode(plain, false), true).out != plain);
    // The compressing ones do compress.
    CHECK(pdfwriter::lzwEncode(plain).size() < plain.size() * 3 / 4);
    CHECK(pdfwriter::runLengthEncode(runsOf(5000, 55)).size() < 4000);
    CHECK_EQ(pdfwriter::runLengthEncode(std::string(3000, 'x')).size(), size_t(49));   // 23 runs of 128, one of 56, the end
}

TEST(filters_say_what_is_wrong_and_keep_what_they_have) {
    const char* const noEnd = "the data ends before its end marker";

    // ASCIIHex.
    Decoded d = run(decodeAsciiHex, "48656C6C6F");
    CHECK(!d.result.complete);
    CHECK_EQ(d.result.error, std::string(noEnd));
    CHECK_EQ(d.out, std::string("Hello"));
    CHECK_EQ(d.result.consumed, size_t(10));
    d = run(decodeAsciiHex, "48656C6C6");                    // cut inside a byte: the half is not kept
    CHECK_EQ(d.out, std::string("Hell"));
    d = run(decodeAsciiHex, "4865ZZ6C>");
    CHECK_EQ(d.result.error, std::string("a character that is not a hexadecimal digit"));
    CHECK_EQ(d.out, std::string("He"));
    CHECK_EQ(d.result.consumed, size_t(4));
    d = run(decodeAsciiHex, "4865>6C6C>");
    CHECK_EQ(d.result.error, std::string("there is more data after its end marker"));
    CHECK_EQ(d.out, std::string("He"));
    CHECK_EQ(d.result.consumed, size_t(5));

    // ASCII85.
    d = run(decodeAscii85, "87cURD]i,\"Ebo8");
    CHECK_EQ(d.result.error, std::string(noEnd));
    CHECK_EQ(d.out, std::string("Hello Wo"));                // whole groups only
    CHECK_EQ(d.result.consumed, size_t(14));
    d = run(decodeAscii85, "87cURD]i,\"Ebo7~");               // the end marker cut in two
    CHECK_EQ(d.result.error, std::string(noEnd));
    CHECK_EQ(d.out, std::string("Hello Wo"));
    d = run(decodeAscii85, "87cUR{D]i,\"~>");
    CHECK_EQ(d.result.error, std::string("a character that is not part of ASCII85"));
    CHECK_EQ(d.out, std::string("Hell"));
    CHECK_EQ(d.result.consumed, size_t(5));
    d = run(decodeAscii85, "87cUR~x");
    CHECK_EQ(d.result.error, std::string("a character that is not part of ASCII85"));
    d = run(decodeAscii85, "87cURD]zi,~>");
    CHECK_EQ(d.result.error, std::string("a z inside a group of characters"));
    d = run(decodeAscii85, "87cURuuuuu~>");
    CHECK_EQ(d.result.error, std::string("a group of characters that stands for no four bytes"));
    CHECK_EQ(d.out, std::string("Hell"));
    d = run(decodeAscii85, "87cURs8W-\"~>");                  // one more than the largest group
    CHECK_EQ(d.result.error, std::string("a group of characters that stands for no four bytes"));
    d = run(decodeAscii85, "87cURuu~>");                     // the same in a last group
    CHECK_EQ(d.result.error, std::string("a group of characters that stands for no four bytes"));
    d = run(decodeAscii85, "87cUR8~>");
    CHECK_EQ(d.result.error, std::string("a last group of one character, which stands for nothing"));
    d = run(decodeAscii85, "87cUR~>87cUR~>");
    CHECK_EQ(d.result.error, std::string("there is more data after its end marker"));
    CHECK_EQ(d.out, std::string("Hell"));

    // RunLength.
    d = run(decodeRunLength, std::string("\x02" "abc" "\xFE" "x", 6));
    CHECK_EQ(d.result.error, std::string(noEnd));
    CHECK_EQ(d.out, std::string("abcxxx"));
    d = run(decodeRunLength, std::string("\x05" "abc", 4));
    CHECK_EQ(d.result.error, std::string("the data ends inside a run of bytes"));
    CHECK_EQ(d.out, std::string("abc"));
    d = run(decodeRunLength, std::string("\x01" "ab" "\xFE", 4));
    CHECK_EQ(d.result.error, std::string("the data ends inside a run of bytes"));
    CHECK_EQ(d.out, std::string("ab"));
    d = run(decodeRunLength, std::string("\x01" "ab" "\x80" "\x01" "cd" "\x80", 8));
    CHECK_EQ(d.result.error, std::string("there is more data after its end marker"));
    CHECK_EQ(d.out, std::string("ab"));
    CHECK_EQ(d.result.consumed, size_t(4));

    // LZW.
    d = lzw(codes({{256, 9}, {'a', 9}, {'b', 9}, {258, 9}}));
    CHECK_EQ(d.result.error, std::string(noEnd));
    CHECK_EQ(d.out, std::string("abab"));
    d = lzw(codes({{256, 9}, {'a', 9}, {'b', 9}, {300, 9}, {257, 9}}));
    CHECK_EQ(d.result.error, std::string("a code for a sequence that has not been defined"));
    CHECK_EQ(d.out, std::string("ab"));
    CHECK_EQ(d.result.consumed, size_t(3));                  // the byte the bad code starts in
    d = lzw(codes({{256, 9}, {258, 9}, {257, 9}}));
    CHECK_EQ(d.result.error, std::string("a sequence code where a single byte has to come first"));
    CHECK(d.out.empty());
    d = lzw(codes({{256, 9}, {'a', 9}, {256, 9}, {259, 9}, {257, 9}}));   // a clear code forgets every sequence
    CHECK_EQ(d.result.error, std::string("a code for a sequence that has not been defined"));
    d = lzw(codes({{256, 9}, {'a', 9}, {257, 9}}) + "more");
    CHECK_EQ(d.result.error, std::string("there is more data after its end marker"));
    CHECK_EQ(d.out, std::string("a"));
    d = lzw("");
    CHECK_EQ(d.result.error, std::string(noEnd));
    // A code that is the sequence it defines: "aaa" is a, then a code for "aa".
    d = lzw(codes({{256, 9}, {'a', 9}, {258, 9}, {257, 9}}));
    CHECK(d.result.complete);
    CHECK_EQ(d.out, std::string("aaa"));
    // No clear code at the start, as some programs leave it out.
    d = lzw(codes({{'a', 9}, {'b', 9}, {258, 9}, {257, 9}}));
    CHECK(d.result.complete);
    CHECK_EQ(d.out, std::string("abab"));
}

TEST(filters_cut_short_give_the_start_of_the_data) {
    // Whatever is cut off the end, the decoder says the data is not whole,
    // and what it gives is the start of the real data and nothing else.
    for (const Codec& codec : kCodecs) {
        for (const std::string& plain : {generate(2500, 61), noise(700, 62), runsOf(2500, 63)}) {
            const std::string packed = codec.encode(plain);
            size_t longest = 0;
            for (size_t length = 0; length < packed.size(); length += 1 + length / 40) {
                const Decoded d = run(codec.decode, packed.substr(0, length));
                const bool isStart = d.out.size() <= plain.size() && plain.compare(0, d.out.size(), d.out) == 0;
                if (d.result.complete || d.result.error.empty() || !isStart) {
                    testing::fail(__FILE__, __LINE__, std::string(codec.name) + " cut to " + std::to_string(length) + " bytes");
                    break;
                }
                longest = std::max(longest, d.out.size());
            }
            CHECK(longest > plain.size() * 9 / 10);   // and nearly all of it, when nearly all is there
        }
    }
}

TEST(filters_never_misbehave_on_damaged_data) {
    // Any bytes at all, and real data with bytes changed: the decoders may
    // only finish, within their limit, and say so when the data was not whole.
    uint32_t state = 71;
    auto next = [&] {
        state = state * 1664525u + 1013904223u;
        return state >> 8;
    };
    const size_t limit = 100000;
    int complete = 0, stopped = 0;
    for (const Codec& codec : kCodecs) {
        const std::string good = codec.encode(generate(3000, 72) + runsOf(1000, 73));
        for (int round = 0; round < 3000; ++round) {
            std::string bytes;
            if (round % 3 == 0) {
                bytes = noise(next() % 600, next());
            } else {
                bytes = good;
                for (uint32_t edits = 1 + next() % 4; edits > 0; --edits) {
                    const size_t at = next() % bytes.size();
                    switch (next() % 4) {
                        case 0: bytes[at] = static_cast<char>(next()); break;
                        case 1: bytes.erase(at, next() % 20); break;
                        case 2: bytes.insert(at, bytes.substr(next() % bytes.size(), next() % 30)); break;
                        case 3: bytes.resize(at); break;
                    }
                    if (bytes.empty()) break;
                }
            }
            const Decoded d = run(codec.decode, bytes, limit);
            CHECK(d.out.size() <= limit);
            CHECK(d.result.consumed <= bytes.size());
            CHECK(d.result.complete == d.result.error.empty());
            complete += d.result.complete ? 1 : 0;
            stopped += d.result.complete ? 0 : 1;
        }
    }
    CHECK(stopped > 9000);   // most damage is noticed by the filter itself
    CHECK(complete > 0);     // though a changed byte can be as valid as the right one
}

TEST(filters_stop_at_their_limit) {
    const char* const tooLarge = "more data than minipdf is prepared to unpack from one stream";
    // 2000 bytes that say "128 times x" a thousand times over.
    std::string runs;
    for (int i = 0; i < 1000; ++i) runs += "\x81x";
    Decoded d = run(decodeRunLength, runs + "\x80", 1000);
    CHECK_EQ(d.result.error, std::string(tooLarge));
    CHECK(d.out.size() <= 1000 && d.out.size() > 800);
    CHECK(run(decodeRunLength, runs + "\x80", 128000).result.complete);

    // A megabyte of one byte is a few kilobytes of LZW.
    const std::string packed = pdfwriter::lzwEncode(std::string(1 << 20, 'x'));
    CHECK(packed.size() < 8000);
    d = run(kCodecs[3].decode, packed, 5000);
    CHECK_EQ(d.result.error, std::string(tooLarge));
    CHECK(d.out.size() <= 5000 && d.out.size() > 3000);
    CHECK(d.out == std::string(d.out.size(), 'x'));
    CHECK(run(kCodecs[3].decode, packed, 1 << 20).result.complete);

    d = run(decodeAscii85, std::string(1000, 'z') + "~>", 100);
    CHECK_EQ(d.result.error, std::string(tooLarge));
    CHECK_EQ(d.out.size(), size_t(100));
    d = run(decodeAscii85, "87cURD]i,\"Ebo7~>", 10);        // the last group counts too
    CHECK_EQ(d.result.error, std::string(tooLarge));
    CHECK_EQ(d.out, std::string("Hello Wo"));
    CHECK(run(decodeAscii85, "87cURD]i,\"Ebo7~>", 11).result.complete);
    d = run(decodeAsciiHex, std::string(1000, '7') + ">", 100);
    CHECK_EQ(d.result.error, std::string(tooLarge));
    CHECK_EQ(d.out.size(), size_t(100));
}

TEST(predictors_written_by_the_writer_are_undone) {
    const std::string data = noise(500, 81) + generate(900, 82) + runsOf(400, 83);
    struct Shape {
        int colors, bits, columns;
    };
    for (const Shape& shape : {Shape{1, 8, 7}, Shape{3, 8, 5}, Shape{4, 8, 16}, Shape{1, 16, 9}, Shape{3, 16, 4},
                               Shape{1, 4, 11}, Shape{3, 4, 6}, Shape{1, 2, 13}, Shape{3, 2, 5}, Shape{1, 1, 37},
                               Shape{4, 1, 9}}) {
        for (int predictor : {2, 10, 11, 12, 13, 14, 15}) {
            Filter f;
            f.predictor = predictor;
            f.colors = shape.colors;
            f.bitsPerComponent = shape.bits;
            f.columns = shape.columns;
            // Whole rows, and a last row that is cut short.
            for (size_t length : {f.rowBytes() * 20, f.rowBytes() * 20 + f.rowBytes() / 2}) {
                const std::string plain = data.substr(0, length);
                std::string stored = pdfwriter::applyPredictor(plain, f);
                CHECK(predictor == 10 || shape.bits * shape.colors * shape.columns < 16 || stored != plain);
                std::string error;
                CHECK(undoPredictor(stored, PredictorParams{predictor, shape.colors, shape.bits, shape.columns}, &error));
                if (stored != plain) {
                    testing::fail(__FILE__, __LINE__,
                                  "predictor " + std::to_string(predictor) + " with " + std::to_string(shape.colors) + " x " +
                                      std::to_string(shape.bits) + " bits x " + std::to_string(shape.columns));
                }
            }
        }
    }
    // The row-by-row choice uses more than one kind of row on mixed data.
    Filter rows;
    rows.predictor = 15;
    rows.columns = 20;
    const std::string stored = pdfwriter::applyPredictor(data, rows);
    std::string kinds;
    for (size_t at = 0; at < stored.size(); at += 21) kinds += static_cast<char>('0' + stored[at]);
    CHECK(kinds.find_first_not_of(kinds[0]) != std::string::npos);
    CHECK(kinds.find_first_not_of("01234") == std::string::npos);
}

TEST(pages_packed_with_each_filter_read_like_plain_ones) {
    const std::vector<std::string> plain = pageTexts(*Document::fromBytes(sample({})));
    CHECK_EQ(plain.size(), size_t(4));
    CHECK(contains(plain[1], "Page 2\nSome running text for page 2"));

    for (const char* list : {"hex", "a85", "rl", "lzw", "lzw:late", "flate", "flate:png", "flate:tiff", "lzw:png",
                             "lzw:tiff", "lzw:late:png", "a85,flate", "hex,lzw", "a85,rl", "rl,flate", "hex,a85",
                             "flate,flate", "lzw:tiff,flate:png", "a85,hex,rl,lzw:png,flate:tiff"}) {
        const std::vector<Filter> chain = filters(list);
        // On its own, with the length in an object of its own, and in a file
        // whose objects and cross-reference data are packed as well.
        for (int shape = 0; shape < 3; ++shape) {
            const std::string bytes = sample(chain, shape == 1   ? [](Writer& w) { w.indirectLength = true; }
                                                    : shape == 2 ? [](Writer& w) { w.layout.objectStreams = true; }
                                                                 : static_cast<void (*)(Writer&)>(nullptr));
            auto doc = Document::fromBytes(bytes);
            const bool same = pageTexts(*doc) == plain && doc->warnings().empty() && !doc->rebuilt();
            if (!same) testing::fail(__FILE__, __LINE__, std::string("content packed with ") + list + ", shape " + std::to_string(shape));
            PageContent c = interpretPage(*doc, 1);
            CHECK(c.damage.empty() && c.warnings.empty());
            // The filters the page says it is packed with: each one once.
            std::vector<std::string> names;
            for (const Filter& f : chain) {
                if (std::find(names.begin(), names.end(), f.name()) == names.end()) names.push_back(f.name());
            }
            CHECK(c.filters == names);
        }
    }

    // The same content in several streams, each packed its own way.
    RawPdf pdf;
    const int catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>");
    pdf.add("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf.add(std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents [4 0 R 5 0 R 6 0 R 7 0 R] "
                        "/Resources << /Font << ") + standardFonts() + ">> >> >>");
    pdf.addStream("", "BT /F1 12 Tf 72 700 Td (one) Tj ET", filters("lzw"));
    pdf.addStream("", "BT /F1 12 Tf 72 680 Td (two) Tj ET", filters("a85,flate"));
    pdf.addStream("", "BT /F1 12 Tf 72 660 Td (three) Tj ET");
    pdf.addStream("", "BT /F1 12 Tf 72 640 Td (four) Tj ET", filters("hex,rl"));
    auto doc = Document::fromBytes(pdf.build(catalog));
    PageContent c = interpretPage(*doc, 0);
    CHECK_EQ(extractText(c.list), std::string("one\ntwo\nthree\nfour\n"));
    CHECK_EQ(c.streams, 4);
    CHECK_EQ(c.filters.size(), size_t(5));
    CHECK(c.warnings.empty());
}

TEST(objects_and_cross_reference_data_packed_with_other_filters) {
    const std::vector<std::string> plain = pageTexts(*Document::fromBytes(sample({})));
    for (const char* list : {"lzw", "a85,lzw", "hex", "rl", "lzw:png", "a85,flate:tiff", "rl,hex,lzw"}) {
        Writer w;
        w.layout.objectStreams = true;
        w.layout.objectsPerStream = 5;
        w.layout.structureFilters = filters(list);
        // The predictors take rows of the cross-reference stream's seven bytes.
        for (Filter& f : w.layout.structureFilters) {
            if (f.predictor != 1) {
                f.colors = 1;
                f.columns = 7;
            }
        }
        w.filters = filters("lzw");
        w.setInfo("Filter sample", "test");
        for (int i = 1; i <= 4; ++i) {
            pdfwriter::Page& p = w.addPage();
            p.font("Helvetica-Bold", 20).text(72, 700, "Page " + std::to_string(i));
        }
        const std::string bytes = w.build();
        auto doc = Document::fromBytes(bytes);
        CHECK(!doc->rebuilt());
        CHECK(doc->warnings().empty());
        CHECK_EQ(doc->pageCount(), 4);
        CHECK(doc->packedObjects() >= 8);
        CHECK_EQ(doc->info("Title"), std::string("Filter sample"));
        CHECK_EQ(extractText(interpretPage(*doc, 3).list), std::string("Page 4\n"));

        // With the cross-reference stream gone, the objects are found by
        // reading through the file and unpacking the object streams.
        auto rebuilt = Document::fromBytes(pdfwriter::withoutTrailer(bytes));
        CHECK(rebuilt->rebuilt());
        CHECK_EQ(rebuilt->pageCount(), 4);
        CHECK_EQ(extractText(interpretPage(*rebuilt, 3).list), std::string("Page 4\n"));
    }
}

TEST(filter_names_and_settings_in_their_other_forms) {
    const std::string hello = kHello;
    // The short names.
    CHECK_EQ(textOf(onePageWith("/Filter /AHx", pdfwriter::asciiHexEncode(hello))), std::string("Hello\n"));
    CHECK_EQ(textOf(onePageWith("/Filter /A85", pdfwriter::ascii85Encode(hello))), std::string("Hello\n"));
    CHECK_EQ(textOf(onePageWith("/Filter /RL", pdfwriter::runLengthEncode(hello))), std::string("Hello\n"));
    CHECK_EQ(textOf(onePageWith("/Filter /LZW", pdfwriter::lzwEncode(hello))), std::string("Hello\n"));
    CHECK_EQ(textOf(onePageWith("/Filter [/A85 /Fl]", pdfwriter::ascii85Encode(pdfwriter::deflate(hello)))),
             std::string("Hello\n"));
    // A list of one.
    CHECK_EQ(textOf(onePageWith("/Filter [/ASCIIHexDecode]", pdfwriter::asciiHexEncode(hello))), std::string("Hello\n"));

    // Settings: /EarlyChange, as /DecodeParms or /DP, alone or in a list that
    // matches the filters one for one, with null where a filter has none.
    std::string content = hello;
    for (int i = 0; i < 300; ++i) content += "% line " + std::to_string(i * 7919) + " of padding\n";   // past 9-bit codes
    const std::string late = pdfwriter::lzwEncode(content, false);
    CHECK_EQ(textOf(onePageWith("/Filter /LZWDecode /DecodeParms << /EarlyChange 0 >>", late)), std::string("Hello\n"));
    CHECK_EQ(textOf(onePageWith("/Filter /LZWDecode /DP << /EarlyChange 0 >>", late)), std::string("Hello\n"));
    CHECK_EQ(textOf(onePageWith("/Filter [/ASCII85Decode /LZWDecode] /DecodeParms [null << /EarlyChange 0 >>]",
                                pdfwriter::ascii85Encode(late))),
             std::string("Hello\n"));
    // Read with the default instead, the data does not make sense, and that is said.
    const std::string wrong = textOf(onePageWith("/Filter /LZWDecode", late));
    CHECK(contains(wrong, "its LZW data is damaged "));

    // A predictor's settings belong to the filter they are listed with.
    Filter rows(Filter::Kind::Flate);
    rows.predictor = 12;
    rows.columns = 8;
    const std::string padded = hello + std::string((8 - hello.size() % 8) % 8, ' ');
    const std::string stored = pdfwriter::ascii85Encode(pdfwriter::deflate(pdfwriter::applyPredictor(padded, rows)));
    CHECK_EQ(textOf(onePageWith("/Filter [/ASCII85Decode /FlateDecode] /DecodeParms [null << /Predictor 12 /Columns 8 >>]", stored)),
             std::string("Hello\n"));
    // On the text filters a predictor means nothing and is left alone.
    CHECK_EQ(textOf(onePageWith("/Filter /ASCIIHexDecode /DecodeParms << /Predictor 12 /Columns 8 >>",
                                pdfwriter::asciiHexEncode(hello))),
             std::string("Hello\n"));
    // Settings that cannot be are an error, not a guess.
    CHECK_EQ(textOf(onePageWith("/Filter /LZWDecode /DecodeParms << /Predictor 7 >>", pdfwriter::lzwEncode(hello))),
             std::string("error: the data is stored with a predictor of an unknown kind"));

    // Filters that are still not read are named, also at the end of a list.
    CHECK_EQ(textOf(onePageWith("/Filter [/ASCII85Decode /DCTDecode]", pdfwriter::ascii85Encode(hello))),
             std::string("error: the data is packed with DCTDecode, which minipdf cannot read yet"));
}

TEST(damaged_packed_content_shows_what_it_can) {
    struct Case {
        const char* list;
        const char* what;   // how the damage is named
    };
    for (const Case& c : {Case{"hex", "its ASCIIHex data"}, Case{"a85", "its ASCII85 data"}, Case{"rl", "its run-length data"},
                          Case{"lzw", "its LZW data"}, Case{"lzw:png", "its LZW data"}, Case{"flate:tiff", "its compressed data"},
                          Case{"a85,flate", "its ASCII85 data"}, Case{"lzw,hex", "its LZW data"},
                          Case{"hex,rl,lzw", "its ASCIIHex data"}}) {
        const std::vector<Filter> chain = filters(c.list);
        const std::string good = sample(chain);
        const std::string sound = extractText(interpretPage(*Document::fromBytes(good), 1).list);
        const std::string label = std::string("content packed with ") + c.list;

        // The second half of the packed data missing, in a file that is
        // otherwise in order: the page shows the first part and says why
        // that is all.
        auto cut = Document::fromBytes(sample(chain, [](Writer& w) { w.shortContentPage = 1; }));
        CHECK(cut->warnings().empty());
        PageContent page = interpretPage(*cut, 1);
        const std::string partial = extractText(page.list);
        if (!page.error.empty() || !startsWith(page.damage, std::string(c.what) + " is damaged ") ||
            !contains(page.damage, " bytes in (") || !startsWith(partial, "Page 2\nSome running text") ||
            partial.size() >= sound.size()) {
            testing::fail(__FILE__, __LINE__, label + ", cut short: " + page.error + " / " + page.damage);
        }
        CHECK(!page.warnings.empty() && startsWith(page.warnings.front(), "the page is damaged: " + std::string(c.what)));
        CHECK_EQ(extractText(interpretPage(*cut, 0).list), extractText(interpretPage(*Document::fromBytes(good), 0).list));
        CHECK(interpretPage(*cut, 2).damage.empty());

        // The second half overwritten with other bytes: never taken for sound.
        const int contents = contentObject(good, 1);
        PageContent garbled = interpretPage(*Document::fromBytes(pdfwriter::corruptStream(good, contents)), 1);
        if (garbled.error.empty() && garbled.damage.empty()) testing::fail(__FILE__, __LINE__, label + ", overwritten: not noticed");
        if (garbled.error.empty()) CHECK(startsWith(extractText(garbled.list), "Page 2"));

        // Nothing but other bytes: the page cannot be shown, and says so.
        std::string bytes = good;
        const auto [from, to] = streamRange(bytes, contents);
        for (size_t i = from; i < to; ++i) bytes[i] = static_cast<char>(0xA5 ^ (i * 29));
        PageContent none = interpretPage(*Document::fromBytes(bytes), 1);
        if (none.error.empty() || !none.list.runs.empty()) testing::fail(__FILE__, __LINE__, label + ", all overwritten: shown");
    }

    // The messages in full, for one stream each.
    const std::string hello = kHello;
    CHECK_EQ(textOf(onePageWith("/Filter /ASCIIHexDecode", "42542zz")),
             std::string("error: nothing in its content could be read: its ASCIIHex data is damaged 5 bytes in (a character "
                         "that is not a hexadecimal digit)"));
    CHECK_EQ(textOf(onePageWith("/Filter /ASCIIHexDecode", "zz")),
             std::string("error: its content cannot be unpacked: its ASCIIHex data is damaged 0 bytes in (a character that "
                         "is not a hexadecimal digit)"));
    const std::string a85 = pdfwriter::ascii85Encode(hello);
    CHECK_EQ(textOf(onePageWith("/Filter /ASCII85Decode", a85.substr(0, a85.size() - 2))),
             std::string("Hello\ndamage: its ASCII85 data is damaged " + std::to_string(a85.size() - 2) +
                         " bytes in (the data ends before its end marker)"));
    const std::string rl = pdfwriter::runLengthEncode(hello);
    CHECK_EQ(textOf(onePageWith("/Filter /RunLengthDecode", rl.substr(0, rl.size() - 1))),
             std::string("Hello\ndamage: its run-length data is damaged " + std::to_string(rl.size() - 1) +
                         " bytes in (the data ends before its end marker)"));
    const std::string packed = pdfwriter::lzwEncode(hello);
    CHECK_EQ(textOf(onePageWith("/Filter /LZWDecode", packed.substr(0, packed.size() - 2))),
             std::string("Hello\ndamage: its LZW data is damaged " + std::to_string(packed.size() - 2) +
                         " bytes in (the data ends before its end marker)"));
    // In a list, the first filter to meet a problem is the one that is named.
    const std::string both = pdfwriter::ascii85Encode(pdfwriter::lzwEncode(hello));
    CHECK(contains(textOf(onePageWith("/Filter [/ASCII85Decode /LZWDecode]", both.substr(0, both.size() / 2))),
                   "its ASCII85 data is damaged "));
    const std::string inner = pdfwriter::lzwEncode(hello);
    CHECK(contains(textOf(onePageWith("/Filter [/ASCII85Decode /LZWDecode]",
                                      pdfwriter::ascii85Encode(inner.substr(0, inner.size() - 2)))),
                   "Hello\ndamage: its LZW data is damaged "));
}

TEST(script_with_packed_and_damaged_content) {
    const std::vector<Filter> chain = filters("a85,lzw:png");
    TempFile good("filters_good.pdf", sample(chain));
    ScriptResult r = script("open " + good.path + "; info; page 2; dump; text");
    CHECK(r.ok);
    CHECK(contains(r.out, " in the file, packed with ASCII85Decode, LZWDecode), "));
    CHECK(contains(r.out, "  warnings   none\n"));
    CHECK(contains(r.out, "Page 2\nSome running text for page 2"));

    // Cut short: shown as far as it goes, and the dump says what is wrong.
    TempFile cut("filters_cut.pdf", sample(chain, [](Writer& w) { w.shortContentPage = 1; }));
    r = script("open " + cut.path + "; page 2; dump; text");
    CHECK(r.ok);
    CHECK(contains(r.out, "  warnings   the page is damaged: its ASCII85 data is damaged "));
    CHECK(contains(r.out, "(the data ends before its end marker)"));
    CHECK(contains(r.out, "Page 2\nSome running text"));

    // Nothing but other bytes: the script stops with the reason.
    std::string bytes = sample(chain);
    const auto [from, to] = streamRange(bytes, contentObject(bytes, 1));
    for (size_t i = from; i < to; ++i) bytes[i] = static_cast<char>(0xA5 ^ (i * 29));
    TempFile garbled("filters_garbled.pdf", bytes);
    r = script("open " + garbled.path + "; page 1; text; page 2; text");
    CHECK(!r.ok);
    CHECK(contains(r.out, "Page 1\n"));
    CHECK(startsWith(r.error, "text: page 2 cannot be shown: its content cannot be unpacked: its ASCII85 data is damaged 0 bytes in ("));
}
