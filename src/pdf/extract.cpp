#include "pdf/extract.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "pdf/error.h"
#include "pdf/write.h"

namespace minipdf::pdf {

namespace {

// The objects of the new file are numbered in the order they are written:
// the catalog, the one node of the page tree, the pages, and then whatever
// the pages refer to, in the order it is come upon.
const int kCatalog = 1;
const int kPageTree = 2;
const int kFirstPage = 3;

// What an object of the source file is to the new one.
const int kNotSeen = 0;
const int kLeftOut = -1;  // a page that was not taken, or part of the old page tree
const int kMissing = -2;  // not in the source file, or not readable

class Copier {
public:
    Copier(Document& doc, const std::vector<int>& pages, Extract& out) : doc_(doc), pages_(pages), out_(out) {}

    void run() {
        const int slots = doc_.objectSlots();
        newNumber_.assign(static_cast<size_t>(slots), kNotSeen);
        auto mark = [&](int num, int as) {
            if (num > 0 && num < slots) newNumber_[static_cast<size_t>(num)] = as;
        };
        // Every other page of the document is left out wherever one of the
        // copied pages names it, and so is the catalog: through either, a
        // link to page 80 would bring the whole document along.
        for (int i = 0; i < doc_.pageCount(); ++i) mark(doc_.page(i).ref.num, kLeftOut);
        mark(doc_.trailer().get("Root").asRef().num, kLeftOut);
        for (size_t i = 0; i < pages_.size(); ++i) {
            const Document::Page& page = doc_.page(pages_[i]);
            if (!page.error.empty() || !page.dict.isDict()) {
                throw PdfError("page " + std::to_string(pages_[i] + 1) + " cannot be copied: " +
                               (page.error.empty() ? std::string("it has no page object") : page.error));
            }
            mark(page.ref.num, kFirstPage + static_cast<int>(i));
        }
        nextNumber_ = kFirstPage + static_cast<int>(pages_.size());

        out_.bytes = "%PDF-" + version() + "\n%\xE2\xE3\xCF\xD3\n";
        std::string kids;
        for (size_t i = 0; i < pages_.size(); ++i) {
            kids += (i ? " " : "") + std::to_string(kFirstPage + static_cast<int>(i)) + " 0 R";
        }
        writeObject(kCatalog, "<< /Type /Catalog /Pages " + std::to_string(kPageTree) + " 0 R >>");
        writeObject(kPageTree, "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pages_.size()) + " >>");
        for (size_t i = 0; i < pages_.size(); ++i) {
            writeObject(kFirstPage + static_cast<int>(i), pageText(doc_.page(pages_[i])));
        }

        // The document information (title, author) goes along.
        std::string info;
        const Object named = doc_.trailer().get("Info");
        if (doc_.resolve(named).isDict()) {
            if (named.isRef()) {
                info = valueText(named);
            } else {
                info = std::to_string(nextNumber_++) + " 0 R";
                pending_.push_back(named);
            }
        }

        // Writing an object can add more to the end of the list.
        for (size_t i = 0; i < pending_.size(); ++i) {
            const Object object = pending_[i];
            const int number = kFirstPage + static_cast<int>(pages_.size() + i);
            if (object.isStream()) writeObject(number, streamText(object));
            else writeObject(number, valueText(object));
        }

        const size_t xref = out_.bytes.size();
        out_.bytes += "xref\n0 " + std::to_string(offsets_.size() + 1) + "\n0000000000 65535 f \n";
        for (size_t offset : offsets_) {
            char row[32];
            std::snprintf(row, sizeof row, "%010zu 00000 n \n", offset);
            out_.bytes += row;
        }
        out_.bytes += "trailer\n<< /Size " + std::to_string(offsets_.size() + 1) + " /Root " + std::to_string(kCatalog) + " 0 R";
        if (!info.empty() && info != "null") out_.bytes += " /Info " + info;
        out_.bytes += " >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
        out_.objects = static_cast<int>(offsets_.size());
    }

private:
    // The version the source file states, in its header or, later than that,
    // in its catalog.
    std::string version() {
        auto usable = [](const std::string& v) {
            return v.size() == 3 && v[0] >= '1' && v[0] <= '9' && v[1] == '.' && v[2] >= '0' && v[2] <= '9';
        };
        std::string version = usable(doc_.version()) ? doc_.version() : std::string("1.7");
        const Object catalog = doc_.get(doc_.trailer(), "Root");
        const std::string later = doc_.get(catalog.asDict(), "Version").asName();
        if (usable(later) && later > version) version = later;
        return version;
    }

    // Objects are written in the order of their numbers.
    void writeObject(int number, const std::string& body) {
        offsets_.push_back(out_.bytes.size());
        out_.bytes += std::to_string(number) + " 0 obj\n" + body + "\nendobj\n";
    }

    // A page box from the numbers the document keeps it as, which do not
    // say whether the file wrote them whole.
    static std::string boxText(const Rect& box) {
        std::string out = "[";
        for (double v : {box.x0, box.y0, box.x1, box.y1}) {
            if (out.size() > 1) out += ' ';
            out += v == std::floor(v) && std::fabs(v) < 1e15 ? std::to_string(static_cast<int64_t>(v)) : realText(v);
        }
        return out + "]";
    }

    std::string pageText(const Document::Page& page) {
        const Dict& dict = page.dict.asDict();
        std::string out = "<< /Type /Page /Parent " + std::to_string(kPageTree) + " 0 R";
        for (const auto& [key, value] : dict.items()) {
            if (key == "Type" || key == "Parent") continue;
            out += " " + nameText(key) + " " + valueText(value);
        }
        // The new page tree has nothing to inherit from, so what a page
        // lacks itself is written into it: what the document opened the
        // page with, which is what the old tree gave it where the tree is
        // sound, and what the viewer shows in any case.
        if (!dict.has("Resources") && page.resources.isDict()) {
            // Resources that many pages inherit are one object for all of them.
            int& number = inheritedResources_[&page.resources.asDict()];
            if (number == 0) {
                number = nextNumber_++;
                pending_.push_back(page.resources);
            }
            out += " /Resources " + std::to_string(number) + " 0 R";
        }
        if (!dict.has("MediaBox")) out += " /MediaBox " + boxText(page.mediaBox);
        const Rect& crop = page.cropBox;
        const Rect& media = page.mediaBox;
        if (!dict.has("CropBox") && (crop.x0 != media.x0 || crop.y0 != media.y0 || crop.x1 != media.x1 || crop.y1 != media.y1)) {
            out += " /CropBox " + boxText(crop);
        }
        if (!dict.has("Rotate") && page.rotate != 0) out += " /Rotate " + std::to_string(page.rotate);
        return out + " >>";
    }

    // A stream as it is in the source file, its data still packed, with the
    // length its data has.
    std::string streamText(const Object& object) {
        const Stream* stream = object.asStream();
        std::string storage;
        const std::string_view data = doc_.storedData(object, storage);
        if (stream->cutOff) ++out_.cutOff;
        std::string out = "<< /Length " + std::to_string(data.size());
        for (const auto& [key, value] : stream->dict.items()) {
            if (key != "Length") out += " " + nameText(key) + " " + valueText(value);
        }
        out += " >>\nstream\n";
        out += data;
        return out + "\nendstream";
    }

    std::string valueText(const Object& o) {
        return pdf::valueText(o, [this](const Object& ref) { return referenceText(ref); });
    }

    // A reference, to the number its object has in the new file. The object
    // is put on the list to be written the first time it is named.
    std::string referenceText(const Object& ref) {
        const int num = ref.asRef().num;
        // Reading the objects of a damaged file can add to its table.
        if (static_cast<int>(newNumber_.size()) < doc_.objectSlots()) {
            newNumber_.resize(static_cast<size_t>(doc_.objectSlots()), kNotSeen);
        }
        if (num <= 0 || num >= static_cast<int>(newNumber_.size())) {
            ++out_.missing;
            return "null";
        }
        const size_t index = static_cast<size_t>(num);
        if (newNumber_[index] == kNotSeen) {
            const Object target = doc_.resolve(ref);
            const Object type = target.isDict() ? doc_.get(target.asDict(), "Type") : Object();
            if (target.isNull()) {
                newNumber_[index] = kMissing;
            } else if (type.isName("Page") || type.isName("Pages")) {
                newNumber_[index] = kLeftOut;
            } else {
                newNumber_[index] = nextNumber_++;
                pending_.push_back(target);
            }
        }
        if (newNumber_[index] == kMissing) {
            ++out_.missing;
            return "null";
        }
        if (newNumber_[index] == kLeftOut) {
            ++out_.otherPages;
            return "null";
        }
        return std::to_string(newNumber_[index]) + " 0 R";
    }

    Document& doc_;
    const std::vector<int>& pages_;
    Extract& out_;
    std::vector<int> newNumber_;   // by the object's number in the source file
    int nextNumber_ = 0;
    std::vector<Object> pending_;  // objects that have a number and are not written yet
    std::map<const Dict*, int> inheritedResources_;  // the number each has in the new file
    std::vector<size_t> offsets_;  // where each object written so far starts
};

}  // namespace

bool parsePageList(std::string_view text, int pageCount, std::vector<int>& pages, std::string* error) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        pages.clear();
        return false;
    };
    const std::string malformed = "the pages are given as in \"12\", \"10-14\" or \"1-3,7\"";
    pages.clear();
    std::vector<bool> taken(static_cast<size_t>(pageCount > 0 ? pageCount : 0), false);
    size_t at = 0;
    // A number of up to nine digits, so that it fits.
    auto number = [&](long& out) {
        const size_t start = at;
        out = 0;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9' && at - start < 9) out = out * 10 + (text[at++] - '0');
        return at > start;
    };
    for (;;) {
        long first = 0, last = 0;
        if (!number(first)) return fail(malformed);
        last = first;
        if (at < text.size() && text[at] == '-') {
            ++at;
            if (!number(last)) return fail(malformed);
        }
        if (at < text.size() && text[at] != ',') return fail(malformed);
        if (last < first) {
            return fail("the pages " + std::to_string(first) + "-" + std::to_string(last) + " run backwards");
        }
        for (long n : {first, last}) {
            if (n < 1 || n > pageCount) {
                return fail("there is no page " + std::to_string(n) + "; the file has " + std::to_string(pageCount));
            }
        }
        for (long n = first; n <= last; ++n) {
            if (taken[static_cast<size_t>(n - 1)]) return fail("page " + std::to_string(n) + " is in the list twice");
            taken[static_cast<size_t>(n - 1)] = true;
            pages.push_back(static_cast<int>(n - 1));
        }
        if (at == text.size()) return true;
        ++at;
    }
}

Extract extractPages(Document& doc, const std::vector<int>& pages) {
    if (pages.empty()) throw PdfError("no pages were asked for");
    std::vector<bool> taken(static_cast<size_t>(doc.pageCount()), false);
    for (int index : pages) {
        if (index < 0 || index >= doc.pageCount()) {
            throw PdfError("there is no page " + std::to_string(index + 1) + "; the file has " + std::to_string(doc.pageCount()));
        }
        if (taken[static_cast<size_t>(index)]) throw PdfError("page " + std::to_string(index + 1) + " is in the list twice");
        taken[static_cast<size_t>(index)] = true;
    }
    Extract out;
    Copier(doc, pages, out).run();
    return out;
}

}  // namespace minipdf::pdf
