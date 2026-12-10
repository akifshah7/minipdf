#include "pdf/document.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "base/inflate.h"
#include "base/rc4.h"
#include "base/utf8.h"
#include "pdf/crypt.h"
#include "pdf/error.h"
#include "pdf/filters.h"
#include "pdf/font.h"
#include "pdf/lexer.h"
#include "pdf/parser.h"
#include "pdf/repair.h"

namespace minipdf::pdf {

namespace {

const int kMaxObjects = 1 << 23;  // the largest object number PDF allows
const int kMaxPages = 2000000;
const size_t kMaxWarnings = 100;
const size_t kMaxUnpacked = size_t(1) << 28;          // bytes one stream may unpack to
const size_t kMaxObjectStreamBytes = size_t(24) << 20;  // unpacked object streams kept
const size_t kMaxObjectStreams = 64;
// How far into a file its header is looked for. PDF wants it at the start and
// readers allow 1024 bytes; a download saved with the server's response headers
// in front has a few thousand before it. Not the whole file, so that a file
// of another kind that merely holds a PDF somewhere is still refused.
const size_t kHeaderSearch = size_t(64) << 10;

std::string_view viewOf(const uint8_t* data, size_t size) {
    return std::string_view(reinterpret_cast<const char*>(data), size);
}

std::string plural(size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

}  // namespace

double Document::Page::shownWidth() const {
    return (rotate == 90 || rotate == 270 ? cropBox.height() : cropBox.width()) * userUnit;
}

double Document::Page::shownHeight() const {
    return (rotate == 90 || rotate == 270 ? cropBox.width() : cropBox.height()) * userUnit;
}

std::unique_ptr<Document> Document::open(const std::string& path) {
    std::string error;
    std::shared_ptr<FileData> file = FileData::open(path, &error);
    if (!file) throw PdfError(error);
    return std::unique_ptr<Document>(new Document(std::move(file)));
}

std::unique_ptr<Document> Document::fromBytes(std::string bytes) {
    return std::unique_ptr<Document>(new Document(FileData::fromBytes(std::move(bytes))));
}

Document::Document(std::shared_ptr<FileData> file) : file_(std::move(file)) {
    data_ = file_->data();
    size_ = file_->size();
    readHeader();
    std::string why;
    try {
        readXref();
        const Object& encrypt = trailer().get("Encrypt");
        if (!encrypt.isNull()) {
            encryptNum_ = encrypt.isRef() ? encrypt.asRef().num : 0;
            readEncryption(resolve(encrypt), trailer());
        }
    } catch (const NotSupported&) {
        throw;
    } catch (const PdfError& e) {
        why = e.what();
        rebuild(why);
    }
    if (!findCatalog() && !rebuilt_) {
        // The table reads, but what it says does not lead to the pages.
        why = catalog_.isDict() ? "it does not lead to the page tree" : "it does not lead to the document catalog";
        rebuild(why);
        findCatalog();
    }
    Object version = get(catalog_.asDict(), "Version");
    if (version.isName() && version.asName() > version_) version_ = version.asName();
    readPages();
    if (rebuilt_ && pages_.empty()) {
        throw PdfError("no pages were found in the file; its cross-reference data cannot be used (" + why + ")");
    }
    // A list of pages with no page behind it is not a document to show.
    size_t readable = 0;
    for (const Page& page : pages_) readable += page.error.empty() ? 1 : 0;
    if (!pages_.empty() && readable == 0) {
        const std::string none = pages_.size() == 1 ? "the one page the file lists is not in it"
                                                    : "none of the " + std::to_string(pages_.size()) +
                                                          " pages the file lists is in it";
        // What went wrong on the way says more than that nothing is left.
        if (rebuilt_) throw PdfError(none + "; its cross-reference data cannot be used (" + why + ")");
        throw PdfError(warnings_.empty() ? none : none + " (" + warnings_.front() + ")");
    }
}

Document::~Document() = default;

void Document::readEncryption(const Object& dict, const Dict& trailer) {
    const std::string locked = "the file is password-protected (encrypted)";
    if (!dict.isDict()) throw NotSupported(locked + ", and the dictionary that says how cannot be read");
    const Dict& d = dict.asDict();
    const Object filter = get(d, "Filter");
    if (!filter.isName("Standard")) {
        throw NotSupported(locked + " by " + (filter.isName() ? "/" + filter.asName() : std::string("something")) +
                           ", which is not the standard way and one minipdf cannot read");
    }
    // Versions 1 and 2 with revisions 2 and 3 are RC4, with a key of 40 bits
    // or, in version 2, up to 128. What came later (version 4 and 5, AES) is
    // not read yet.
    const int64_t version = get(d, "V").asInt(0), revision = get(d, "R").asInt(0);
    if ((version != 1 && version != 2) || (revision != 2 && revision != 3)) {
        throw NotSupported(locked + " in a way minipdf cannot read yet (/V " + std::to_string(version) + " /R " +
                           std::to_string(revision) + "; it reads RC4 encryption, /V 1 and 2)");
    }
    const int64_t bits = version == 1 || revision == 2 ? 40 : get(d, "Length").asInt(40);
    StandardSecurity s;
    s.revision = static_cast<int>(revision);
    s.owner = get(d, "O").asString();
    s.user = get(d, "U").asString();
    if (bits < 40 || bits > 128 || bits % 8 != 0 || s.owner.size() < 32 || s.user.size() < 32) {
        throw NotSupported(locked + ", and the dictionary that says how is damaged");
    }
    s.keyBytes = static_cast<int>(bits / 8);
    s.permissions = static_cast<int32_t>(static_cast<uint32_t>(get(d, "P").asInt(0)));
    const Object id = get(trailer, "ID");
    if (!id.asArray().empty()) s.fileId = resolve(id.asArray()[0]).asString();

    // The user password of most locked files is empty: they are locked
    // against changes, and open for anyone to read.
    if (!isUserPassword(s, "", fileKey_)) {
        fileKey_.clear();
        throw NotSupported(locked + " and needs a password to open, which minipdf cannot ask for yet");
    }
    encryption_ = "RC4 with a " + std::to_string(bits) + "-bit key; opened without a password";
}

Object Document::decrypted(const Object& o, std::string_view key) const {
    if (o.isString()) return Object::string(rc4(key, o.asString()));
    if (o.isArray()) {
        Array out;
        out.reserve(o.asArray().size());
        for (const Object& item : o.asArray()) out.push_back(decrypted(item, key));
        return Object::array(std::move(out));
    }
    if (o.isDict()) {
        Dict out;
        for (const auto& [name, value] : o.asDict().items()) out.set(name, decrypted(value, key));
        return Object::dict(std::move(out));
    }
    return o;
}

std::string Document::keyFor(int num, int gen) const {
    return fileKey_.empty() ? std::string() : objectKey(fileKey_, num, gen);
}

bool Document::findCatalog() {
    catalog_ = get(trailer(), "Root");
    const Object& pages = catalog_.asDict().get("Pages");
    return catalog_.isDict() && !isCatalog(pages) && resolve(pages).isDict();
}

// The catalog is where the page tree hangs from and no part of it. A tree
// that names it, as a kid or as its own top, leads back to where it began.
bool Document::isCatalog(const Object& ref) const {
    const Object& root = trailer().get("Root");
    return ref.isRef() && root.isRef() && ref.asRef().num == root.asRef().num;
}

const FileScan& Document::scan() {
    if (!scan_) scan_ = std::make_unique<FileScan>(scanFile(data_, size_, base_));
    return *scan_;
}

// An object stream, unpacked: the objects of a newer file are kept in these
// instead of on their own, so that they can be compressed together.
struct Document::PackedObjects {
    int num = 0;
    std::string storage;
    std::string_view data;                       // into the file, or into `storage`
    std::vector<std::pair<int, size_t>> index;   // each object's number and where it starts in `data`
    bool damaged = false;                        // `data` is not all of what the stream held

