#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace minipdf::pdf {

// The stream filters besides Flate (which is in base/inflate): the two that
// write binary data as text, ASCIIHexDecode and ASCII85Decode, and the two
// older ways of compressing, RunLengthDecode and LZWDecode.

struct DecodeResult {
    // The data ran to its end marker with nothing wrong on the way and
    // nothing but white space after it. When false, what was unpacked before
    // the problem has been appended all the same, and `error` says what the
    // problem was.
    bool complete = false;
    size_t consumed = 0;  // bytes of input used
    std::string error;
};

// Each appends to `out`, never throws, and stops with an error once more
// than `maxOutput` bytes have come out. Bytes are appended only when they are
// certain: a group of characters or a code that the end of the data cuts
// into is left out, so what comes out of data that was cut short is exactly
// the start of what was packed.

// Two hexadecimal digits for each byte, ended by ">".
DecodeResult decodeAsciiHex(std::string_view data, std::string& out, size_t maxOutput);
// Five characters from "!" to "u" for each four bytes, ended by "~>".
DecodeResult decodeAscii85(std::string_view data, std::string& out, size_t maxOutput);
// Runs of a repeated byte and of bytes as they are, ended by the byte 128.
DecodeResult decodeRunLength(std::string_view data, std::string& out, size_t maxOutput);
// Codes of 9 to 12 bits for sequences of bytes seen before. `earlyChange` is
// the /EarlyChange setting: true, as nearly all files have it, when the codes
// grow one code sooner than they would need to.
DecodeResult decodeLzw(std::string_view data, bool earlyChange, std::string& out, size_t maxOutput);

// The parameters of a predictor, from a stream's /DecodeParms.
struct PredictorParams {
    int predictor = 1;  // 1 none, 2 TIFF, 10 and up PNG
    int colors = 1;
    int bitsPerComponent = 8;
    int columns = 1;
};

// Undoes a predictor in place: Flate and LZW data is often stored as the
// difference between each row and the one above it, or between each sample
// and the one to its left. Returns false, with the reason, for settings that
// are invalid; the data is then unchanged.
bool undoPredictor(std::string& data, const PredictorParams& params, std::string* error);

// One of a stream's filters with its settings, as its dictionary gives them
// (Document::filterSteps): what it takes to unpack the data later, with
// nothing more to look up in the file.
enum class FilterKind { Unknown, Flate, Lzw, Ascii85, AsciiHex, RunLength };
struct FilterStep {
    FilterKind kind = FilterKind::Unknown;
    std::string name;            // as the file names it
    bool earlyChange = true;     // of LZW
    PredictorParams predictor;   // of Flate and LZW
};

// How many bytes one stream may unpack to.
const size_t kMaxUnpacked = size_t(1) << 28;

// Undoes a stream's filters in order. The view points into `data` when
// there is nothing to undo, and into `storage` otherwise. When the packed
// data is damaged or cut short, what could be unpacked before that point is
// returned and `problem` says what is wrong: the first filter's problem,
// since the ones after it run on what the damaged one gave. Throws
// NotSupported at a filter that minipdf cannot read, and PdfError for a
// predictor whose settings are invalid.
std::string_view undoFilters(std::string_view data, const std::vector<FilterStep>& steps, std::string& storage,
                             std::string& problem);

}  // namespace minipdf::pdf
