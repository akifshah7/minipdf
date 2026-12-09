#pragma once

#include <string>

#include "view/viewer.h"

struct SDL_Window;
union SDL_Event;

namespace minipdf {

// The SDL window: it turns key and window events into viewer commands, the
// mouse wheel into scrolling, and copies the viewer's frame to the screen. All drawing is done by the
// viewer; nothing here knows about PDF.
class Window {
public:
    explicit Window(Viewer& viewer);
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    // Opens a window sized for the viewer's current page.
    bool create(std::string* error);
    void resize(int width, int height);

    // Shows the viewer's frame if it changed since the last call.
    void present();

    // Handles the events that are waiting, after waiting up to `waitMs` for
    // the first one. Returns false once the user has asked to quit.
    bool pump(int waitMs);

    // Runs until the user quits. Sleeps when there is nothing to do.
    void runLoop();

    // Copies what the window currently holds.
    bool screenshot(Pixmap& out, std::string* error);

    // The command bound to a key (an SDL keycode), with Shift or Ctrl held.
    static Command commandForKey(int keycode, bool shift, bool ctrl = false);

private:
    void handle(const SDL_Event& event);

    Viewer& viewer_;
    SDL_Window* window_ = nullptr;
    bool sdlStarted_ = false;
    bool quit_ = false;
    bool exposed_ = true;  // the screen needs the frame again
    double wheel_ = 0;     // scrolling asked for by the wheel and not done yet, in pixels:
    double wheelX_ = 0;    // down, and sideways
    std::string title_;
};

}  // namespace minipdf
