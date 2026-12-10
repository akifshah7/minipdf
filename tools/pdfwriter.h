#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "encoders.h"

// A small PDF writer for making test files, with the standard fonts. It
// writes either plain PDF 1.4, where everything can be read in a text editor,
// or what newer programs write: Flate-compressed content, and the objects and
// the cross-reference data packed into compressed streams (PDF 1.5). Streams
// can also be packed with any of the other filters, alone or chained.
// It is not part of the viewer.
namespace pdfwriter {

// PDF syntax for a number: no exponent, no trailing zeros.
std::string num(double v);
// A literal string with the characters that need it escaped.
std::string literal(const std::string& text);

// Locking a file with PDF's standard security handler and RC4, as programs
// did up to PDF 1.5: every string and every stream is encrypted with a key
// made from the user password and the file's own entries. A file with an
// empty user password opens without one being asked for; it is the owner
// password that the lock is about.
struct Lock {
    // 0 leaves the file open. 2 is the first form, with a 40-bit key; 3 the
    // second, with a key of 40 to 128 bits.
    int revision = 0;
    int keyBits = 40;
    std::string userPassword;
    std::string ownerPassword = "owner";
    int permissions = -4;  // /P: everything allowed
    // Write the encryption dictionary into the trailer instead of as an
    // object of its own, which is how most programs write it.
    bool direct = false;
};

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
    // When not empty, the object streams and the cross-reference stream are
    // packed with these filters instead, exactly as given.
    std::vector<Filter> structureFilters;
    // A mistake to make on purpose: added to every offset in the
    // cross-reference data.
    int offsetError = 0;
    Lock lock;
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
    // The same with the data packed by a list of filters (see pack()).
    int addStream(const std::string& dictEntries, const std::string& data, const std::vector<Filter>& filters);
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
// The second half of the object's stream data, or with `whole` all of it,
// overwritten with a fixed pattern, leaving the object and the length of its
// data as they were.
std::string corruptStream(const std::string& pdf, int number, bool whole = false);
// The number of the `nth` object (from 0) that starts with /Type /`type`, or 0.
int objectOfType(const std::string& pdf, const std::string& type, int nth = 0);

// A composite font, as most programs write the text of a page now: a Type0
// font that reads two bytes at a time as a CID, a CID font below it with the
// widths, and a map from the codes to text. Each of the three is an object of
// its own in the file, and so is the font descriptor.
struct CompositeFont {
    std::string baseFont;                 // e.g. "ABCDEF+Sample-Regular"
    std::string encoding = "/Identity-H"; // the value of /Encoding, as written; empty leaves it out
    std::string cidSubtype = "CIDFontType2";
    std::string cidEntries;               // more for the CID font: /DW, /W, ...
    int flags = 4;                        // of the font descriptor
    std::string descriptorEntries;        // more for the font descriptor
    std::string toUnicode;                // the text of a CMap; empty for a font without one
    bool descendant = true;               // false leaves /DescendantFonts out
    // A CMap of the font's own for /Encoding, in place of `encoding`: its
    // text, which is written as a stream, and the name it has. `cmapVertical`
    // puts /WMode 1 in the stream's dictionary.
    std::string cmap, cmapName;
    bool cmapVertical = false;
    // The CMap that one builds on, for /UseCMap in its dictionary: the text
    // of another CMap, written as a stream of its own, or with no text only
    // the name of a predefined one.
    std::string baseCMap, baseCMapName;
};

// An image for a page to draw: its samples as PDF stores them, row after
// row from the top, each row filled up to a whole byte.
struct Picture {
    int width = 0, height = 0;
    std::string colorSpace = "/DeviceRGB";  // the value of /ColorSpace, as written
    int bits = 8;                           // per component
    std::string samples;
    // What the samples are packed with, in the order of /Filter; none
    // leaves them as they are, or Flate-compressed when the pages' content is.
    std::vector<Filter> filters;
    std::string entries;                    // more for its dictionary: /Decode, /SMask, ...
};

// The samples of a picture from its pixels' components, one number from 0 to
// 255 for each: rows of `width` pixels of `components` each, packed to
// `bits` a component.
std::string packSamples(const std::vector<int>& values, int width, int components, int bits);

class Writer;

// A line of text with its place on the page, set before it is drawn, so that
// a page can draw its lines in another order than they are read in.
struct Line {
    std::string font = "Times-Roman";  // one of the 14 standard fonts
    double size = 10;
    double x = 0, y = 0;               // where it starts, in points from the bottom-left
    std::string text;
    // When greater than 0, the spaces between its words are widened so that
    // it ends at this x: one line of text set flush on both sides.
    double flushTo = 0;
    // Which column of the page it is in, counted from 1, or 0 for what lies
    // across the columns or apart from them.
    int column = 0;
};

// One page being written. Coordinates are in points from the bottom-left.
class Page {
public:
    // One of the 14 standard fonts by name. Text is then taken to be in
    // WinAnsiEncoding, or in the font's own for Symbol and ZapfDingbats.
    Page& font(const std::string& baseFont, double size);
    // A font made with Writer::addFont, by its resource name. Text widths
    // (for textRight, paragraph and the like) are still worked out as for
    // the last standard font chosen.
    Page& fontResource(const std::string& resourceName, double size);
    Page& color(double r, double g, double b);
    Page& text(double x, double y, const std::string& s);
    Page& textRight(double xRight, double y, const std::string& s);
    Page& textCentered(double xCentre, double y, const std::string& s);
    Page& textRotated(double x, double y, double degrees, const std::string& s);
    // Lines of at most `width`, `leading` apart, starting at (x, y). Returns
    // the y of the line after the last.
    double paragraph(double x, double y, double width, double leading, const std::string& s);
    // The text cut into lines of at most `width` in the current font, the
    // first of them shorter by `firstIndent`.
    std::vector<std::string> wrap(const std::string& s, double width, double firstIndent = 0) const;
    // Draws a line that was set beforehand, in its own font.
    Page& line(const Line& l);
    Page& raw(const std::string& operators);
    // An image made with Writer::addImage, by its resource name, filling
    // the box of this size whose bottom-left corner is at (x, y).
    Page& image(const std::string& resourceName, double x, double y, double width, double height);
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
    // A font of the caller's own making. `entries` is what follows
    // /Type /Font in its dictionary: /Subtype, /BaseFont, /Encoding, /Widths
    // and so on. `toUnicode`, when not empty, is the text of a CMap, written
    // as a stream that the font names as its /ToUnicode. Returns the
    // resource name ("F3") to choose the font by.
    std::string addFont(const std::string& entries, const std::string& toUnicode = "");
    // A composite font: its Type0 dictionary, CID font, descriptor and map.
    std::string addFont(const CompositeFont& font);
    // An object of its own for a font to refer to, such as a font
    // descriptor (`body` is what stands between "obj" and "endobj"), or a
    // stream, such as the font program a descriptor names as /FontFile2
    // (`dictEntries` goes next to /Length). The stream is Flate-compressed
    // when the pages' content is. Both return the text to put where the
    // reference goes, in the entries of a font or in a later object; it
    // becomes "N 0 R" when the file is built.
    std::string addObject(const std::string& body);
    std::string addStream(const std::string& dictEntries, const std::string& data);
    // A TrueType font program, for /FontFile2.
    std::string addFontFile(const std::string& fontBytes);
    // An image XObject. Returns the resource name ("Im1") to draw it by,
    // with Page::image or the operator Do. Its colour space and entries may
    // name objects from addObject and addStream.
    std::string addImage(const Picture& picture);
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
    // When not empty, the pages' content is packed with these filters
    // instead, in the order of /Filter (see pack()). Content packed with a
    // predictor is filled up with spaces to whole rows.
    std::vector<Filter> filters;
    // Leave out the second half of this page's packed content (pages count
    // from 0), as a program that stopped writing early does. The rest of the
    // file is sound and gives the length the data really has.
    int shortContentPage = -1;
    Layout layout;