    // The object in the given place. Throws PdfError when it cannot be read.
    Object read(size_t slot) const {
        const size_t offset = index[slot].second;
        const std::string label = "object " + std::to_string(index[slot].first);
        if (offset >= data.size()) {
            throw PdfError(label + " is in the damaged part of object stream " + std::to_string(num));
        }
        Lexer lexer(reinterpret_cast<const uint8_t*>(data.data()), data.size(), offset);
        Parser parser(lexer);
        Object object = parser.parseObject();
        // An object that runs into the point of damage cannot be trusted to be whole.
        if (damaged && parser.peek(0).type == Tok::Eof) {
            throw PdfError(label + " is in the damaged part of object stream " + std::to_string(num));
        }
        return object;
    }
};

std::shared_ptr<const Document::PackedObjects> Document::unpackObjectStream(const Object& object, int num) {
    const std::string label = "object stream " + std::to_string(num);
    const Stream* stream = object.asStream();
    if (!stream) throw PdfError(label + " is missing from the file or damaged");
    const int64_t count = get(stream->dict, "N").asInt(-1), first = get(stream->dict, "First").asInt(-1);
    if (count < 0 || count > kMaxObjects || first < 0) {
        throw PdfError(label + " does not say how many objects it holds or where they start");
    }

    auto packed = std::make_shared<PackedObjects>();
    packed->num = num;
    std::string problem;
    packed->data = streamData(object, packed->storage, &problem);
    if (!problem.empty()) {
        packed->damaged = true;
        warn(label + ": " + problem + "; objects in it may be lost");
    }
    // Where the end of the file took the end of the data, the last object
    // that is there cannot be trusted to be whole either.
    if (stream->cutOff) packed->damaged = true;

    // The stream starts with a pair of numbers for each object: its number
    // and where it starts, counted from /First.
    const size_t headerSize = std::min(packed->data.size(), static_cast<size_t>(first));
    Lexer lexer(reinterpret_cast<const uint8_t*>(packed->data.data()), headerSize);
    for (int64_t i = 0; i < count; ++i) {
        const Token number = lexer.next(), offset = lexer.next();
        if (number.type != Tok::Int || offset.type != Tok::Int || number.i <= 0 || number.i > kMaxObjects ||
            offset.i < 0) {
            break;
        }
        packed->index.emplace_back(static_cast<int>(number.i), static_cast<size_t>(first) + static_cast<size_t>(offset.i));
    }
    return packed;
}

std::shared_ptr<const Document::PackedObjects> Document::objectStream(int num) {
    for (auto it = objectStreams_.begin(); it != objectStreams_.end(); ++it) {
        if (it->first != num) continue;
        objectStreams_.splice(objectStreams_.begin(), objectStreams_, it);
        return objectStreams_.front().second;
    }
    std::shared_ptr<const PackedObjects> packed;
    const size_t index = static_cast<size_t>(num);
    try {
        // An object stream is never itself inside an object stream.
        if (num <= 0 || index >= entries_.size() || !entries_[index].inUse || entries_[index].packed) {
            throw PdfError("object stream " + std::to_string(num) + " is missing from the file or damaged");
        }
        packed = unpackObjectStream(resolve(Object::ref({num, 0})), num);
    } catch (const PdfError& error) {
        warn(error.what());
        // Kept as an empty one, so that each object in it does not try again.
        auto empty = std::make_shared<PackedObjects>();
        empty->num = num;
        packed = empty;
    }
    objectStreams_.emplace_front(num, packed);
    objectStreamBytes_ += packed->storage.size();
    while (objectStreams_.size() > 1 &&
           (objectStreamBytes_ > kMaxObjectStreamBytes || objectStreams_.size() > kMaxObjectStreams)) {
        objectStreamBytes_ -= objectStreams_.back().second->storage.size();
        objectStreams_.pop_back();
    }
    return packed;
}

Object Document::readPackedObject(int streamNum, uint32_t slot, int num) {
    const std::shared_ptr<const PackedObjects> packed = objectStream(streamNum);
    if (packed->index.empty()) return {};  // the stream could not be read, which has been said
    size_t at = slot;
    if (at >= packed->index.size() || packed->index[at].first != num) {
        // Not in the place the table gives: anywhere in the stream will do.
        at = packed->index.size();
        for (size_t i = 0; i < packed->index.size(); ++i) {
            if (packed->index[i].first == num) at = i;
        }
        if (at == packed->index.size()) {
            throw PdfError("object " + std::to_string(num) + " is not in object stream " + std::to_string(streamNum) +
                           ", where the cross-reference data says it is");
        }
    }
    return packed->read(at);
}

int Document::packedObjects() const {
    int n = 0;
    for (const Entry& e : entries_) n += e.inUse && e.packed ? 1 : 0;
    return n;
}

void Document::rebuild(const std::string& why) {
    const FileScan& found = scan();
    entries_.clear();
    fonts_.clear();
    objectStreams_.clear();
    objectStreamBytes_ = 0;
    foundPages_.clear();
    warnings_.clear();  // they were about the table that is no longer used
    xrefSections_ = 0;
    rebuilt_ = true;
    offsetsChecked_ = true;

    // An encrypted file has to have its key before anything in it is read:
    // the object streams opened below are encrypted like any other stream.
    // The trailer names the encryption dictionary and holds a part of the
    // key. Where the trailer is lost with the end of the file, the dictionary
    // still shows that the file is encrypted, and nothing in it can be read.
    fileKey_.clear();
    encryption_.clear();
    encryptNum_ = 0;
    for (const FileScan::Found& f : found.objects) {
        if (found.trailers == 0 && f.kind == ObjectKind::Encryption) {
            throw NotSupported("the file is password-protected (encrypted), and the end of the file, which holds part of "
                               "what is needed to read it, is lost");
        }
    }
    Object encrypt = found.trailer.get("Encrypt");
    if (encrypt.isRef()) {
        encryptNum_ = encrypt.asRef().num;
        Object dict;
        for (const FileScan::Found& f : found.objects) {
            if (f.num != encryptNum_ || f.cutOff) continue;
            try {
                dict = readObjectAt(f.offset, f.num);
            } catch (const PdfError&) {
            }
        }
        readEncryption(dict, found.trailer);
    } else if (!encrypt.isNull()) {
        readEncryption(encrypt, found.trailer);
    }

    // Even packed, a file has no room for more objects than this.
    const size_t most = std::min<size_t>(kMaxObjects, 8 * size_ + 1024);
    // A later copy of an object replaces an earlier one, as in a file that
    // was updated by adding to its end.
    std::map<int, std::string> kept;  // objects whose earlier copy stays, and why
    std::map<int, Entry> before;      // the copy that the newest one replaced
    std::set<int> cut;                // objects whose only copy cannot be read whole
    auto place = [&](int num) -> Entry* {
        if (num <= 0 || static_cast<size_t>(num) > most) return nullptr;
        if (entries_.size() <= static_cast<size_t>(num)) entries_.resize(static_cast<size_t>(num) + 1);
        Entry& e = entries_[static_cast<size_t>(num)];
        if (e.inUse) before[num] = e;
        e = Entry{};
        e.known = e.inUse = true;
        kept.erase(num);
        cut.erase(num);
        return &e;
    };
    // Unless the later copy cannot be read whole, as the last object of an
    // update is when the end of the file is lost: the object is then as it
    // was before the update, which is more than the half of it that came.
    auto keepEarlier = [&](int num, const std::string& why) {
        if (num <= 0 || static_cast<size_t>(num) >= entries_.size()) return false;
        Entry& e = entries_[static_cast<size_t>(num)];
        if (!e.inUse) return false;
        e.earlier = true;
        kept[num] = why;
        return true;
    };
    // With no trailer to name them, the catalog and the document information
    // are known by what they hold, and the pages by saying they are pages.
    int catalog = 0, info = 0;
    std::vector<int> changedPages;
    auto note = [&](int num, ObjectKind kind) {
        if (kind == ObjectKind::Catalog) catalog = num;
        else if (kind == ObjectKind::Info) info = num;
        else if (kind == ObjectKind::Page) foundPages_.push_back(num);
        if (kind == ObjectKind::Page && before.count(num)) changedPages.push_back(num);
    };

    for (const FileScan::Found& f : found.objects) {
        // A cut-off object stream is still opened, for the objects in it that are whole.
        if (f.cutOff && f.kind != ObjectKind::ObjectStream && keepEarlier(f.num, "is cut off where the file ends")) {
            continue;
        }
        Entry* e = place(f.num);
        if (!e) continue;
        e->offset = f.offset;
        if (f.cutOff) cut.insert(f.num);
        note(f.num, f.kind);
        if (f.kind != ObjectKind::ObjectStream) continue;

        // The objects packed inside it are objects of the file like any other.
        std::shared_ptr<const PackedObjects> packed;
        try {
            packed = unpackObjectStream(readObjectAt(f.offset, f.num), f.num);
        } catch (const PdfError& error) {
            warn(error.what());
            continue;
        }
        for (size_t i = 0; i < packed->index.size(); ++i) {
            const int num = packed->index[i].first;
            if (num == f.num) continue;
            ObjectKind kind = ObjectKind::Other;
            bool whole = true;
            try {
                kind = kindOf(packed->read(i), false);
            } catch (const PdfError&) {
                whole = false;
            }
            if (!whole && keepEarlier(num, "is in the damaged part of object stream " + std::to_string(f.num))) continue;
            Entry* inside = place(num);
            if (!inside) continue;
            inside->packed = true;
            inside->offset = static_cast<size_t>(f.num);
            inside->index = static_cast<uint32_t>(i);
            // One that cannot be read will say so when something asks for it.
            if (whole) note(num, kind);
            else cut.insert(num);
        }
    }
    // Unpacking may have read objects through entries that a later copy then
    // replaced; nothing read so far is kept.
    size_t count = 0;
    for (Entry& e : entries_) {
        e.state = 0;
        e.object = Object();
        count += e.inUse ? 1 : 0;
    }
    objectStreams_.clear();
    objectStreamBytes_ = 0;

    // A page that an update changed, and whose new content the end of the
    // file cuts off, is whole only as it was before: the page goes back to
    // its earlier copy, which names the content it had then.
    for (int num : changedPages) {
        const size_t index = static_cast<size_t>(num);
        if (entries_[index].earlier || cut.count(num)) continue;
        const Object page = load(num);
        const Object named = page.asDict().get("Contents");
        int lost = named.isRef() && cut.count(named.asRef().num) ? named.asRef().num : 0;
        if (lost == 0) {
            const Object list = resolve(named);
            for (const Object& item : list.asArray()) {
                if (lost == 0 && item.isRef() && cut.count(item.asRef().num)) lost = item.asRef().num;
            }
        }
        if (lost == 0) continue;
        entries_[index] = before[num];
        entries_[index].state = 0;
        entries_[index].object = Object();
        entries_[index].earlier = true;
        kept[num] = "has content (object " + std::to_string(lost) + ") that is cut off where the file ends";
    }

    warnings_.insert(warnings_.begin(), "the cross-reference data cannot be used (" + why + "); found " +
                                            plural(count, "object", "objects") +
                                            " by reading through the file instead");
    for (const auto& [num, reason] : kept) {
        warn("object " + std::to_string(num) + ": its newest copy in the file " + reason +
             "; the copy before it is used");
    }

    // The trailer is put together from what the file's own trailers say and,
    // where they say nothing usable, from what the objects say they are.
    Dict trailer;
    trailer.set("Size", Object::integer(static_cast<int64_t>(entries_.size())));
    for (const auto& [key, value] : found.trailer.items()) {
        if (key != "Size" && key != "Prev" && key != "XRefStm") trailer.set(key, value);
    }
    if (catalog != 0 && !resolve(trailer.get("Root")).isDict()) trailer.set("Root", Object::ref({catalog, 0}));
    if (info != 0 && !resolve(trailer.get("Info")).isDict()) trailer.set("Info", Object::ref({info, 0}));
    trailer_ = Object::dict(std::move(trailer));
}

void Document::correctOffsets() {
    offsetsChecked_ = true;
    const FileScan& found = scan();

    // Where the newest copy of each object is.
    size_t top = entries_.size();
    for (const FileScan::Found& f : found.objects) top = std::max(top, static_cast<size_t>(f.num) + 1);
    std::vector<size_t> offsets(top, 0);
    for (const FileScan::Found& f : found.objects) offsets[static_cast<size_t>(f.num)] = f.offset;

    // The table stays in charge of every object that is where it says.
    size_t misplaced = 0, located = 0;
    for (size_t num = 1; num < entries_.size(); ++num) {
        Entry& e = entries_[num];
        // Packed objects have no place of their own to be wrong about.
        if (!e.inUse || e.packed || e.state == 2 || objectIsAt(data_, size_, e.offset, static_cast<int>(num))) continue;
        ++misplaced;
        if (offsets[num] == 0) continue;
        e.offset = offsets[num];
        ++located;
    }
    // Objects the table does not mention at all are taken from the file.
    size_t added = 0;
    entries_.resize(top);
    for (size_t num = 1; num < top; ++num) {
        Entry& e = entries_[num];
        if (e.known || offsets[num] == 0) continue;
        e.known = e.inUse = true;
        e.offset = offsets[num];
        ++added;
    }

    corrected_ = misplaced > 0 || added > 0;
    if (misplaced > 0) {
        std::string message = plural(misplaced, "object is", "objects are") +
                              " not where the cross-reference data says; ";
        if (located == misplaced) message += misplaced == 1 ? "found it" : "found all of them";
        else message += "found " + std::to_string(located) + " of them";
        warn(message + " by reading through the file");
    }
    if (added > 0) {
        warn(plural(added, "object is", "objects are") +
             " in the file but not in the cross-reference data; added from reading through the file");
    }
}

void Document::warn(const std::string& message) {
    if (warnings_.size() < kMaxWarnings) {
        warnings_.push_back(message);
    } else if (warnings_.size() == kMaxWarnings) {
        warnings_.push_back("(more warnings not listed)");
    }
}

bool Document::earlierCopyUsed(int num) const {
    return num > 0 && static_cast<size_t>(num) < entries_.size() && entries_[static_cast<size_t>(num)].earlier;
}

int Document::objectsInUse() const {
    int n = 0;
    for (const Entry& e : entries_) n += e.inUse ? 1 : 0;
    return n;
}

void Document::readHeader() {
    std::string_view head = viewOf(data_, std::min(size_, kHeaderSearch));
    size_t at = head.find("%PDF-");
    if (at == std::string_view::npos) throw PdfError("not a PDF file (no %PDF header)");
    base_ = at;
    for (size_t i = at + 5; i < head.size() && version_.size() < 8; ++i) {
        char c = head[i];
        if ((c < '0' || c > '9') && c != '.') break;
        version_ += c;
    }
}

size_t Document::findStartXref() const {
    const size_t tail = std::min<size_t>(size_, 2048);
    std::string_view end = viewOf(data_ + size_ - tail, tail);
    size_t at = end.rfind("startxref");
    if (at == std::string_view::npos) {
        throw PdfError("no startxref marker at the end of the file; it may be cut off");
    }
    Lexer lexer(data_, size_, size_ - tail + at + 9);
    Token t = lexer.next();
    if (t.type != Tok::Int || t.i < 0) throw PdfError("the startxref marker has no offset");
    return static_cast<size_t>(t.i);
}

void Document::readXref() {
    size_t pos = findStartXref();
    std::set<size_t> seen;
    for (;;) {
        if (pos > size_ || base_ > size_ - pos) throw PdfError("startxref points past the end of the file");
        pos += base_;
        if (!seen.insert(pos).second) {
            warn("the cross-reference sections loop back on themselves");
            break;
        }
        bool isStream = false;
        const Object trailer = readXrefSection(pos, &isStream);
        ++xrefSections_;
        if (trailer_.isNull()) {
            trailer_ = trailer;
            xrefOffset_ = pos - base_;
            xrefIsStream_ = isStream;
        }

        // A file written for old and new programs alike has a table for the
        // old ones and, named by /XRefStm, a stream that adds the objects
        // only new ones can read.
        const Object& extra = trailer.asDict().get("XRefStm");
        if (extra.isInt() && extra.asInt() >= 0 && static_cast<uint64_t>(extra.asInt()) < size_ - base_) {
            const size_t at = static_cast<size_t>(extra.asInt()) + base_;
            if (seen.insert(at).second) {
                readXrefSection(at);
                ++xrefSections_;
            }
        }
        const Object& prev = trailer.asDict().get("Prev");
        if (!prev.isInt() || prev.asInt() < 0) break;
        pos = static_cast<size_t>(prev.asInt());
    }
}

// Reads the cross-reference section at `pos`, a table or a stream, and
// returns its trailer. Entries that a newer section already set are kept.
Object Document::readXrefSection(size_t pos, bool* isStream) {
    Lexer lexer(data_, size_, pos);
    const Token t = lexer.next();
    if (t.isKeyword("xref")) return readXrefTable(lexer);
    if (t.type == Tok::Int && t.i > 0 && t.i <= kMaxObjects && objectIsAt(data_, size_, pos, static_cast<int>(t.i))) {
        if (isStream) *isStream = true;
        return readXrefStream(pos, static_cast<int>(t.i));
    }
    throw PdfError("there is no cross-reference table or stream where startxref points");
}

Object Document::readXrefTable(Lexer& lexer) {
    for (;;) {
        Token first = lexer.next();
        if (first.isKeyword("trailer")) break;
        Token count = lexer.next();
        if (first.type != Tok::Int || count.type != Tok::Int || first.i < 0 || count.i < 0 ||
            first.i + count.i > kMaxObjects) {
            throw PdfError("the cross-reference table is damaged");
        }
        const size_t start = static_cast<size_t>(first.i);
        const size_t n = static_cast<size_t>(count.i);
        // Entries and objects both take room in the file, so numbers the
        // file is too small to hold are damage, not something to
        // allocate for.
        if (n > size_ - std::min(size_, lexer.pos()) || start + n > size_ + 1) {
            throw PdfError("the cross-reference table is damaged");
        }
        if (entries_.size() < start + n) entries_.resize(start + n);
        for (size_t i = 0; i < n; ++i) {
            Token offset = lexer.next();
            Token generation = lexer.next();
            Token kind = lexer.next();
            if (offset.type != Tok::Int || generation.type != Tok::Int || kind.type != Tok::Keyword) {
                throw PdfError("the cross-reference table is damaged");
            }
            Entry& e = entries_[start + i];
            if (e.known) continue;  // a newer section already set it
            e.known = true;
            if (kind.text == "n" && offset.i > 0 && static_cast<uint64_t>(offset.i) < size_ - base_) {
                e.inUse = true;
                e.offset = static_cast<size_t>(offset.i) + base_;
            }
        }
    }

    Parser parser(lexer);
    Object trailer = parser.parseObject();
    if (!trailer.isDict()) throw PdfError("the trailer dictionary is missing");
    return trailer;
}

Object Document::readXrefStream(size_t pos, int num) {
    const Object object = readObjectAt(pos, num);
    const Stream* stream = object.asStream();
    if (!stream || !stream->dict.get("Type").isName("XRef")) {
        throw PdfError("there is no cross-reference table or stream where startxref points");
    }
    const Dict& dict = stream->dict;
    std::string storage, problem;
    const std::string_view data = streamData(object, storage, &problem);
    if (!problem.empty()) throw PdfError("the cross-reference stream cannot be unpacked: " + problem);

    // Each entry is three numbers, of the widths /W gives in bytes.
    const Array& widths = dict.get("W").asArray();
    size_t w[3] = {0, 0, 0};
    for (size_t i = 0; i < 3; ++i) {
        const int64_t width = i < widths.size() ? widths[i].asInt(-1) : -1;
        if (width < 0 || width > 8) throw PdfError("the cross-reference stream is damaged");
        w[i] = static_cast<size_t>(width);
    }
    const size_t rowSize = w[0] + w[1] + w[2];
    const int64_t size = dict.get("Size").asInt(-1);
    if (rowSize == 0 || size < 0 || size > kMaxObjects) throw PdfError("the cross-reference stream is damaged");

    // /Index gives the runs of object numbers the entries are for.
    std::vector<std::pair<int64_t, int64_t>> runs;
    const Array& index = dict.get("Index").asArray();
    for (size_t i = 0; i + 1 < index.size(); i += 2) runs.emplace_back(index[i].asInt(-1), index[i + 1].asInt(-1));
    if (index.empty()) runs.emplace_back(0, size);

    const uint8_t* row = reinterpret_cast<const uint8_t*>(data.data());
    size_t rowsLeft = data.size() / rowSize;
    auto field = [&](size_t at, size_t width) {
        uint64_t value = 0;
        for (size_t i = 0; i < width; ++i) value = (value << 8) | row[at + i];
        return value;
    };
    for (const auto& [first, count] : runs) {
        // The entries are in the unpacked data, and even packed objects take
        // room in the file: numbers past either are damage.
        if (first < 0 || count < 0 || first + count > kMaxObjects || static_cast<uint64_t>(count) > rowsLeft ||
            static_cast<uint64_t>(first + count) > 8 * static_cast<uint64_t>(size_) + 1024) {
            throw PdfError("the cross-reference stream is damaged");
        }
        const size_t start = static_cast<size_t>(first), n = static_cast<size_t>(count);
        if (entries_.size() < start + n) entries_.resize(start + n);
        for (size_t i = 0; i < n; ++i, row += rowSize, --rowsLeft) {
            Entry& e = entries_[start + i];
            if (e.known) continue;  // a newer section already set it
            e.known = true;
            const uint64_t kind = w[0] == 0 ? 1 : field(0, w[0]);
            const uint64_t second = field(w[0], w[1]), third = field(w[0] + w[1], w[2]);
            if (kind == 1 && second > 0 && second < size_ - base_) {
                e.inUse = true;
                e.offset = static_cast<size_t>(second) + base_;
            } else if (kind == 2 && second > 0 && second <= static_cast<uint64_t>(kMaxObjects) && third <= UINT32_MAX) {
                e.inUse = e.packed = true;
                e.offset = static_cast<size_t>(second);  // the object stream it is in
                e.index = static_cast<uint32_t>(third);
            }
        }
    }
    return Object::dict(trailerOf(dict));
}

const Object& Document::load(int num) {
    static const Object null;
    if (num <= 0 || static_cast<size_t>(num) >= entries_.size()) return null;
    // Reading an object can read others and can grow the table, so the entry
    // is looked up again after every step rather than kept by reference.
    const size_t index = static_cast<size_t>(num);
    if (!entries_[index].inUse) return null;
    if (entries_[index].state == 2) return entries_[index].object;
    if (entries_[index].state == 1) {
        warn("object " + std::to_string(num) + " needs itself to be read");
        return null;
    }
    entries_[index].state = 1;
    Object object;
    try {
        if (entries_[index].packed) {
            object = readPackedObject(static_cast<int>(entries_[index].offset), entries_[index].index, num);
        } else {
            // The first object that is not where the table says is the sign
            // to check the whole table against the file.
            if (!offsetsChecked_ && !objectIsAt(data_, size_, entries_[index].offset, num)) correctOffsets();
            object = readObjectAt(entries_[index].offset, num);
        }
    } catch (const PdfError& error) {
        warn(error.what());
    }
    Entry& e = entries_[index];
    e.object = std::move(object);
    e.state = 2;
    return e.object;
}

Object Document::readObjectAt(size_t offset, int num) {
    const std::string label = "object " + std::to_string(num);
    Lexer lexer(data_, size_, offset);
    Parser parser(lexer);
    Token number = parser.take();
    Token generation = parser.take();
    Token keyword = parser.take();
    if (number.type != Tok::Int || generation.type != Tok::Int || !keyword.isKeyword("obj") || number.i != num) {
        throw PdfError(label + " is not in the file: neither where the cross-reference data says nor anywhere else");
    }

    Object object = parser.parseObject();
    if (parser.peek(0).type == Tok::Eof) throw PdfError(label + " is cut off where the file ends");
    const bool isStream = object.isDict() && parser.peek(0).isKeyword("stream");
    // In an encrypted file every string and every stream is encrypted with
    // the key of the object it is in. The encryption dictionary and the
    // cross-reference streams are not: they are read before there is a key.
    std::string key;
    if (!fileKey_.empty() && num != encryptNum_ && !(isStream && object.asDict().get("Type").isName("XRef"))) {
        key = objectKey(fileKey_, num, static_cast<int>(generation.i));
        object = decrypted(object, key);
    }
    if (!isStream) return object;

    // The data starts after the end of line that follows "stream".
    size_t dataStart = parser.peek(0).end;
    if (dataStart < size_ && data_[dataStart] == '\r') ++dataStart;
    if (dataStart < size_ && data_[dataStart] == '\n') ++dataStart;

    Stream stream;
    stream.dict = object.asDict();
    stream.offset = dataStart;
    stream.key = key;
    bool byLength = false, ended = false;
    stream.length = findStreamEnd(data_, size_, dataStart, get(stream.dict, "Length"), &byLength, &ended) - dataStart;
    if (!ended) {
        stream.cutOff = true;
        warn(label + ": the stream is cut off where the file ends");
    } else if (!byLength) {
        warn(label + ": the stream's /Length is wrong; found its end by searching");
    }
    return Object::stream(std::move(stream));
}

Object Document::resolveOrWhy(const Object& o, std::string& why) {
    const size_t before = warnings_.size();
    Object resolved = resolve(o);
    // Reading an object that fails leaves a warning; the last is about the object itself.
    if (warnings_.size() > before && warnings_.back() != "(more warnings not listed)") why = warnings_.back();
    return resolved;
}

Object Document::resolve(const Object& o) {
    if (!o.isRef()) return o;
    Object current = o;
    for (int hops = 0; hops < 32 && current.isRef(); ++hops) current = load(current.asRef().num);
    return current.isRef() ? Object() : current;
}

bool Document::readRect(const Object& o, Rect& out) {
    Object array = resolve(o);
    const Array& items = array.asArray();
    if (items.size() != 4) return false;
    double v[4];
    for (size_t i = 0; i < 4; ++i) {
        Object n = resolve(items[i]);
        if (!n.isNumber() || !std::isfinite(n.asNumber()) || std::fabs(n.asNumber()) > 1e6) return false;
        v[i] = n.asNumber();
    }
    out = {std::min(v[0], v[2]), std::min(v[1], v[3]), std::max(v[0], v[2]), std::max(v[1], v[3])};
    return out.width() >= 1 && out.height() >= 1;
}

void Document::Inherited::takeFrom(const Dict& node) {
    if (node.has("Resources")) resources = node.get("Resources");
    if (node.has("MediaBox")) mediaBox = node.get("MediaBox");
    if (node.has("CropBox")) cropBox = node.get("CropBox");
    if (node.has("Rotate")) rotate = node.get("Rotate");
}

void Document::readPages() {
    const Object& root = catalog_.asDict().get("Pages");
    if (!isCatalog(root) && resolve(root).isDict()) {
        std::vector<bool> visited(entries_.size(), false);
        walkPages(root, Inherited{}, 0, visited);
    } else if (rebuilt_) {
        addLoosePages();
    }
}

// For a file that has lost its catalog or the top of its page tree, as one
// cut off before the end often has: the pages that are in the file, in the
// order they are stored, which is nearly always the reading order.
void Document::addLoosePages() {
    std::vector<bool> taken(entries_.size(), false);
    for (int num : foundPages_) {
        const size_t index = static_cast<size_t>(num);
        if (index >= taken.size() || taken[index] || static_cast<int>(pages_.size()) >= kMaxPages) continue;
        taken[index] = true;
        const Object ref = Object::ref({num, 0});
        const Object node = resolve(ref);
        if (!node.isDict() || !get(node.asDict(), "Type").isName("Page")) continue;

        // What the page would have inherited, from as much of the tree above
        // it as is still there.
        std::vector<Object> above;
        Object parent = get(node.asDict(), "Parent");
        for (int depth = 0; depth < 64 && parent.isDict(); ++depth) {
            above.push_back(parent);
            parent = get(parent.asDict(), "Parent");
        }
        Inherited inherited;
        for (auto it = above.rbegin(); it != above.rend(); ++it) inherited.takeFrom(it->asDict());
        inherited.takeFrom(node.asDict());
        addPage(ref, node, inherited);
    }
    if (!pages_.empty()) {
        warn("the list of pages is lost; showing the " + plural(pages_.size(), "page", "pages") +
             " found in the file, in the order they are stored");
    }
}

void Document::walkPages(const Object& nodeRef, Inherited inherited, int depth, std::vector<bool>& visited) {
    if (depth > 64) {
        warn("the page tree is nested too deeply; some pages were left out");
        return;
    }
    if (isCatalog(nodeRef)) {
        warn("the page tree lists the catalog (object " + std::to_string(nodeRef.asRef().num) +
             ") as one of its pages; it was ignored");
        return;
    }
    // Resolved first: reading the object can make the table grow.
    std::string why;
    Object node = resolveOrWhy(nodeRef, why);
    if (nodeRef.isRef() && nodeRef.asRef().num > 0 && static_cast<size_t>(nodeRef.asRef().num) < entries_.size()) {
        const size_t num = static_cast<size_t>(nodeRef.asRef().num);
        if (visited.size() < entries_.size()) visited.resize(entries_.size(), false);
        if (visited[num]) {
            warn("the page tree lists object " + std::to_string(num) + " twice; the repeat was ignored");
            return;
        }
        visited[num] = true;
    }
    if (!node.isDict()) {
        // A page that cannot be read keeps its place, so the pages after it
        // keep their numbers.
        addMissingPage(nodeRef, inherited, why);
        return;
    }
    const Dict& dict = node.asDict();
    inherited.takeFrom(dict);

    Object kids = get(dict, "Kids");
    if (kids.isArray() && !get(dict, "Type").isName("Page")) {
        for (const Object& kid : kids.asArray()) {
            if (static_cast<int>(pages_.size()) >= kMaxPages) return;
            walkPages(kid, inherited, depth + 1, visited);
        }
        return;
    }
    addPage(nodeRef, node, inherited);
}

void Document::addMissingPage(const Object& nodeRef, const Inherited& inherited, const std::string& why) {
    Page page;
    page.ref = nodeRef.asRef();
    // The size the page tree gives, or else the size of the page before, so
    // the message sits on a page like its neighbours.
    if (!readRect(inherited.mediaBox, page.mediaBox)) {
        page.mediaBox = pages_.empty() ? Rect{0, 0, 612, 792} : pages_.back().cropBox;
        page.rotate = pages_.empty() ? 0 : pages_.back().rotate;
    }
    page.cropBox = page.mediaBox;
    if (!why.empty()) page.error = "the page cannot be read: " + why;
    else if (nodeRef.isRef()) page.error = "the page (object " + std::to_string(page.ref.num) + ") is missing from the file or damaged";
    else page.error = "the page tree lists something here that is not a page";
    warn("page " + std::to_string(pages_.size() + 1) + " cannot be shown: " + page.error);
    pages_.push_back(std::move(page));
}

void Document::addPage(const Object& nodeRef, const Object& node, const Inherited& inherited) {
    Page page;
    page.ref = nodeRef.asRef();
    page.dict = node;
    page.resources = resolve(inherited.resources);
    const std::string label = "page " + std::to_string(pages_.size() + 1);

    if (!readRect(inherited.mediaBox, page.mediaBox)) {
        warn(label + " has no usable /MediaBox; assuming US Letter");
        page.mediaBox = {0, 0, 612, 792};
    }
    page.cropBox = page.mediaBox;
    Rect crop;
    if (readRect(inherited.cropBox, crop)) {
        crop = {std::max(crop.x0, page.mediaBox.x0), std::max(crop.y0, page.mediaBox.y0),
                std::min(crop.x1, page.mediaBox.x1), std::min(crop.y1, page.mediaBox.y1)};
        if (crop.width() >= 1 && crop.height() >= 1) page.cropBox = crop;
    }

    int64_t rotate = resolve(inherited.rotate).asInt(0);
    if (rotate % 90 != 0) {
        warn(label + ": /Rotate is not a multiple of 90; ignored");
        rotate = 0;
    }
    page.rotate = static_cast<int>(((rotate % 360) + 360) % 360);

    double unit = get(node.asDict(), "UserUnit").asNumber(1);
    if (std::isfinite(unit) && unit > 0 && unit <= 1000) page.userUnit = unit;
    pages_.push_back(std::move(page));
}

namespace {

enum class FilterKind { Unknown, Flate, Lzw, Ascii85, AsciiHex, RunLength };

// A filter by its name or the short form of it.
FilterKind filterKind(const Object& name) {
    if (name.isName("FlateDecode") || name.isName("Fl")) return FilterKind::Flate;
    if (name.isName("LZWDecode") || name.isName("LZW")) return FilterKind::Lzw;
    if (name.isName("ASCII85Decode") || name.isName("A85")) return FilterKind::Ascii85;
    if (name.isName("ASCIIHexDecode") || name.isName("AHx")) return FilterKind::AsciiHex;
    if (name.isName("RunLengthDecode") || name.isName("RL")) return FilterKind::RunLength;
    return FilterKind::Unknown;
}

}  // namespace

std::vector<std::string> Document::streamFilters(const Object& object) {
    std::vector<std::string> names;
    const Stream* stream = object.asStream();
    if (!stream) return names;
    const Object filter = get(stream->dict, "Filter");
    const size_t count = filter.isArray() ? filter.asArray().size() : (filter.isNull() ? 0 : 1);
    for (size_t i = 0; i < count; ++i) {
        const Object name = filter.isArray() ? resolve(filter.asArray()[i]) : filter;
        names.push_back(name.isName() ? name.asName() : std::string("an unnamed filter"));
    }
    return names;
}

std::string_view Document::storedData(const Object& object, std::string& storage) {
    const Stream* stream = object.asStream();
    if (!stream) return {};
    const std::string_view data = viewOf(data_ + stream->offset, stream->length);
    if (stream->key.empty()) return data;
    storage = rc4(stream->key, data);
    return storage;
}

std::string_view Document::streamData(const Object& object, std::string& storage, std::string* problem) {
    const Stream* stream = object.asStream();
    if (!stream) return {};
    // Encryption was the last thing done to the data, so it is undone first.
    std::string plain;
    std::string_view data = storedData(object, plain);

    // /Filter is one name or a list of them, undone in order; /DecodeParms
    // has the settings for each.
    const Object filter = get(stream->dict, "Filter");
    if (filter.isNull()) {
        if (stream->key.empty()) return data;
        storage = std::move(plain);
        return storage;
    }
    Object params = get(stream->dict, "DecodeParms");
    if (params.isNull()) params = get(stream->dict, "DP");
    const size_t count = filter.isArray() ? filter.asArray().size() : 1;
    // What is wrong with the data, from the first filter that met a problem.
    // The filters after it are still run on what came out, and what they
    // make of the cut-off end is not a second problem.
    std::string found;
    for (size_t i = 0; i < count; ++i) {
        const Object name = filter.isArray() ? resolve(filter.asArray()[i]) : filter;
        Object settings;
        if (params.isArray()) settings = i < params.asArray().size() ? resolve(params.asArray()[i]) : Object();
        else if (i == 0) settings = params;
        const Dict& dict = settings.asDict();

        std::string unpacked;
        const FilterKind kind = filterKind(name);
        if (kind == FilterKind::Unknown) {
            throw NotSupported("the data is packed with " + (name.isName() ? name.asName() : std::string("an unnamed filter")) +
                               ", which minipdf cannot read yet");
        }
        if (kind == FilterKind::Flate) {
            const InflateResult result =
                inflateZlib(reinterpret_cast<const uint8_t*>(data.data()), data.size(), unpacked, kMaxUnpacked);
            if (!result.complete) {
                if (found.empty()) {
                    found = "its compressed data is damaged " + std::to_string(result.consumed) + " bytes in (" + result.error + ")";
                }
            } else if (result.checksumPresent && !result.checksumOk && found.empty()) {
                found = "its compressed data does not match its checksum";
            }
        } else {
            DecodeResult result;
            const char* what = "";
            if (kind == FilterKind::Lzw) {
                what = "LZW";
                result = decodeLzw(data, get(dict, "EarlyChange").asInt(1) != 0, unpacked, kMaxUnpacked);
            } else if (kind == FilterKind::Ascii85) {
                what = "ASCII85";
                result = decodeAscii85(data, unpacked, kMaxUnpacked);
            } else if (kind == FilterKind::AsciiHex) {
                what = "ASCIIHex";
                result = decodeAsciiHex(data, unpacked, kMaxUnpacked);
            } else {
                what = "run-length";
                result = decodeRunLength(data, unpacked, kMaxUnpacked);
            }
            if (!result.complete && found.empty()) {
                found = std::string("its ") + what + " data is damaged " + std::to_string(result.consumed) + " bytes in (" +
                        result.error + ")";
            }
        }

        // Only the two compressing filters have predictors.
        if (kind == FilterKind::Flate || kind == FilterKind::Lzw) {
            PredictorParams predictor;
            predictor.predictor = static_cast<int>(std::clamp<int64_t>(get(dict, "Predictor").asInt(1), 0, 100));
            predictor.colors = static_cast<int>(std::clamp<int64_t>(get(dict, "Colors").asInt(1), 0, 1000));
            predictor.bitsPerComponent = static_cast<int>(std::clamp<int64_t>(get(dict, "BitsPerComponent").asInt(8), 0, 100));
            predictor.columns = static_cast<int>(std::clamp<int64_t>(get(dict, "Columns").asInt(1), 0, 1 << 30));
            std::string why;
            if (!undoPredictor(unpacked, predictor, &why)) throw PdfError("the data is stored with " + why);
        }

        storage = std::move(unpacked);
        data = storage;
    }
    if (!found.empty()) {
        if (!problem) throw PdfError(found);
        *problem = found;
    }
    return data;
}

Document::PageData Document::pageContent(int index, std::string& storage) {
    PageData out;
    if (index < 0 || index >= pageCount()) return out;
    if (!page(index).error.empty()) throw PdfError(page(index).error);

    auto describe = [](const Object& o) {
        return o.isRef() ? "object " + std::to_string(o.asRef().num) : std::string("an entry of the wrong kind");
    };
    // One stream's data, with what is wrong with it noted. A stream that
    // gives nothing at all is the page's content failing, not a gap in it.
    auto unpack = [&](const Object& stream, std::string& into, bool only) {
        std::string problem;
        const std::string_view data = streamData(stream, into, &problem);
        if (!problem.empty() && data.empty() && only) throw PdfError("its content cannot be unpacked: " + problem);
        if (!problem.empty()) out.problems.push_back(problem);
        if (stream.asStream()->cutOff) out.problems.push_back("its content is cut off where the file ends");
        out.storedBytes += stream.asStream()->length;
        ++out.streams;
        for (const std::string& name : streamFilters(stream)) {
            if (std::find(out.filters.begin(), out.filters.end(), name) == out.filters.end()) out.filters.push_back(name);
        }
        return data;
    };

    const Object& named = page(index).dict.asDict().get("Contents");
    auto earlier = [&](const Object& o) { return o.isRef() && earlierCopyUsed(o.asRef().num); };
    out.earlierVersion = earlierCopyUsed(page(index).ref.num) || earlier(named);
    if (named.isNull()) return out;  // a page may have no content: it is blank
    std::string why;
    Object contents = resolveOrWhy(named, why);
    if (contents.isStream()) {
        out.bytes = unpack(contents, storage, true);
        return out;
    }
    if (!contents.isArray()) {
        if (!why.empty()) throw PdfError("its content cannot be read: " + why);
        throw PdfError("its content (" + describe(named) + ") is missing from the file or damaged");
    }

    // Several streams read as one; a token never spans two of them.
    std::string joined;
    size_t missing = 0;
    std::string firstMissing;
    for (const Object& item : contents.asArray()) {
        out.earlierVersion = out.earlierVersion || earlier(item);
        Object part = resolve(item);
        if (!part.isStream()) {
            if (missing++ == 0) firstMissing = describe(item);
            continue;
        }
        std::string partStorage;
        joined += unpack(part, partStorage, false);
        joined += '\n';
        // Each part has its own limit; this is the one for all of them together.
        if (joined.size() > kMaxUnpacked) {
            out.problems.push_back("its content is larger than minipdf is prepared to unpack");
            break;
        }
    }
    if (missing > 0) {
        if (out.streams == 0) throw PdfError("its content is missing from the file or damaged");
        out.problems.push_back(plural(missing, "part", "parts") + " of " + std::to_string(contents.asArray().size()) +
                               " of its content (" + firstMissing + (missing > 1 ? " and others) are" : ") is") +
                               " missing from the file or damaged");
    }
    storage = std::move(joined);
    out.bytes = storage;
    return out;
}

std::shared_ptr<const Font> Document::font(const Object& fontObject) {
    if (!fontObject.isRef()) return loadFont(*this, fontObject);
    const int num = fontObject.asRef().num;
    auto found = fonts_.find(num);
    if (found != fonts_.end()) return found->second;
    std::shared_ptr<const Font> font = loadFont(*this, fontObject);
    fonts_[num] = font;
    return font;
}

std::string Document::info(std::string_view key) {
    Object info = get(trailer(), "Info");
    const Object value = get(info.asDict(), key);
    const std::string& s = value.asString();
    std::string out;
    if (s.size() >= 2 && static_cast<uint8_t>(s[0]) == 0xFE && static_cast<uint8_t>(s[1]) == 0xFF) {
        for (size_t i = 2; i + 1 < s.size(); i += 2) {
            char32_t c = (static_cast<uint8_t>(s[i]) << 8) | static_cast<uint8_t>(s[i + 1]);
            if (c >= 0xD800 && c < 0xDC00 && i + 3 < s.size()) {
                char32_t low = (static_cast<uint8_t>(s[i + 2]) << 8) | static_cast<uint8_t>(s[i + 3]);
                if (low >= 0xDC00 && low < 0xE000) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                    i += 2;
                }
            }
            appendUtf8(out, c);
        }
    } else {
        // PDFDocEncoding matches Latin-1 for everything a title usually holds.
        for (char ch : s) appendUtf8(out, static_cast<uint8_t>(ch));
    }
    return out;
}

}  // namespace minipdf::pdf
