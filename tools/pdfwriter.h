#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

// A small PDF writer for making test files, with the standard fonts. It
// writes either plain PDF 1.4, where everything can be read in a text editor,
// or what newer programs write: Flate-compressed content, and the objects and
// the cross-reference data packed into compressed streams (PDF 1.5).
// It is not part of the viewer.
namespace pdfwriter {

// PDF syntax for a number: no exponent, no trailing zeros.
std::string num(double v);
// A literal string with the characters that need it escaped.
std::string literal(const std::string& text);

// How the objects are laid out in the file.
struct Layout {
    // PDF 1.5: every object that is not a stream goes into an object stream,
    // and a cross-reference stream takes the place of the table and trailer.
    bool objectStreams = false;
    // An object stream is written each time this many objects have gathered,
    // at that point in the file, and one more at the end for the rest.
    int objectsPerStream = 100;
    // Flate-compress the object streams and the cross-reference stream (the
    // latter with a PNG predictor, as most programs write it).
    bool compressStructure = true;
    // A mistake to make on purpose: added to every offset in the
    // cross-reference data.
    int offsetError = 0;
};

// The lowest level: numbered objects, the cross-reference data and the
// trailer, with the byte offsets worked out. Tests use it to build files with
// particular structure, including broken ones.
class RawPdf {
public:
    int reserve();                                // an object number to fill in later
    void define(int number, std::string body);
    int add(std::string body);
    // `dictEntries` goes inside << >> next to /Length. With `flate`, the data
    // is compressed and /Filter /FlateDecode added.
    int addStream(const std::string& dictEntries, const std::string& data, bool flate = false);
    int count() const { return static_cast<int>(bodies_.size()); }

    std::string build(int root, const std::string& trailerEntries = "", const Layout& layout = Layout()) const;

private:
    std::vector<std::string> bodies_;
};

// Damage to a finished file, for seeing how the viewer copes. Each takes the
// bytes of a sound file from this writer and returns the damaged bytes.

// Where "N 0 obj" starts, and where the object ends after "endobj".
size_t objectStart(const std::string& pdf, int number);
size_t objectEnd(const std::string& pdf, int number);
// Every offset in the cross-reference table moved by `by` bytes.
std::string shiftOffsets(const std::string& pdf, int by);
// The file ends half way through the object.
std::string cutOffInside(const std::string& pdf, int number);
// The cross-reference table or stream, the trailer and startxref removed.
std::string withoutTrailer(const std::string& pdf);
// The object overwritten with zero bytes, as a hole in a download is.
std::string blankOut(const std::string& pdf, int number);
// The second half of the object's stream data overwritten with a fixed
// pattern, leaving the object and the length of its data as they were.
std::string corruptStream(const std::string& pdf, int number);
// The number of the `nth` object (from 0) that starts with /Type /`type`, or 0.
int objectOfType(const std::string& pdf, const std::string& type, int nth = 0);

class Writer;

// One page being written. Coordinates are in points from the bottom-left.
class Page {
public:
    Page& font(const std::string& baseFont, double size);
    Page& color(double r, double g, double b);
    Page& text(double x, double y, const std::string& s);
    Page& textRight(double xRight, double y, const std::string& s);
    Page& textCentered(double xCentre, double y, const std::string& s);
    Page& textRotated(double x, double y, double degrees, const std::string& s);
    // Lines of at most `width`, `leading` apart, starting at (x, y). Returns
    // the y of the line after the last.
    double paragraph(double x, double y, double width, double leading, const std::string& s);
    Page& raw(const std::string& operators);
    Page& rotate(int degrees);
    Page& cropBox(double x0, double y0, double x1, double y1);

    // Width of a string in the current font, in points.
    double textWidth(const std::string& s) const;
    // The resource name (e.g. "F1") of the current font, for raw operators.
    std::string fontName() const { return fontName_; }

    double width() const { return width_; }
    double height() const { return height_; }

private:
    friend class Writer;
    Page(Writer& writer, double width, double height) : writer_(writer), width_(width), height_(height) {}
    std::string setup();

    Writer& writer_;
    double width_, height_;
    int rotate_ = 0;
    std::string cropBox_;
    std::string content_;
    std::string baseFont_ = "Helvetica";
    std::string fontName_;
    double size_ = 12;
    std::string color_ = "0 0 0";
    std::string emittedColor_ = "0 0 0";
};

class Writer {
public:
    Writer();
    ~Writer();

    Page& addPage(double width = 612, double height = 792);
    void setInfo(const std::string& title, const std::string& author);

    // Put each page's content length in a separate object.
    bool indirectLength = false;
    // Group pages under intermediate page-tree nodes of this many pages, with
    // /MediaBox and /Resources inherited from the node. 0 writes a flat tree.
    int pagesPerNode = 0;
    // Write each page's object before its content instead of after it, as
    // some programs do. It decides what is left of a page when a file is cut
    // off inside it.
    bool pageObjectFirst = false;
    // Flate-compress the pages' content.
    bool flate = false;
    Layout layout;

    std::string build() const;
    bool save(const std::string& path) const;

private:
    friend class Page;
    std::string fontResource(const std::string& baseFont);

    std::vector<std::unique_ptr<Page>> pages_;
    std::vector<std::string> fonts_;  // base font names; resource F<n> is index n-1
    std::string title_, author_;
};

}  // namespace pdfwriter