    std::string build() const;
    bool save(const std::string& path) const;

private:
    friend class Page;
    std::string fontResource(const std::string& baseFont);

    std::vector<std::unique_ptr<Page>> pages_;
    struct FontEntry {
        std::string baseFont;  // of a standard font; empty for one from addFont
        std::string entries;   // the dictionary after /Type /Font
        std::string toUnicode;
        bool composite = false;
        CompositeFont parts;
    };
    std::vector<FontEntry> fonts_;  // resource F<n> is index n-1
    struct Extra {
        bool stream = false;
        std::string body;   // of an object, or the dictionary entries of a stream
        std::string data;
    };
    std::vector<Extra> extras_;
    std::vector<Picture> pictures_;  // resource Im<n> is index n-1
    std::string title_, author_;
};

// A page of an article, to try the reading order on: a running head in two
// pieces, a title, authors and an abstract across the page, sections of text
// in columns, and a foot. A figure as wide as the page may stand in the
// columns: the text is then set in columns above it and anew in columns
// under it.
struct Article {
    // The text lies between these, and the columns are this far apart.
    static constexpr double kLeft = 54, kRight = 558, kGutter = 18;
    std::string head, headRight;   // left and right at the top
    std::string title, authors, abstract;
    struct Section {
        std::string heading;
        std::vector<std::string> paragraphs;
    };
    std::vector<Section> sections;
    int columns = 2;
    bool flush = true;             // set flush on both sides, or ragged on the right
    std::string foot;              // centred under the columns
    double size = 10, leading = 12;
    // A figure across all columns: room for a picture from `figureTop` down
    // (0 for no figure), under it a label for each of its two halves and
    // then the caption, set across the page. Only the text is set here; the
    // picture is the caller's to draw.
    double figureTop = 0, figureHeight = 0;
    std::string panelLeft, panelRight, caption;
};

// The lines of such a page in the order they are read in, each with its
// place: the head, the title, authors and abstract, the columns one after
// the other, the foot. With a figure it is the columns above the figure,
// its labels and caption, the columns under it. Text that does not fit in
// the columns is left out. `page` is only asked how wide text is.
std::vector<Line> setArticle(Page& page, const Article& article);

// The orders a page can draw its lines in.
enum class DrawOrder {
    AsRead,
    AcrossColumns,     // from the top down, each row from left to right through all columns
    BottomUp,          // the reverse of the order it is read in
    LastColumnFirst,   // the columns from the last to the first, then what lies across them
    Shuffled           // in no order at all (always the same one)
};
std::vector<Line> inDrawOrder(std::vector<Line> lines, DrawOrder order);

}  // namespace pdfwriter
