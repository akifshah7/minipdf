#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "pdf/document.h"

namespace minipdf::pdf {

// Reads a list of pages as a person writes it: "12", "10-14" or "1-3,7",
// counted from 1. Gives them counted from 0, in the order they are written
// in. False, with the reason, for a list that cannot be read, a page the
// document does not have, or a page that is in the list twice. The script
// commands that take pages (extract, text) all read them with this.
bool parsePageList(std::string_view text, int pageCount, std::vector<int>& pages, std::string* error);

// Some pages of a document as a PDF file of their own.
struct Extract {
    std::string bytes;   // the new file
    int objects = 0;     // how many objects it has
    // What the copy does not have, each counted once for every place it
    // would have been:
    int otherPages = 0;  // references to pages that were not taken (the target of a link, say),
                         // to the old page tree or to the catalog
    int missing = 0;     // references to objects that are not in the source file or cannot be read
    int cutOff = 0;      // streams whose data the end of the source file cuts off
};

// Copies the pages (counted from 0, each at most once) and every object
// they need into a new file, in the order given. The objects are copied as
// they are, their streams still packed, so the pages are neither read nor
// drawn for it; what they inherit from the page tree is written into each
// page. A locked file gives an open one. Throws PdfError, and gives nothing,
// when one of the pages has no page object to copy.
Extract extractPages(Document& doc, const std::vector<int>& pages);

}  // namespace minipdf::pdf
