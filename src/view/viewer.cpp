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
const int kMargin = 12;            // background kept around the page, in pixels
const size_t kMaxRendered = 6;     // page pictures kept
const size_t kMaxContents = 32;    // parsed pages kept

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
    contents_.clear();
    rendered_.clear();
    dirty_ = true;
    return true;
}

void Viewer::goToPage(int index) {
    index = std::clamp(index, 0, std::max(pageCount() - 1, 0));
    if (index == page_) return;
    page_ = index;
    dirty_ = true;
}

bool Viewer::run(Command command) {
    switch (command) {
        case Command::NextPage: goToPage(page_ + 1); break;
        case Command::PreviousPage: goToPage(page_ - 1); break;
        case Command::FirstPage: goToPage(0); break;
        case Command::LastPage: goToPage(pageCount() - 1); break;
        case Command::Quit: return false;
        case Command::None: break;
    }
    return true;
}

void Viewer::setViewport(int width, int height) {
    width = std::clamp(width, 1, 16384);
    height = std::clamp(height, 1, 16384);
    if (width == viewW_ && height == viewH_) return;
    viewW_ = width;
    viewH_ = height;
    dirty_ = true;
}

void Viewer::pageSize(int index, int& w, int& h, double& scale) const {
    const pdf::Document::Page& page = doc_->page(index);
    const double availW = std::max(viewW_ - 2 * kMargin, 16);
    const double availH = std::max(viewH_ - 2 * kMargin, 16);
    scale = std::min(availW / page.shownWidth(), availH / page.shownHeight());
    pageToDevice(page, scale, &w, &h);
}

double Viewer::scale() const {
    if (!doc_) return 1;
    int w, h;
    double scale;
    pageSize(page_, w, h, scale);
    return scale;
}

std::shared_ptr<const pdf::PageContent> Viewer::content(int index) {
    auto found = contents_.find(index);
    if (found != contents_.end()) return found->second;
    if (contents_.size() >= kMaxContents) {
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

void Viewer::drawPage(int index, double scale, Pixmap& out) {
    const pdf::Document::Page& page = doc_->page(index);
    int w, h;
    const Matrix toDevice = pageToDevice(page, scale, &w, &h);
    out = Pixmap(w, h, kPaper);
    std::shared_ptr<const pdf::PageContent> c = content(index);
    if (!c->error.empty()) {
        // Sized with the page so it reads the same at any zoom, within limits
        // that keep it legible on a small window.
        const double size = std::clamp(w / 40.0, 9.0, 17.0);
        const double left = 2 * size;
        double y = 3.2 * size;
        for (const std::string& line : wrapLabel(size * 1.25, w - 2 * left, "This page cannot be shown", true)) {
            drawLabel(out, glyphs_, left, y, size * 1.25, kNotice, line, true);
            y += 1.7 * size;
        }
        y += 0.3 * size;
        for (const std::string& line : wrapLabel(size, w - 2 * left, sentence(c->error))) {
            drawLabel(out, glyphs_, left, y, size, kNoticeText, line);
            y += 1.45 * size;
        }
        return;
    }
    drawDisplayList(c->list, toDevice, out, glyphs_);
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
    drawPage(index, scale, out);
    return out;
}

const Viewer::Rendered* Viewer::findRendered(int index, int w, int h) const {
    for (const Rendered& r : rendered_) {
        if (r.page == index && r.w == w && r.h == h) return &r;
    }
    return nullptr;
}

const Viewer::Rendered& Viewer::rendered(int index) {
    int w, h;
    double scale;
    pageSize(index, w, h, scale);
    for (auto it = rendered_.begin(); it != rendered_.end(); ++it) {
        if (it->page == index && it->w == w && it->h == h) {
            rendered_.splice(rendered_.begin(), rendered_, it);
            return rendered_.front();
        }
    }
    Rendered r;
    r.page = index;
    r.w = w;
    r.h = h;
    drawPage(index, scale, r.image);
    rendered_.push_front(std::move(r));
    if (rendered_.size() > kMaxRendered) rendered_.pop_back();
    return rendered_.front();
}

const Pixmap& Viewer::pageImage() { return rendered(page_).image; }

const Pixmap& Viewer::frame() {
    if (!dirty_ && frame_.w == viewW_ && frame_.h == viewH_) return frame_;
    if (frame_.w != viewW_ || frame_.h != viewH_) frame_ = Pixmap(viewW_, viewH_, kBackground);
    else frame_.fill(kBackground);
    if (doc_) {
        const Pixmap& page = pageImage();
        const int x = (viewW_ - page.w) / 2, y = (viewH_ - page.h) / 2;
        frame_.fillRect(x - 1, y - 1, x + page.w + 1, y + page.h + 1, kPageEdge);
        frame_.blit(page, x, y);
        const std::shared_ptr<const pdf::PageContent> c = content(page_);
        if (c->error.empty() && !c->damage.empty()) {
            drawStrip("This page is damaged: " + c->damage + ".");
        } else if (c->error.empty() && !c->fontTrouble.empty()) {
            std::string note = c->fontTrouble + ".";
            note[0] = 'F';   // "font /F1 ..." starts the sentence here
            drawStrip(note);
        }
    } else if (!openProblem_.empty()) {
        drawOpenProblem();
    }
    dirty_ = false;
    return frame_;
}

bool Viewer::idleWork() {
    if (!doc_) return false;
    // The next page first: reading mostly goes forwards.
    for (int index : {page_ + 1, page_ - 1}) {
        if (index < 0 || index >= pageCount()) continue;
        int w, h;
        double scale;
        pageSize(index, w, h, scale);
        if (findRendered(index, w, h)) continue;
        // Keep the current page at the front of the list so it is dropped last.
        rendered(index);
        rendered(page_);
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
