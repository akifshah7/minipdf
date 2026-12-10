#include "view/viewer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>

#include "pdf/error.h"
#include "render/renderer.h"

namespace minipdf {

namespace {

const uint32_t kBackground = 0xFF50545A;
const uint32_t kPageEdge = 0xFF2B2D30;
const uint32_t kPaper = 0xFFFFFFFF;
const uint32_t kNotice = 0xFF9A2A2A;
const uint32_t kNoticeText = 0xFF202224;
const uint32_t kNoticeHint = 0xFF74787E;
const int kMargin = 12;            // background kept around the pages, in pixels
// Background between one page and the next. More than the margin, so that a
// page that fills the window has it to itself, without the edge of the next.
const int kGap = 16;
const size_t kMaxContents = 32;    // parsed pages kept, or more when more are in the window
// The scales stepped zoom may reach, in pixels per point; and no side of a
// page is made longer than so many pixels, which keeps every position a
// number that fits.
const double kSmallestScale = 0.1, kLargestScale = 64;
const double kLongestSide = 1e8;

// A message as a sentence of its own.
std::string sentence(std::string message) {
    if (!message.empty() && message[0] >= 'a' && message[0] <= 'z') message[0] = static_cast<char>(message[0] - 32);
    if (!message.empty() && message.back() != '.') message += '.';
    return message;
}

std::string fileName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

}  // namespace

Viewer::Viewer() = default;
Viewer::~Viewer() = default;

bool Viewer::open(const std::string& path, std::string* error) {
    std::unique_ptr<pdf::Document> doc;
    const auto start = std::chrono::steady_clock::now();
    try {
        doc = pdf::Document::open(path);
        if (doc->pageCount() == 0) throw pdf::PdfError("the file has no pages");
    } catch (const pdf::PdfError& e) {
        if (error) *error = "cannot open " + path + ": " + e.what();
        if (!doc_) {
            path_ = path;
            openProblem_ = e.what();
            dirty_ = true;
        }
        return false;
    }
    doc_ = std::move(doc);
    openMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    openProblem_.clear();
    path_ = path;
    page_ = 0;
    scroll_ = 0;
    inView_ = 1;
    contents_.clear();
    rendered_.clear();
    images_.clear();
    scrollX_ = 0;
    topSpotScroll_ = -1;
    if (zoom_ == Zoom::Stepped) zoom_ = Zoom::FitWidth;   // steps are from a scale of the document before
    widest_ = longest_ = 1;
    for (int i = 0; i < pageCount(); ++i) {
        widest_ = std::max(widest_, doc_->page(i).shownWidth());
        longest_ = std::max({longest_, doc_->page(i).shownWidth(), doc_->page(i).shownHeight()});
    }
    layOut();
    dirty_ = true;
    return true;
}

// The column: a margin, then the pages with a gap between them, then a
// margin; and as wide as the widest page with a margin either side. Fitted
// to the width or to the page, no page is wider than the window, and the
// column is scrolled up and down only.
void Viewer::layOut() {
    places_.resize(static_cast<size_t>(pageCount()));
    long long y = kMargin;
    int widest = 0;
    for (int i = 0; i < pageCount(); ++i) {
        Place& place = places_[static_cast<size_t>(i)];
        double scale;
        pageSize(i, place.w, place.h, scale);
        place.top = y;
        y += place.h + kGap;
        widest = std::max(widest, place.w);
    }
    columnHeight_ = y - kGap + kMargin;
    columnWidth_ = widest + 2LL * kMargin;
    scrollX_ = std::clamp(scrollX_, 0LL, scrollLeftLimit());
}

long long Viewer::scrollLeftLimit() const { return std::max(columnWidth_ - viewW_, 0LL); }

// A column no wider than the window is centred in it, and each page in the
// column.
long long Viewer::pageX(int index) const {
    const Place& place = places_[static_cast<size_t>(index)];
    return columnWidth_ <= viewW_ ? (viewW_ - place.w) / 2 : (columnWidth_ - place.w) / 2 - scrollX_;
}

void Viewer::scrollSideways(long long pixels) {
    if (!doc_) return;
    const long long position = std::clamp(scrollX_ + pixels, 0LL, scrollLeftLimit());
    if (position == scrollX_) return;
    scrollX_ = position;
    dirty_ = true;
}

long long Viewer::scrollLimit() const { return std::max(columnHeight_ - viewH_, 0LL); }

int Viewer::scrollStep() const { return std::clamp(viewH_ / 20, 8, 40); }

long long Viewer::topAligned(int index) const { return places_[static_cast<size_t>(index)].top - kMargin; }

long long Viewer::bottomAligned(int index) const {
    const Place& place = places_[static_cast<size_t>(index)];
    return place.top + place.h + kMargin - viewH_;
}

long long Viewer::windowTop() const {
    return columnHeight_ < viewH_ ? -((viewH_ - columnHeight_) / 2) : scroll_;
}

// The pages with a row of pixels in the window; `last` is before `first`
// when the window shows only the background between two pages.
void Viewer::pagesInView(int& first, int& last) const {
    const long long top = windowTop(), bottom = top + viewH_;
    const auto begin = std::partition_point(places_.begin(), places_.end(),
                                            [&](const Place& place) { return place.top + place.h <= top; });
    first = static_cast<int>(begin - places_.begin());
    last = first - 1;
    while (last + 1 < pageCount() && places_[static_cast<size_t>(last + 1)].top < bottom) ++last;
}

// The page with the largest share of itself in the window, and of several
// that are in it whole the first. At the end of the document it is the last
// page, which could not be reached by scrolling otherwise when the page
// before it is in the window whole as well.
int Viewer::mostVisiblePage() const {
    if (scroll_ > 0 && scroll_ >= scrollLimit()) return pageCount() - 1;
    int first, last;
    pagesInView(first, last);
    int page = std::clamp(first, 0, std::max(pageCount() - 1, 0));
    const long long top = windowTop(), bottom = top + viewH_;
    double best = 0;
    for (int i = first; i <= last; ++i) {
        const Place& place = places_[static_cast<size_t>(i)];
        const double share =
            static_cast<double>(std::min(place.top + place.h, bottom) - std::max(place.top, top)) / place.h;
        if (share > best) {
            best = share;
            page = i;
        }
    }
    return page;
}

void Viewer::scrollTo(long long position) {
    position = std::clamp(position, 0LL, scrollLimit());
    if (position == scroll_) return;
    scroll_ = position;
    page_ = mostVisiblePage();
    dirty_ = true;
}

void Viewer::scrollBy(long long pixels) {
    if (doc_) scrollTo(scroll_ + pixels);
}

void Viewer::goToPage(int index) {
    if (!doc_) return;
    index = std::clamp(index, 0, pageCount() - 1);
    const long long position = std::clamp(topAligned(index), 0LL, scrollLimit());
    if (index == page_ && position == scroll_) return;
    // The page gone to is the current one even where the end of the document
    // keeps its top from reaching the top of the window.
    page_ = index;
    scroll_ = position;
    dirty_ = true;
}

bool Viewer::run(Command command) {
    if (command == Command::Quit) return false;
    if (command == Command::FitWidth) setZoom(Zoom::FitWidth);
    if (command == Command::FitPage) setZoom(Zoom::FitPage);
    if (!doc_) return true;
    const bool sideways = scrollLeftLimit() > 0;
    // A screenful leaves a few lines of what was in the window, to read on from.
    const long long screen = std::max(viewH_ - scrollStep(), 1);
    switch (command) {
        case Command::ScrollDown: scrollBy(scrollStep()); break;
        case Command::ScrollUp: scrollBy(-scrollStep()); break;
        case Command::ScreenDown: {
            // A page that would start within those few lines is put at the
            // top of the window instead: everything above it was in view, so
            // nothing is passed over, and a window that holds one page then
            // moves by whole pages.
            long long to = scroll_ + screen;
            const auto next = std::partition_point(places_.begin(), places_.end(),
                                                   [&](const Place& place) { return place.top - kMargin < to; });
            if (next != places_.end() && next->top - kMargin <= scroll_ + viewH_) to = next->top - kMargin;
            scrollTo(to);
            break;
        }
        case Command::ScreenUp: {
            // The same upwards, with the end of a page at the bottom of the window.
            long long to = scroll_ - screen;
            const auto after = std::partition_point(places_.begin(), places_.end(), [&](const Place& place) {
                return place.top + place.h + kMargin - viewH_ <= to;
            });
            if (after != places_.begin()) {
                const long long aligned = bottomAligned(static_cast<int>(after - places_.begin()) - 1);
                if (aligned >= scroll_ - viewH_) to = aligned;
            }
            scrollTo(to);
            break;
        }
        case Command::NextPage: goToPage(page_ + 1); break;
        case Command::PreviousPage: goToPage(page_ - 1); break;
        case Command::PanLeft: scrollSideways(-scrollStep()); break;
        case Command::PanRight: scrollSideways(scrollStep()); break;
        case Command::Left:
            if (sideways) scrollSideways(-scrollStep());
            else goToPage(page_ - 1);
            break;
        case Command::Right:
            if (sideways) scrollSideways(scrollStep());
            else goToPage(page_ + 1);
            break;
        case Command::ZoomIn: zoomBy(1); break;
        case Command::ZoomOut: zoomBy(-1); break;
        case Command::FirstPage: goToPage(0); break;
        case Command::LastPage: goToPage(pageCount() - 1); break;
        case Command::FitWidth:
        case Command::FitPage:
        case Command::Quit:
        case Command::None: break;
    }
    return true;
}

void Viewer::setViewport(int width, int height) {
    width = std::clamp(width, 1, 16384);
    height = std::clamp(height, 1, 16384);
    if (width == viewW_ && height == viewH_) return;
    // The pages change size with the window.
    const Spot top = placeAtTop();
    zoomSpotScroll_ = -1;   // the middle of the window is another point now
    viewW_ = width;
    viewH_ = height;
    restorePlace(top);
    dirty_ = true;
}

void Viewer::setZoom(Zoom zoom) {
    if (zoom == zoom_) return;
    const Spot top = placeAtTop();
    zoom_ = zoom;
    restorePlace(top);
    dirty_ = true;
}

// While the window has not been scrolled since its size last changed, the
// point kept then is the one to keep, not the one that rounding to a whole
// row and the ends of the document have left in the top row: so the many
// sizes a dragged window goes through lead where one change would, and back
// to the row they started from.
Viewer::Spot Viewer::placeAtTop() const {
    if (!doc_) return {};
    return scroll_ == topSpotScroll_ ? topSpot_ : spotInRow(scroll_);
}

void Viewer::restorePlace(const Spot& top) {
    if (!doc_) return;
    layOut();
    scroll_ = std::clamp(rowOf(top), 0LL, scrollLimit());
    topSpot_ = top;
    topSpotScroll_ = scroll_;
}

void Viewer::zoomBy(int steps) {
    if (!doc_ || steps == 0) return;
    const double base = zoom_ == Zoom::Stepped ? steppedBase_ : scale();
    const int from = zoom_ == Zoom::Stepped ? steps_ : 0;
    // A step that would pass a limit is not taken; one that leads back
    // towards the limits always is, wherever the fitted scale started.
    const double largest = std::min(kLargestScale, kLongestSide / longest_);
    int to = from;
    for (int i = 0; i < std::abs(steps); ++i) {
        const int next = to + (steps > 0 ? 1 : -1);
        const double scale = base * std::pow(kZoomStep, next);
        if (steps > 0 ? scale > largest : scale < std::min(kSmallestScale, largest)) break;
        to = next;
    }
    if (to == from) return;

    const bool moved = zoom_ != Zoom::Stepped || scroll_ != zoomSpotScroll_ || scrollX_ != zoomSpotScrollX_;
    if (moved) zoomSpot_ = spotAt(viewW_ / 2, viewH_ / 2);
    zoom_ = Zoom::Stepped;
    steppedBase_ = base;
    steps_ = to;
    layOut();
    putSpotAt(zoomSpot_, viewW_ / 2, viewH_ / 2);
    zoomSpotScroll_ = scroll_;
    zoomSpotScrollX_ = scrollX_;
    topSpotScroll_ = -1;    // the pages have another size, so the same row is another place
    // The current page stays the current page while any of it is in the window.
    int first, last;
    pagesInView(first, last);
    if (page_ < first || page_ > last) page_ = mostVisiblePage();
    dirty_ = true;
}

Viewer::Spot Viewer::spotInRow(long long row) const {
    Spot spot;
    // The page the row is in, or else the nearer of the two it is between.
    const auto below = std::partition_point(places_.begin(), places_.end(),
                                            [&](const Place& place) { return place.top + place.h <= row; });
    int page = std::min(static_cast<int>(below - places_.begin()), pageCount() - 1);
    if (page > 0 && row < places_[static_cast<size_t>(page)].top) {
        const Place& above = places_[static_cast<size_t>(page - 1)];
        if (row - (above.top + above.h) < places_[static_cast<size_t>(page)].top - row) --page;
    }
    spot.page = page;
    const Place& place = places_[static_cast<size_t>(page)];
    if (row < place.top) {
        spot.dy = row - place.top;
    } else if (row >= place.top + place.h) {
        spot.fy = 1;
        spot.dy = row - (place.top + place.h);
    } else {
        spot.fy = static_cast<double>(row - place.top) / place.h;
    }
    return spot;
}

long long Viewer::rowOf(const Spot& spot) const {
    const Place& place = places_[static_cast<size_t>(spot.page)];
    return place.top + std::llround(spot.fy * place.h) + spot.dy;
}

Viewer::Spot Viewer::spotAt(int x, int y) const {
    Spot spot = spotInRow(windowTop() + y);
    const Place& place = places_[static_cast<size_t>(spot.page)];
    const long long left = pageX(spot.page);
    if (x < left) {
        spot.dx = x - left;
    } else if (x >= left + place.w) {
        spot.fx = 1;
        spot.dx = x - (left + place.w);
    } else {
        spot.fx = static_cast<double>(x - left) / place.w;
    }
    return spot;
}

void Viewer::putSpotAt(const Spot& spot, int x, int y) {
    const Place& place = places_[static_cast<size_t>(spot.page)];
    scroll_ = std::clamp(rowOf(spot) - y, 0LL, scrollLimit());
    scrollX_ = std::clamp((columnWidth_ - place.w) / 2 + std::llround(spot.fx * place.w) + spot.dx - x, 0LL,
                          scrollLeftLimit());
}

void Viewer::pageSize(int index, int& w, int& h, double& scale) const {
    const pdf::Document::Page& page = doc_->page(index);
    const double availW = std::max(viewW_ - 2 * kMargin, 16);
    const double availH = std::max(viewH_ - 2 * kMargin, 16);
    scale = zoom_ == Zoom::FitWidth  ? availW / widest_
            : zoom_ == Zoom::FitPage ? std::min(availW / page.shownWidth(), availH / page.shownHeight())
                                     : steppedBase_ * std::pow(kZoomStep, steps_);
    pageToDevice(page, scale, &w, &h);
}

double Viewer::scale() const { return scaleOf(page_); }

double Viewer::scaleOf(int index) const {
    if (!doc_ || index < 0 || index >= doc_->pageCount()) return 1;
    int w, h;
    double scale;
    pageSize(index, w, h, scale);
    return scale;
}

std::shared_ptr<const pdf::PageContent> Viewer::content(int index) {
    auto found = contents_.find(index);
    if (found != contents_.end()) return found->second;
    if (contents_.size() >= std::max(kMaxContents, static_cast<size_t>(inView_) + 2)) {
        // Drop the page furthest from the one being read.
        auto furthest = contents_.begin();
        for (auto it = contents_.begin(); it != contents_.end(); ++it) {
            if (std::abs(it->first - page_) > std::abs(furthest->first - page_)) furthest = it;
        }
        contents_.erase(furthest);
    }
    auto content = std::make_shared<pdf::PageContent>(pdf::interpretPage(*doc_, index));
    contents_[index] = content;
    return content;
}

void Viewer::drawPage(int index, double scale, int x, int y, int partW, int partH, Pixmap& out) {
    const pdf::Document::Page& page = doc_->page(index);
    int w, h;
    Matrix toDevice = pageToDevice(page, scale, &w, &h);
    toDevice.e -= x;
    toDevice.f -= y;
    out = Pixmap(partW, partH, kPaper);
    std::shared_ptr<const pdf::PageContent> c = content(index);
    if (!c->error.empty()) {
        // Sized with the page so it reads the same at any zoom, within limits
        // that keep it legible on a small window.
        const double size = std::clamp(w / 40.0, 9.0, 17.0);
        const double left = 2 * size;
        double baseline = 3.2 * size - y;
        for (const std::string& line : wrapLabel(size * 1.25, w - 2 * left, "This page cannot be shown", true)) {
            drawLabel(out, glyphs_, left - x, baseline, size * 1.25, kNotice, line, true);
            baseline += 1.7 * size;
        }
        baseline += 0.3 * size;
        for (const std::string& line : wrapLabel(size, w - 2 * left, sentence(c->error))) {
            drawLabel(out, glyphs_, left - x, baseline, size, kNoticeText, line);
            baseline += 1.45 * size;
        }
        return;
    }
    drawDisplayList(c->list, toDevice, out, glyphs_, &images_);
}

// A strip across the bottom of the frame. It is part of the frame and not of
// the page, so a saved page picture holds only what the file holds.
void Viewer::drawStrip(const std::string& text) {
    const double size = std::clamp(viewW_ / 42.0, 9.0, 13.0);
    const std::vector<std::string> lines = wrapLabel(size, std::max(viewW_ - 2 * size, size), text);
    const int height = static_cast<int>(lines.size() * 1.45 * size + 0.9 * size);
    frame_.fillRect(0, viewH_ - height, viewW_, viewH_, kNotice);
    double baseline = viewH_ - height + 1.5 * size;
    for (const std::string& line : lines) {
        drawLabel(frame_, glyphs_, size, baseline, size, 0xFFFFFFFF, line);
        baseline += 1.45 * size;
    }
}

void Viewer::drawOpenProblem() {
    const double size = std::clamp(viewW_ / 34.0, 9.0, 15.0);
    const int cardW = std::max(std::min(viewW_ - 2 * kMargin, static_cast<int>(42 * size)), 1);
    const double pad = 1.6 * size, textW = std::max(cardW - 2 * pad, size);

    struct Line {
        std::string text;
        double size;
        uint32_t color;
        bool bold;
        double gapBefore;
    };
    std::vector<Line> lines;
    auto add = [&](const std::string& text, double scale, uint32_t color, bool bold, double gap) {
        bool first = true;
        for (const std::string& line : wrapLabel(size * scale, textW, text, bold)) {
            lines.push_back({line, size * scale, color, bold, first ? gap : 0});
            first = false;
        }
    };
    add("This file cannot be opened", 1.25, kNotice, true, 0);
    add(path_, 1, kNoticeText, false, 0.5 * size);
    add(sentence(openProblem_), 1, kNoticeText, false, 0.7 * size);
    add("Press Q to close.", 1, kNoticeHint, false, 0.9 * size);

    double textH = 0;
    for (const Line& line : lines) textH += line.gapBefore + 1.45 * line.size;
    const int cardH = static_cast<int>(textH + 2 * pad);
    const int x = (viewW_ - cardW) / 2, y = std::max((viewH_ - cardH) / 2, kMargin);
    frame_.fillRect(x - 1, y - 1, x + cardW + 1, y + cardH + 1, kPageEdge);
    frame_.fillRect(x, y, x + cardW, y + cardH, kPaper);
    double baseline = y + pad;
    for (const Line& line : lines) {
        baseline += line.gapBefore + 1.45 * line.size;
        drawLabel(frame_, glyphs_, x + pad, baseline - 0.4 * line.size, line.size, line.color, line.text, line.bold);
    }
}

Pixmap Viewer::renderPage(int index, double scale) {
    Pixmap out;
    int w, h;
    pageToDevice(doc_->page(index), scale, &w, &h);
    drawPage(index, scale, 0, 0, w, h, out);
    return out;
}

Pixmap Viewer::pageImage() { return renderPage(page_, scale()); }

std::vector<Viewer::Tile> Viewer::rowsInView() const {
    std::vector<Tile> rows;
    int first, last;
    pagesInView(first, last);
    const long long top = windowTop(), bottom = top + viewH_;
    for (int i = first; i <= last; ++i) {
        const Place& place = places_[static_cast<size_t>(i)];
        const int from = static_cast<int>(std::max(top - place.top, 0LL) / kTile);
        const int to = static_cast<int>((std::min(bottom - place.top, static_cast<long long>(place.h)) - 1) / kTile);
        for (int row = from; row <= to; ++row) rows.push_back({i, row, 0});
    }
    return rows;
}

bool Viewer::nextRow(Tile& row) const {
    if ((row.row + 1LL) * kTile < places_[static_cast<size_t>(row.page)].h) {
        ++row.row;
        return true;
    }
    if (row.page + 1 >= pageCount()) return false;
    row = {row.page + 1, 0, 0};
    return true;
}

bool Viewer::previousRow(Tile& row) const {
    if (row.row > 0) {
        --row.row;
        return true;
    }
    if (row.page == 0) return false;
    row = {row.page - 1, (places_[static_cast<size_t>(row.page - 1)].h - 1) / kTile, 0};
    return true;
}

// None when the page lies to one side of the window: a narrow page in a
// column that a wider one has made wider than the window.
void Viewer::addTilesAcross(const Tile& row, std::vector<Tile>& tiles) const {
    const Place& place = places_[static_cast<size_t>(row.page)];
    const long long x = pageX(row.page);
    // The columns of the page's pixels that are in the window.
    const long long from = std::max(-x, 0LL), to = std::min(viewW_ - x, static_cast<long long>(place.w));
    if (to <= from) return;
    for (long long col = from / kTile; col <= (to - 1) / kTile; ++col) {
        tiles.push_back({row.page, row.row, static_cast<int>(col)});
    }
}

std::vector<Viewer::Tile> Viewer::tilesInView() const {
    std::vector<Tile> tiles;
    for (const Tile& row : rowsInView()) addTilesAcross(row, tiles);
    return tiles;
}

const Viewer::Rendered* Viewer::findRendered(Tile tile) const {
    const Place& place = places_[static_cast<size_t>(tile.page)];
    for (const Rendered& r : rendered_) {
        if (r.tile == tile && r.w == place.w && r.h == place.h) return &r;
    }
    return nullptr;
}

size_t Viewer::keptPixels() const {
    size_t kept = 0;
    for (const Rendered& r : rendered_) kept += static_cast<size_t>(r.image.w) * static_cast<size_t>(r.image.h);
    return kept;
}

// What must always fit, and no more: the tiles in the window and the two
// rows of tiles prepared above and below them. Down, the tiles in the window
// have the window's rows and less than two tiles' more, where the first and
// the last stick out, and the two rows prepared are two tiles high at most.
// Across, a row of tiles is no wider than the window while no page is; where
// pages are wider, the window reaches across one tile more than it is tiles
// wide, rounded up.
size_t Viewer::keptPixelsLimit() const {
    const size_t tile = static_cast<size_t>(kTile);
    const size_t across = columnWidth_ > viewW_ ? ((static_cast<size_t>(viewW_) - 1) / tile + 2) * tile
                                                : static_cast<size_t>(viewW_);
    return across * (static_cast<size_t>(viewH_) + 4 * tile);
}

const Viewer::Rendered& Viewer::rendered(Tile tile) {
    const Place& place = places_[static_cast<size_t>(tile.page)];
    for (auto it = rendered_.begin(); it != rendered_.end(); ++it) {
        if (it->tile == tile && it->w == place.w && it->h == place.h) {
            rendered_.splice(rendered_.begin(), rendered_, it);
            return rendered_.front();
        }
    }
    Rendered r;
    r.tile = tile;
    r.w = place.w;
    r.h = place.h;
    int w, h;
    double scale;
    pageSize(tile.page, w, h, scale);
    const int x = tile.col * kTile, y = tile.row * kTile;
    drawPage(tile.page, scale, x, y, std::min(kTile, place.w - x), std::min(kTile, place.h - y), r.image);
    rendered_.push_front(std::move(r));
    size_t kept = keptPixels();
    const size_t limit = keptPixelsLimit();
    while (rendered_.size() > 1 && kept > limit) {
        kept -= static_cast<size_t>(rendered_.back().image.w) * static_cast<size_t>(rendered_.back().image.h);
        rendered_.pop_back();
    }
    return rendered_.front();
}

const Pixmap& Viewer::frame() {
    if (!dirty_ && frame_.w == viewW_ && frame_.h == viewH_) return frame_;
    if (frame_.w != viewW_ || frame_.h != viewH_) frame_ = Pixmap(viewW_, viewH_, kBackground);
    else frame_.fill(kBackground);
    if (doc_) {
        int first, last;
        pagesInView(first, last);
        inView_ = std::max(last - first + 1, 1);
        const long long top = windowTop();
        for (int i = first; i <= last; ++i) {
            const Place& place = places_[static_cast<size_t>(i)];
            const long long x = pageX(i), y = place.top - top;
            frame_.fillRect(static_cast<int>(std::max(x - 1, -1LL)), static_cast<int>(std::max(y - 1, -1LL)),
                            static_cast<int>(std::min(x + place.w + 1, static_cast<long long>(viewW_))),
                            static_cast<int>(std::min(y + place.h + 1, static_cast<long long>(viewH_))), kPageEdge);
        }
        for (const Tile& tile : tilesInView()) {
            const Place& place = places_[static_cast<size_t>(tile.page)];
            frame_.blit(rendered(tile).image, static_cast<int>(pageX(tile.page) + static_cast<long long>(tile.col) * kTile),
                        static_cast<int>(place.top - top + static_cast<long long>(tile.row) * kTile));
        }
        // One strip: for the current page, or else for the first page in the
        // window that has something to say, so that no damaged page is on
        // screen without it.
        std::string note = noteFor(page_);
        for (int i = first; note.empty() && i <= last; ++i) note = noteFor(i);
        if (!note.empty()) drawStrip(note);
    } else if (!openProblem_.empty()) {
        drawOpenProblem();
    }
    dirty_ = false;
    return frame_;
}

// What the strip says of a page: nothing for a sound one, and nothing for one
// that cannot be shown at all, which says so on the page.
std::string Viewer::noteFor(int index) {
    const std::shared_ptr<const pdf::PageContent> c = content(index);
    if (!c->error.empty()) return {};
    const std::string page = "Page " + std::to_string(index + 1);
    if (!c->damage.empty()) return page + " is damaged: " + c->damage + ".";
    if (!c->earlier.empty()) return page + ": " + c->earlier + ".";
    if (!c->fontTrouble.empty()) return page + ": " + c->fontTrouble + ".";
    return {};
}

bool Viewer::idleWork() {
    if (!doc_) return false;
    const std::vector<Tile> rows = rowsInView();
    if (rows.empty()) return false;
    // What is below the window first: reading mostly goes forwards. Of the
    // row of tiles below and the one above, the tiles the window reaches
    // across.
    std::vector<Tile> around;
    Tile below = rows.back(), above = rows.front();
    if (nextRow(below)) addTilesAcross(below, around);
    if (previousRow(above)) addTilesAcross(above, around);
    for (const Tile& tile : around) {
        if (findRendered(tile)) continue;
        // Keep what is in the window at the front of the list so it is dropped last.
        rendered(tile);
        for (const Tile& shown : tilesInView()) rendered(shown);
        return true;
    }
    return false;
}

std::string Viewer::title() const {
    if (!doc_) return openProblem_.empty() ? "minipdf" : fileName(path_) + " - cannot be opened - minipdf";
    // Known once the page has been read, which it has been by the time it is on screen.
    std::string note;
    const auto found = contents_.find(page_);
    if (found != contents_.end()) {
        if (!found->second->error.empty()) note = " (cannot be shown)";
        else if (!found->second->damage.empty()) note = " (damaged)";
    }
    return fileName(path_) + " - page " + std::to_string(page_ + 1) + " of " + std::to_string(pageCount()) + note +
           " - minipdf";
}

}  // namespace minipdf
