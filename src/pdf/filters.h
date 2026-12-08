#pragma once

#include <string>

namespace minipdf::pdf {

// The parameters of a predictor, from a stream's /DecodeParms.
struct PredictorParams {
    int predictor = 1;  // 1 none, 2 TIFF, 10 and up PNG
    int colors = 1;
    int bitsPerComponent = 8;
    int columns = 1;
};

// Undoes a predictor in place: Flate data is often stored as the difference
// between each row and the one above it. Returns false, with the reason, for
// settings that are invalid or not handled; the data is then unchanged.
// `notHandled` tells the two apart: true for sound settings that minipdf
// cannot read yet.
bool undoPredictor(std::string& data, const PredictorParams& params, std::string* error, bool* notHandled = nullptr);

}  // namespace minipdf::pdf
