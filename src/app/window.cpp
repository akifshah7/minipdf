#include "app/window.h"

#include <SDL.h>

#include <algorithm>
#include <cmath>

namespace minipdf {

Window::Window(Viewer& viewer) : viewer_(viewer) {}

Window::~Window() {
    if (window_) SDL_DestroyWindow(window_);
    if (sdlStarted_) SDL_Quit();
}

bool Window::create(std::string* error) {
    // SDL asks desktop compositors to switch off for its windows by default,
    // which is meant for games.
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        if (error) *error = std::string("cannot start the display: ") + SDL_GetError();
        return false;
    }
    sdlStarted_ = true;

    SDL_Rect screen{0, 0, 1280, 1024};
    SDL_GetDisplayUsableBounds(0, &screen);
    int height = std::clamp(static_cast<int>(screen.h * 0.9), 240, 1200);
    int width = 800;
    if (viewer_.hasDocument()) {
        // As high as the first page inside its margins and as wide as the
        // widest, at one scale: fitted to that width, the first page has
        // the window to itself.
        const pdf::Document::Page& page = viewer_.document().page(viewer_.currentPage());
        width = static_cast<int>((height - 24) * viewer_.widestPage() / page.shownHeight()) + 24;
    } else if (!viewer_.openProblem().empty()) {
        // Only a notice to show: a window the size of a dialog.
        width = 680;
        height = std::min(height, 300);
    }
    width = std::clamp(width, 320, std::max(320, static_cast<int>(screen.w * 0.9)));

    title_ = viewer_.title();
    window_ = SDL_CreateWindow(title_.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height,
                               SDL_WINDOW_RESIZABLE);
    if (!window_) {
        if (error) *error = std::string("cannot open a window: ") + SDL_GetError();
        return false;
    }
    present();
    return true;
}

void Window::resize(int width, int height) {
    if (!window_) return;
    SDL_SetWindowSize(window_, std::clamp(width, 64, 16384), std::clamp(height, 64, 16384));
    exposed_ = true;
    pump(0);
    present();
}

void Window::present() {
    if (!window_) return;
    SDL_Surface* screen = SDL_GetWindowSurface(window_);
    if (!screen) return;
    viewer_.setViewport(screen->w, screen->h);
    if (!viewer_.needsRedraw() && !exposed_) return;

    const Pixmap& frame = viewer_.frame();
    SDL_Surface* source = SDL_CreateRGBSurfaceWithFormatFrom(const_cast<uint32_t*>(frame.px.data()), frame.w,
                                                             frame.h, 32, frame.w * 4, SDL_PIXELFORMAT_RGB888);
    if (source) {
        SDL_BlitSurface(source, nullptr, screen, nullptr);
        SDL_FreeSurface(source);
        SDL_UpdateWindowSurface(window_);
    }
    exposed_ = false;

    const std::string title = viewer_.title();
    if (title != title_) {
        title_ = title;
        SDL_SetWindowTitle(window_, title_.c_str());
    }
}

Command Window::commandForKey(int keycode, bool shift, bool ctrl) {
    if (ctrl) {
        switch (keycode) {
            // Ctrl and the key that has the plus on it, with or without Shift.
            case SDLK_PLUS: case SDLK_EQUALS: case SDLK_KP_PLUS:
                return Command::ZoomIn;
            case SDLK_MINUS: case SDLK_KP_MINUS:
                return Command::ZoomOut;
            case SDLK_0: case SDLK_KP_0:
                return Command::FitWidth;
            default:
                break;
        }
    }
    switch (keycode) {
        case SDLK_DOWN: case SDLK_j:
            return Command::ScrollDown;
        case SDLK_UP: case SDLK_k:
            return Command::ScrollUp;
        case SDLK_PAGEDOWN:
            return Command::ScreenDown;
        case SDLK_SPACE:
            return shift ? Command::ScreenUp : Command::ScreenDown;
        case SDLK_PAGEUP: case SDLK_BACKSPACE:
            return Command::ScreenUp;
        case SDLK_n:
            return Command::NextPage;
        case SDLK_p:
            return Command::PreviousPage;
        case SDLK_RIGHT:
            return Command::Right;
        case SDLK_LEFT:
            return Command::Left;
        case SDLK_l:
            return Command::PanRight;
        case SDLK_h:
            return Command::PanLeft;
        case SDLK_w:
            return Command::FitWidth;
        case SDLK_f:
            return Command::FitPage;
        case SDLK_HOME:
            return Command::FirstPage;
        case SDLK_END:
            return Command::LastPage;
        case SDLK_q: case SDLK_ESCAPE:
            return Command::Quit;
        default:
            return Command::None;
    }
}

