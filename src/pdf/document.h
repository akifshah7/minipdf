#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/file.h"
#include "base/geometry.h"
#include "pdf/filters.h"
#include "pdf/object.h"

namespace minipdf::pdf {

struct Font;
struct Image;
struct FileScan;
class Lexer;

// An open PDF file: the cross-reference table, objects loaded on demand, and
// the list of pages.
//
// A damaged file is opened as far as it can be. When the cross-reference
// table is missing or cannot be read, the objects are found by reading
// through the file instead; when the table reads but an object is not where
// it says, the table is checked against the file once and corrected.
//
// Newer files keep most objects packed inside object streams and the
// cross-reference data in a stream as well, all Flate-compressed; those are
// read here too, and so are the two mixed in one file.
class Document {
public:
    struct Page {
        Ref ref;
        Object dict;
        Object resources;  // resolved; may be inherited from the page tree
        Rect mediaBox;
        Rect cropBox;      // the part of the page that is shown
        int rotate = 0;    // 0, 90, 180 or 270, clockwise
        double userUnit = 1;
        // Set when the page tree lists a page whose object cannot be read:
        // the page keeps its place in the document and says why it is empty.
        std::string error;

        // Size on screen at 100%, in points, after rotation.
        double shownWidth() const;
        double shownHeight() const;
    };

    // Both throw PdfError when the file cannot be opened as a PDF, and
    // NotSupported when it is a PDF of a kind minipdf cannot read yet.
    static std::unique_ptr<Document> open(const std::string& path);
    static std::unique_ptr<Document> fromBytes(std::string bytes);
    ~Document();

    const std::string& version() const { return version_; }
    size_t fileSize() const { return size_; }
    const Dict& trailer() const { return trailer_.asDict(); }
    int xrefSections() const { return xrefSections_; }
    // True when the cross-reference table could not be used and the objects
    // were found by reading through the file.
    bool rebuilt() const { return rebuilt_; }
    int objectSlots() const { return static_cast<int>(entries_.size()); }
    int objectsInUse() const;
    // How many of the objects in use are packed inside object streams.
    int packedObjects() const;
    // For a file that is encrypted: how, and that it opened without a
    // password. Empty for a file that is not.
    const std::string& encryption() const { return encryption_; }

    int pageCount() const { return static_cast<int>(pages_.size()); }
    const Page& page(int index) const { return pages_[static_cast<size_t>(index)]; }

    // Follows references until a direct object is reached. Null when the
    // reference points nowhere.
    Object resolve(const Object& o);
    Object get(const Dict& dict, std::string_view key) { return resolve(dict.get(key)); }

    // A stream's data with its filters undone: Flate, LZW, ASCII85, ASCIIHex
    // and RunLength, alone or one after another, with predictors. The view
    // points into the file or into `storage`. Throws NotSupported for a
    // filter that minipdf cannot read yet. When the packed data is damaged or
    // cut short, what could be unpacked before that point is returned and
    // `problem` says what is wrong; with no `problem` to fill, that is a
    // PdfError instead.
    std::string_view streamData(const Object& stream, std::string& storage, std::string* problem = nullptr);
    // A stream's data as the file stores it, with its filters still on; only
    // the encryption of a locked file is undone. The view points into the
    // file or into `storage`.
    std::string_view storedData(const Object& stream, std::string& storage);
    // The names of the stream's filters as the file gives them, in the order
    // they are undone.
    std::vector<std::string> streamFilters(const Object& stream);
    // The same filters with their settings, for undoFilters (pdf/filters.h);
    // or those of a /Filter entry and its /DecodeParms.
    std::vector<FilterStep> filterSteps(const Object& stream);
    std::vector<FilterStep> filterSteps(const Object& filter, const Object& params);

    // A page's content streams joined together.
    struct PageData {
        std::string_view bytes;             // into the file, or into the storage given
        int streams = 0;
        size_t storedBytes = 0;             // what the streams take up in the file
        std::vector<std::string> filters;   // the filters the streams are packed with
        std::vector<std::string> problems;  // why part of the content is missing or in doubt
        // The page or its content is read from an earlier copy in the file,
        // because the newest cannot be read whole (see earlierCopyUsed).
        bool earlierVersion = false;
    };
    // Throws PdfError when the content cannot be read at all. When only part
    // of it can, that part is returned with `problems` filled.
    PageData pageContent(int index, std::string& storage);

    // The font for a font dictionary or a reference to one, loaded once.
    std::shared_ptr<const Font> font(const Object& fontObject);
    // The image for an image XObject or a reference to one, loaded once:
    // what its dictionary says, not its data (pdf/image.h).
    std::shared_ptr<const Image> image(const Object& imageObject);
    // The file itself, for what reads from it later by itself.
    std::shared_ptr<const FileData> file() const { return file_; }

