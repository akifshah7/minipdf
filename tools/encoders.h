#pragma once

#include <string>
#include <vector>

// The stream filters in the writing direction, for the test writer: the
// viewer's decoders are tested against what these produce (and against data
// from other programs, see tests/filter_vectors.h). Flate is in deflate.h.
namespace pdfwriter {

// Two hexadecimal digits a byte, in lines of 64, ended by ">".
std::string asciiHexEncode(const std::string& data);
// Five characters for four bytes ("z" for four zero bytes), in lines of 75,
// ended by "~>".
std::string ascii85Encode(const std::string& data);
// Runs of a repeated byte and stretches of bytes as they are, ended by 128.
std::string runLengthEncode(const std::string& data);
// LZW as PDF and TIFF have it: codes of 9 to 12 bits, high bits first, a
// clear code at the start and whenever the table fills, and an end code.
// `earlyChange` is PDF's /EarlyChange: the default of 1 when true. With
// `clearWhenFull` off the table is left full for the rest of the data, as
// some programs write it.
std::string lzwEncode(const std::string& data, bool earlyChange = true, bool clearWhenFull = true);

// One step of packing a stream: a filter and, for Flate and LZW, the
// predictor applied to the data before it.
struct Filter {
    enum class Kind { Flate, Lzw, Ascii85, AsciiHex, RunLength };
    Kind kind = Kind::Flate;
    // 1 none; 2 TIFF (each sample as its difference from the one to its
    // left); 10 to 14 one PNG filter for every row (none, left, up, average,
    // Paeth); 15 PNG with the filter chosen row by row.
    int predictor = 1;
    int colors = 1, bitsPerComponent = 8, columns = 1;
    bool earlyChange = true;  // LZW only

    Filter() = default;
    Filter(Kind k) : kind(k) {}
    // Bytes in a row of the predictor.
    size_t rowBytes() const;
    // The name PDF gives the filter, e.g. "FlateDecode".
    const char* name() const;
};

// The data with the predictor of `filter` applied: what its decoder has to
// come out with before the predictor is undone. A last row that is not
// whole is predicted as far as it goes.
std::string applyPredictor(const std::string& data, const Filter& filter);

struct PackedStream {
    std::string data;     // what goes between stream and endstream
    std::string entries;  // "/Filter ... /DecodeParms ..." for the dictionary; empty with no filters
};

// Packs data with a list of filters. The list is in the order of /Filter,
// which is the order a reader undoes them in, so the last one is applied to
// the data first: {Ascii85, Flate} compresses and then writes that as text.
PackedStream pack(const std::string& data, const std::vector<Filter>& filters);

// A list of filters from text such as "a85,flate" or "lzw:tiff". The names
// are flate, lzw, a85, hex and rl. flate and lzw take a predictor after a
// colon, png or tiff, and lzw also takes late for /EarlyChange 0. Returns
// false with the reason when the text is not such a list.
bool parseFilters(const std::string& text, std::vector<Filter>& out, std::string* error);

}  // namespace pdfwriter
