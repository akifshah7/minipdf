#pragma once

#include <list>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "pdf/content.h"
#include "pdf/document.h"
#include "render/glyphcache.h"
#include "render/imagecache.h"
#include "render/pixmap.h"

namespace minipdf {

enum class Command {
    None,
    ScrollDown,    // a few lines
    ScrollUp,
    ScreenDown,    // what the window holds, less a few lines
    ScreenUp,
    NextPage,      // to the top of the page after the current one
    PreviousPage,
    FirstPage,
    LastPage,
    PanLeft,       // sideways by a line step, where pages are wider than the window
    PanRight,
    Left,          // the arrow keys: sideways where there is somewhere to go,
    Right,         // and to the previous or next page where there is not
    FitWidth,
    FitPage,
    ZoomIn,        // one step larger, or smaller
    ZoomOut,
    Quit
};

// How large the pages are shown.
enum class Zoom {
    // One scale for the whole document, at which its widest page is as wide
    // as the window: pages can be taller than the window, never wider.
    FitWidth,
    // Each page by itself as large as fits in the window whole.
    FitPage,
    // One scale for the whole document, so many steps up or down from the
    // scale it had when the first step was taken. It does not follow the
    // window, and pages can be wider than the window as well as taller.
    Stepped
};

// The state of the viewer without any window: the open document, how far it
// is scrolled, and the picture that should be on screen. The window and the
// script mode both drive this class, so they show the same thing.
//
// The pages lie one under the other in a column, centred in it, and the
// window shows the part of the column it is scrolled to: down, and sideways
// where zooming in has made the column wider than the window.
class Viewer {
public:
    Viewer();
    ~Viewer();

    // Opens a file. When it cannot be opened, `error` says why. A document
    // that is already open stays open; with none open, the frame shows the
    // reason from then on, so a window has something to say.
    bool open(const std::string& path, std::string* error);
    bool hasDocument() const { return doc_ != nullptr; }
    // Why the file could not be opened; empty when one is open or none was tried.
    const std::string& openProblem() const { return openProblem_; }
    // How long opening the current document took: reading its
    // cross-reference data and its list of pages.
    double openMilliseconds() const { return openMs_; }
    pdf::Document& document() { return *doc_; }
    const std::string& path() const { return path_; }

    int pageCount() const { return doc_ ? doc_->pageCount() : 0; }
    // The page the commands of a script speak of and the title names
    // (0-based): the one last gone to, or after scrolling the one with the
    // largest share of itself in the window.
    int currentPage() const { return page_; }
    // Puts the top of a page at the top of the window, or as near to it as
    // the end of the document allows. Clamped to the document.
    void goToPage(int index);
    // Carries out a command. Returns false for Quit, which the caller handles.
    bool run(Command command);

    // Moves the window down the column by so many pixels, up when negative,
    // and no further than its ends.
    void scrollBy(long long pixels);
    // How many pixels of the column lie above the top of the window, and how
    // many that can be at most.
    long long scrollPosition() const { return scroll_; }
    long long scrollLimit() const;
    // What ScrollDown moves by, in pixels; a notch of a mouse wheel is three.
    int scrollStep() const;

    // The same sideways: to the right, or to the left when negative. There
    // is somewhere to go only when a page is wider than the window.
    void scrollSideways(long long pixels);
    long long scrollLeft() const { return scrollX_; }
    long long scrollLeftLimit() const;

    // Keeps the place in the document: what was in the top row of the
    // window is there afterwards, at whatever size the pages then have.
    void setViewport(int width, int height);
    int viewportWidth() const { return viewW_; }
    int viewportHeight() const { return viewH_; }

    // To fit width or fit page; keeps the place in the document as well.
    void setZoom(Zoom zoom);
    Zoom zoom() const { return zoom_; }
    // Each step makes the pages larger by this factor, or smaller.
    static constexpr double kZoomStep = 1.2;
    // Zooms in by so many steps, or out when negative, from the scale the
    // current page has, as far as the limits allow. The point of the
    // document at the middle of the window stays there, as nearly as the
    // ends of the document let it.
    void zoomBy(int steps);

    // Pixels per point at which the current page is shown, and any page.
    double scale() const;
    double scaleOf(int index) const;
    // The width of the document's widest page as shown, in points.
    double widestPage() const { return widest_; }

    // True when frame() would differ from the last one handed out.
    bool needsRedraw() const { return dirty_; }
    // The picture for the window: the pages that the window is scrolled to,
    // on the background. A document shorter than the window is centred in it.
    // A page that cannot be shown carries a notice saying why, and so does
    // the frame when the file could not be opened. A page whose content
    // is damaged is shown as far as it goes, with a strip along the bottom
    // that names the page and says what is wrong; so is a page with text in
    // a composite font that does not say what its characters are.
    const Pixmap& frame();

    // The whole of the current page at the size it has in the frame, of
    // which the frame may hold only a part.
    Pixmap pageImage();
    // Any page at any scale, drawn fresh.
    Pixmap renderPage(int index, double scale);
    // The parsed content of a page; kept for pages near the current one.
    std::shared_ptr<const pdf::PageContent> content(int index);