    // An entry of the document information dictionary as UTF-8.
    std::string info(std::string_view key);

    // True when the object is read from an earlier copy in the file because
    // its newest copy is cut off or in the damaged part of an object stream,
    // as the last objects of an update are when the end of the file is lost.
    bool earlierCopyUsed(int num) const;

    // For an update that is added to the end of the file (pdf/highlight.h).
    // The file as it is, with whatever comes before its header.
    std::string_view bytes() const { return {reinterpret_cast<const char*>(data_), size_}; }
    // Where the header is: every offset in the file counts from there.
    size_t headerOffset() const { return base_; }
    // The cross-reference section that the end of the file names: where it
    // starts, and whether it is a stream rather than a table.
    size_t xrefOffset() const { return xrefOffset_; }
    bool xrefIsStream() const { return xrefIsStream_; }
    // True when the cross-reference data is used as the file has it: it had
    // neither to be rebuilt nor to be corrected, so that an update can name
    // it as what came before.
    bool xrefAsWritten() const { return !rebuilt_ && !corrected_; }
    // The key that the strings and the stream of an object are encrypted
    // with. Empty for a file that is not locked.
    std::string keyFor(int num, int gen) const;

    // Problems that were worked around while reading.
    const std::vector<std::string>& warnings() const { return warnings_; }
    void warn(const std::string& message);

private:
    struct Entry {
        // Where the object starts in the file. For a packed object, the
        // number of the object stream it is in, and `index` is its place there.
        size_t offset = 0;
        uint32_t index = 0;
        bool known = false;   // set by some cross-reference section
        bool inUse = false;
        bool packed = false;  // kept inside an object stream
        // Not the newest copy in the file: that one cannot be read whole.
        bool earlier = false;
        uint8_t state = 0;    // 0 not loaded, 1 loading, 2 loaded
        Object object;
    };
    struct PackedObjects;
    struct Inherited {
        Object resources, mediaBox, cropBox, rotate;
        void takeFrom(const Dict& node);
    };

    explicit Document(std::shared_ptr<FileData> file);

    void readHeader();
    void readXref();
    Object readXrefSection(size_t pos, bool* isStream = nullptr);
    Object readXrefTable(Lexer& lexer);
    Object readXrefStream(size_t pos, int num);
    size_t findStartXref() const;
    bool findCatalog();
    // Reads the encryption dictionary and makes the file's key from the
    // empty user password. Throws NotSupported when the file cannot be
    // opened that way. `trailer` is where the file's /ID is.
    void readEncryption(const Object& dict, const Dict& trailer);
    Object decrypted(const Object& o, std::string_view key) const;
    bool isCatalog(const Object& ref) const;
    void readPages();
    void walkPages(const Object& node, Inherited inherited, int depth, std::vector<bool>& visited);
    void addPage(const Object& nodeRef, const Object& node, const Inherited& inherited);
    void addMissingPage(const Object& nodeRef, const Inherited& inherited, const std::string& why);
    // Like resolve; when reading the object failed, `why` gets the reason.
    Object resolveOrWhy(const Object& o, std::string& why);
    void addLoosePages();
    bool readRect(const Object& o, Rect& out);

    // Repair: see the class comment.
    const FileScan& scan();
    void rebuild(const std::string& why);
    void correctOffsets();

    const Object& load(int num);
    Object readObjectAt(size_t offset, int num);
    std::shared_ptr<const PackedObjects> objectStream(int num);
    std::shared_ptr<const PackedObjects> unpackObjectStream(const Object& stream, int num);
    Object readPackedObject(int streamNum, uint32_t slot, int num);

    std::shared_ptr<FileData> file_;
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    size_t base_ = 0;  // where "%PDF-" is; file offsets count from here
    std::string version_;
    std::vector<Entry> entries_;
    int xrefSections_ = 0;
    bool rebuilt_ = false;
    bool offsetsChecked_ = false;  // the table has been checked against the file
    bool corrected_ = false;       // and was wrong
    size_t xrefOffset_ = 0;
    bool xrefIsStream_ = false;
    std::unique_ptr<FileScan> scan_;
    std::vector<int> foundPages_;  // after a rebuild: the page objects, in file order
    // Unpacked object streams, most recently used first.
    std::list<std::pair<int, std::shared_ptr<const PackedObjects>>> objectStreams_;
    size_t objectStreamBytes_ = 0;
    Object trailer_;
    std::string fileKey_;     // of an encrypted file; empty for one that is not
    int encryptNum_ = 0;      // the encryption dictionary's own object: its strings are not encrypted
    std::string encryption_;
    Object catalog_;
    std::vector<Page> pages_;
    std::map<int, std::shared_ptr<const Font>> fonts_;
    std::map<int, std::shared_ptr<const Image>> images_;
    std::vector<std::string> warnings_;
};

}  // namespace minipdf::pdf
