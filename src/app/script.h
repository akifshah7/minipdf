#pragma once

#include <memory>
#include <ostream>
#include <string>

#include "app/window.h"
#include "view/viewer.h"

namespace minipdf {

// One run of the program: the viewer and, unless running without one, its
// window.
struct Session {
    Viewer viewer;
    std::unique_ptr<Window> window;
    bool useWindow = true;

    // Opens a document and, the first time, the window.
    bool open(const std::string& path, std::string* error);
    // Opens the window if there is to be one and it is not open yet. With no
    // document, it shows why the file could not be opened.
    bool showWindow(std::string* error);
};

// The text printed by --help for the script commands.
extern const char* const kScriptHelp;

// Runs script commands, separated by newlines or semicolons, against the
// session. They go through the same Viewer and Window as keyboard input does.
// Stops at the first command that fails and returns false with `error` set.
// A command that needs the page's content (dump, text, save, timing) fails on
// a page that cannot be shown; screenshot does not, since the window shows the
// reason. find, which reads every page, prints the hits of the pages it can
// read and then fails if there was one it could not.
bool runScript(Session& session, const std::string& script, std::ostream& out, std::string* error);

}  // namespace minipdf