    // Prepares one tile of a page just below or above what is in the window
    // ahead of time. Returns false when there is nothing left to prepare.
    bool idleWork();
    // How many pixels of page pictures are kept, and how many may be.
    size_t keptPixels() const;
    size_t keptPixelsLimit() const;

    std::string title() const;
    const GlyphCache& glyphCache() const { return glyphs_; }
    // The pixels kept of the images drawn last.
    ImageCache& imageCache() { return images_; }

private:
    // A page is kept as tiles of so many pixels each way (those along its
    // right and bottom edges what is left), so that of a page larger than
    // the window only the part near the window is drawn and kept.
    static constexpr int kTile = 1024;
    struct Tile {
        int page = 0;
        int row = 0, col = 0;
        bool operator==(const Tile& o) const { return page == o.page && row == o.row && col == o.col; }
    };
    struct Rendered {
        Tile tile;
        int w = 0, h = 0;   // of the whole page, which says at what size the tile was drawn
        Pixmap image;
    };
    // A point of the document: so far across and down a page, or so many
    // pixels beyond one of its edges.
    struct Spot {
        int page = 0;
        double fx = 0, fy = 0;
        long long dx = 0, dy = 0;
    };

    // Where a page lies in the column: its top in pixels from the top of the
    // column, and its size.
    struct Place {
        long long top = 0;
        int w = 0, h = 0;
    };

    void pageSize(int index, int& w, int& h, double& scale) const;
    void layOut();
    // The scroll position at which a page's top, or its bottom, is at that
    // edge of the window with the margin beyond it.
    long long topAligned(int index) const;
    long long bottomAligned(int index) const;
    void scrollTo(long long position);
    // The row of the column at the top of the window. Negative when the
    // column is shorter than the window and centred in it.
    long long windowTop() const;
    void pagesInView(int& first, int& last) const;
    // Where the left edge of a page is in the window.
    long long pageX(int index) const;
    // The rows of tiles with a row of pixels in the window, from the top
    // down: `col` is not used.
    std::vector<Tile> rowsInView() const;
    // The row of tiles after or before one, in the next page where its own
    // page ends. False at the ends of the document.
    bool nextRow(Tile& row) const;
    bool previousRow(Tile& row) const;
    // The tiles of a row that the window reaches across, added to `tiles`.
    void addTilesAcross(const Tile& row, std::vector<Tile>& tiles) const;
    std::vector<Tile> tilesInView() const;
    // The point of the document at a place in the window, and the scroll
    // position that brings a point there (within the ends of the document).
    Spot spotAt(int x, int y) const;
    void putSpotAt(const Spot& spot, int x, int y);
    // How far down the document a row of the column is, and the row that is
    // so far down it: `fx` and `dx` are not used.
    Spot spotInRow(long long row) const;
    long long rowOf(const Spot& spot) const;
    int mostVisiblePage() const;
    // What is in the top row of the window, to be kept there while the pages
    // change size; and the pages laid out anew with it put back.
    Spot placeAtTop() const;
    void restorePlace(const Spot& top);
    std::string noteFor(int index);
    const Rendered& rendered(Tile tile);
    const Rendered* findRendered(Tile tile) const;
    // The part of the page at `scale` that starts at (x, y) and is w by h pixels.
    void drawPage(int index, double scale, int x, int y, int w, int h, Pixmap& out);
    void drawOpenProblem();
    void drawStrip(const std::string& text);

    std::unique_ptr<pdf::Document> doc_;
    std::string path_;
    std::string openProblem_;
    double openMs_ = 0;
    int page_ = 0;
    Zoom zoom_ = Zoom::FitWidth;
    double steppedBase_ = 1;      // for Zoom::Stepped: the scale the steps count from,
    int steps_ = 0;               // and how many were taken
    double widest_ = 1;           // the shown width of the document's widest page, in points
    double longest_ = 1;          // and the longest side of any page
    std::vector<Place> places_;   // one for each page of the document
    long long columnHeight_ = 0;
    long long columnWidth_ = 0;   // the widest page and a margin either side
    long long scroll_ = 0;
    long long scrollX_ = 0;
    // The point the last zoom step kept in the middle of the window, and
    // where that left the window. While the window has not moved since, the
    // next step keeps the same point, not the one that rounding to whole
    // pixels and the ends of the document have put there: so steps in and
    // out again lead back to exactly where they started.
    Spot zoomSpot_;
    long long zoomSpotScroll_ = -1, zoomSpotScrollX_ = -1;
    // The same for the top row of the window, which is what a change of the
    // window's size or of the fitting keeps: the point last kept there, and
    // where that left the window. A window that is dragged changes size a
    // pixel at a time, and each time the place is rounded to a whole row;
    // worked out again from that row every time, it would wander off.
    Spot topSpot_;
    long long topSpotScroll_ = -1;
    int inView_ = 1;              // pages in the last frame
    int viewW_ = 800, viewH_ = 1000;
    bool dirty_ = true;
    Pixmap frame_;
    GlyphCache glyphs_;
    ImageCache images_;
    std::map<int, std::shared_ptr<const pdf::PageContent>> contents_;
    std::list<Rendered> rendered_;  // most recently used first
};

}  // namespace minipdf
