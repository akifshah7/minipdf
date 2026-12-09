#pragma once

#include <list>
#include <map>
#include <memory>
#include <string>

#include "pdf/content.h"
#include "pdf/document.h"
#include "render/glyphcache.h"
#include "render/pixmap.h"

namespace minipdf {

enum class Command { None, NextPage, PreviousPage, FirstPage, LastPage, Quit };

// The state of the viewer without any window: the open document, the current
// page, and the picture that should be on screen. The window and the script
// mode both drive this class, so they show the same thing.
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
    int currentPage() const { return page_; }  // 0-based
    void goToPage(int index);                  // clamped to the document
    // Carries out a command. Returns false for Quit, which the caller handles.
    bool run(Command command);

    void setViewport(int width, int height);
    int viewportWidth() const { return viewW_; }
    int viewportHeight() const { return viewH_; }

    // Pixels per point at which the current page fits the viewport.
    double scale() const;

    // True when frame() would differ from the last one handed out.
    bool needsRedraw() const { return dirty_; }
    // The picture for the window: the current page centred on the background.
    // A page that cannot be shown carries a notice saying why, and so does
    // the frame when the file could not be opened. A page whose content
    // is damaged is shown as far as it goes, with a strip along the bottom
    // that says what is wrong; so is a page with text in a composite font
    // that does not say what its characters are.
    const Pixmap& frame();

    // The current page as shown in the frame.
    const Pixmap& pageImage();
    // Any page at any scale, drawn fresh.
    Pixmap renderPage(int index, double scale);
    // The parsed content of a page; kept for pages near the current one.
    std::shared_ptr<const pdf::PageContent> content(int index);

    // Prepares one neighbouring page ahead of time. Returns false when there
    // is nothing left to prepare.
    bool idleWork();

    std::string title() const;
    const GlyphCache& glyphCache() const { return glyphs_; }

private:
    struct Rendered {
        int page = 0;
        int w = 0, h = 0;
        Pixmap image;
    };

    void pageSize(int index, int& w, int& h, double& scale) const;
    const Rendered& rendered(int index);
    const Rendered* findRendered(int index, int w, int h) const;
    void drawPage(int index, double scale, Pixmap& out);
    void drawOpenProblem();
    void drawStrip(const std::string& text);

    std::unique_ptr<pdf::Document> doc_;
    std::string path_;
    std::string openProblem_;
    double openMs_ = 0;
    int page_ = 0;
    int viewW_ = 800, viewH_ = 1000;
    bool dirty_ = true;
    Pixmap frame_;
    GlyphCache glyphs_;
    std::map<int, std::shared_ptr<const pdf::PageContent>> contents_;
    std::list<Rendered> rendered_;  // most recently used first
};

}  // namespace minipdf
