#pragma once

#include <stdexcept>
#include <string>

namespace minipdf::pdf {

// A problem that stops a document, object or page from being read. The message
// is written for the person using the viewer.
struct PdfError : std::runtime_error {
    explicit PdfError(const std::string& what) : std::runtime_error(what) {}
};

// The file is sound but uses a part of PDF that minipdf cannot read yet.
// Repairing the file would not help, so nothing tries to.
struct NotSupported : PdfError {
    explicit NotSupported(const std::string& what) : PdfError(what) {}
};

}  // namespace minipdf::pdf