void Window::handle(const SDL_Event& event) {
    switch (event.type) {
        case SDL_QUIT:
            quit_ = true;
            break;
        case SDL_KEYDOWN:
            if (!viewer_.run(commandForKey(event.key.keysym.sym, (event.key.keysym.mod & KMOD_SHIFT) != 0,
                                           (event.key.keysym.mod & KMOD_CTRL) != 0))) {
                quit_ = true;
            }
            break;
        case SDL_MOUSEWHEEL: {
            // A touchpad sends parts of a notch, and both ways at once; what
            // is less than a pixel is kept for the next event. With Shift
            // held, a wheel that only turns one way scrolls sideways.
            const double notch = 3 * viewer_.scrollStep();
            double down = -static_cast<double>(event.wheel.preciseY) * notch;
            double across = static_cast<double>(event.wheel.preciseX) * notch;
            if (SDL_GetModState() & KMOD_SHIFT) {
                across += down;
                down = 0;
            }
            wheel_ += down;
            wheelX_ += across;
            const double wholeDown = std::trunc(wheel_), wholeAcross = std::trunc(wheelX_);
            wheel_ -= wholeDown;
            wheelX_ -= wholeAcross;
            viewer_.scrollBy(static_cast<long long>(wholeDown));
            viewer_.scrollSideways(static_cast<long long>(wholeAcross));
            break;
        }
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_EXPOSED || event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                exposed_ = true;
            }
            break;
        default:
            break;
    }
}

bool Window::pump(int waitMs) {
    SDL_Event event;
    int got = waitMs > 0 ? SDL_WaitEventTimeout(&event, waitMs) : SDL_PollEvent(&event);
    while (got) {
        handle(event);
        got = SDL_PollEvent(&event);
    }
    return !quit_;
}

void Window::runLoop() {
    bool idle = true;  // there may be pages to prepare ahead
    present();
    while (!quit_) {
        // Wait for input when there is nothing else to do; otherwise only
        // look, so that preparing the next page never delays a key press.
        SDL_Event event;
        int got = idle ? SDL_PollEvent(&event) : SDL_WaitEvent(&event);
        // Take everything that is waiting before drawing: holding a key down
        // then skips pages instead of queueing them up.
        while (got) {
            handle(event);
            got = SDL_PollEvent(&event);
        }
        if (quit_) break;
        if (viewer_.needsRedraw() || exposed_) {
            present();
            idle = true;
        } else if (idle) {
            idle = viewer_.idleWork();
        }
    }
}

bool Window::screenshot(Pixmap& out, std::string* error) {
    SDL_Surface* screen = window_ ? SDL_GetWindowSurface(window_) : nullptr;
    SDL_Surface* copy = screen ? SDL_ConvertSurfaceFormat(screen, SDL_PIXELFORMAT_RGB888, 0) : nullptr;
    if (!copy) {
        if (error) *error = "cannot read the window contents";
        return false;
    }
    out = Pixmap(copy->w, copy->h, 0xFF000000);
    for (int y = 0; y < copy->h; ++y) {
        const uint32_t* row = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(copy->pixels) + y * copy->pitch);
        for (int x = 0; x < copy->w; ++x) out.px[static_cast<size_t>(y) * copy->w + x] = 0xFF000000 | row[x];
    }
    SDL_FreeSurface(copy);
    return true;
}

}  // namespace minipdf
