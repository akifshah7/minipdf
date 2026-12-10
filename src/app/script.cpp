#include "app/script.h"

#include <SDL.h>

#include <cstdlib>
#include <vector>

#include "app/report.h"
#include "base/utf8.h"
#include "pdf/search.h"
#include "pdf/text.h"

namespace minipdf {

const char* const kScriptHelp =
    "  open FILE          open a PDF file\n"
    "  page N             go to page N (the first page is 1)\n"
    "  next, prev         go one page forwards or back\n"
    "  first, last        go to the first or last page\n"
    "  scroll N           scroll down by N pixels, or up when N is negative\n"
    "  zoom width         show every page at the scale at which the widest fills the\n"
    "                     window across (this is how a file opens)\n"
    "  zoom page          show each page as large as fits in the window whole\n"
    "  zoom in, zoom out  make the pages a step larger or smaller, with the middle\n"
    "                     of the window kept where it is\n"
    "  key NAME           press a key, e.g. Down, PageUp, Right, Home, Q, Shift+Space,\n"
    "                     Ctrl+Plus, Ctrl+Minus\n"
    "  resize W H         set the window size in pixels\n"
    "  save FILE [DPI]    save the current page as a picture (.png or .ppm): the\n"
    "                     whole page at the size the window shows it, or at DPI\n"
    "                     dots per inch\n"
    "  screenshot FILE    save the whole window\n"
    "  info               print what was read from the file as a whole\n"
    "  dump               print what was read from the current page\n"
    "  text               print the text of the current page, in the order it is\n"
    "                     read in\n"
    "  glyphs             print every glyph of the current page: where it starts,\n"
    "                     how far it advances, its size, font, code and text\n"
    "  find WORD          print every place in the document whose text has WORD,\n"
    "                     whichever case its letters are in: the page, where on\n"
    "                     it the hit starts, how long it is, the size of its type\n"
    "                     and its text. Several words in quotes are found across\n"
    "                     a line break as well, and a word where the page divides\n"
    "                     it with a hyphen at the end of a line\n"
    "  font NAME          print what was read from the program a font of the page\n"
    "                     embeds: its tables, its code maps and the glyph of each\n"
    "                     code. NAME is the font's name in `dump`, such as F1\n"
    "  outlines NAME [N]  print the outlines of that program's glyphs in the units of\n"
    "                     the font: all of them, or only glyph number N\n"
    "  timing             print how long the file took to open and the current\n"
    "                     page takes to read and draw\n"
    "  wait MS            keep the window up for MS milliseconds\n"
    "  quit               stop\n";

namespace {

// Splits a script into commands, and each command into words. Double quotes
// keep spaces and semicolons in a word; '#' starts a comment.
std::vector<std::vector<std::string>> splitScript(const std::string& script) {
    std::vector<std::vector<std::string>> commands;
    std::vector<std::string> words;
    std::string word;
    bool inWord = false, inQuotes = false, inComment = false;
    auto endWord = [&] {
        if (inWord) words.push_back(word);
        word.clear();
        inWord = false;
    };
    auto endCommand = [&] {
        endWord();
        if (!words.empty()) commands.push_back(words);
        words.clear();
    };
    for (char c : script) {
        if (inComment) {
            if (c == '\n') inComment = false;
            else continue;
        }
        if (inQuotes) {
            if (c == '"') inQuotes = false;
            else word += c;
        } else if (c == '"') {
            inQuotes = true;
            inWord = true;
        } else if (c == '\n' || c == ';') {
            endCommand();
        } else if (c == '#' && !inWord) {
            inComment = true;
        } else if (c == ' ' || c == '\t' || c == '\r') {
            endWord();
        } else {
            word += c;
            inWord = true;
        }
    }
    endCommand();
    return commands;
}

bool parseInt(const std::string& s, int& out) {
    if (s.empty() || s.size() > 9) return false;
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    if (*end != '\0') return false;
    out = static_cast<int>(v);
    return true;
}

}  // namespace

bool Session::open(const std::string& path, std::string* error) {
    if (!viewer.open(path, error)) return false;
    return showWindow(error);
}

bool Session::showWindow(std::string* error) {
    if (!useWindow || window) return true;
    window = std::make_unique<Window>(viewer);
    if (!window->create(error)) {
        window.reset();
        return false;
    }
    return true;
}

bool runScript(Session& session, const std::string& script, std::ostream& out, std::string* error) {
    Viewer& viewer = session.viewer;
    for (const std::vector<std::string>& words : splitScript(script)) {
        const std::string& name = words[0];
        const size_t args = words.size() - 1;
        auto fail = [&](const std::string& why) {
            *error = name + ": " + why;
            return false;
        };
        auto wrongArguments = [&](const char* usage) { return fail(std::string("expected \"") + usage + "\""); };
        // For the commands that give out what is on the page: true, with the
        // error set, when the current page cannot be shown.
        auto pageFailed = [&] {
            const std::string& why = viewer.content(viewer.currentPage())->error;
            if (why.empty()) return false;
            *error = name + ": page " + std::to_string(viewer.currentPage() + 1) + " cannot be shown: " + why;
            return true;
        };

        if (name == "quit") return true;
        if (name == "open") {
            if (args != 1) return wrongArguments("open FILE");
            std::string why;
            if (!session.open(words[1], &why)) {
                *error = why;
                return false;
            }
        } else if (!viewer.hasDocument()) {
            return fail("no file is open; use \"open FILE\" first");
        } else if (name == "page") {
            int n = 0;
            if (args != 1 || !parseInt(words[1], n)) return wrongArguments("page N");
            if (n < 1 || n > viewer.pageCount()) {
                return fail("there is no page " + words[1] + "; the file has " + std::to_string(viewer.pageCount()));
            }
            viewer.goToPage(n - 1);
        } else if (name == "next") {
            viewer.run(Command::NextPage);
        } else if (name == "prev") {
            viewer.run(Command::PreviousPage);
        } else if (name == "first") {
            viewer.run(Command::FirstPage);
        } else if (name == "last") {
            viewer.run(Command::LastPage);
        } else if (name == "scroll") {
            int pixels = 0;
            if (args != 1 || !parseInt(words[1], pixels)) return wrongArguments("scroll PIXELS");
            viewer.scrollBy(pixels);
        } else if (name == "zoom") {
            if (args == 1 && words[1] == "width") viewer.setZoom(Zoom::FitWidth);
            else if (args == 1 && words[1] == "page") viewer.setZoom(Zoom::FitPage);
            else if (args == 1 && words[1] == "in") viewer.zoomBy(1);
            else if (args == 1 && words[1] == "out") viewer.zoomBy(-1);
            else return wrongArguments("zoom width|page|in|out");
        } else if (name == "key") {
            if (args != 1) return wrongArguments("key NAME");
            // Ctrl+ and Shift+ before the key's name, and Plus and Minus for
            // the keys SDL calls + and -.
            std::string keyName = words[1];
            bool shift = false, ctrl = false;
            for (;;) {
                if (keyName.size() > 5 && keyName.compare(0, 5, "Ctrl+") == 0) {
                    ctrl = true;
                    keyName.erase(0, 5);
                } else if (keyName.size() > 6 && keyName.compare(0, 6, "Shift+") == 0) {
                    shift = true;
                    keyName.erase(0, 6);
                } else {
                    break;
                }
            }
            if (keyName == "Plus") keyName = "+";
            if (keyName == "Minus") keyName = "-";
            const SDL_Keycode key = SDL_GetKeyFromName(keyName.c_str());
            if (key == SDLK_UNKNOWN) return fail("there is no key called " + words[1]);
            if (!viewer.run(Window::commandForKey(key, shift, ctrl))) return true;
        } else if (name == "resize") {
            int w = 0, h = 0;
            if (args != 2 || !parseInt(words[1], w) || !parseInt(words[2], h) || w < 64 || h < 64) {
                return wrongArguments("resize WIDTH HEIGHT");
            }
            if (session.window) session.window->resize(w, h);
            else viewer.setViewport(w, h);
        } else if (name == "save") {
            int dpi = 0;
            if (args < 1 || args > 2 || (args == 2 && (!parseInt(words[2], dpi) || dpi < 8 || dpi > 1200))) {
                return wrongArguments("save FILE [DPI]");
            }
            if (pageFailed()) return false;
            std::string why;
            bool ok;
            if (args == 2) {
                const pdf::Document::Page& page = viewer.document().page(viewer.currentPage());
                if (page.shownWidth() * page.shownHeight() * (dpi / 72.0) * (dpi / 72.0) > 2e8) {
                    return fail("the picture would have more than 200 million pixels; use a lower DPI");
                }
                ok = viewer.renderPage(viewer.currentPage(), dpi / 72.0).save(words[1], &why);
            } else {
                // A page far taller than it is wide is as large as its width in the window makes it.
                const pdf::Document::Page& page = viewer.document().page(viewer.currentPage());
                if (page.shownWidth() * page.shownHeight() * viewer.scale() * viewer.scale() > 2e8) {
                    return fail("the picture would have more than 200 million pixels; give a DPI");
                }
                ok = viewer.pageImage().save(words[1], &why);
            }
            if (!ok) return fail(why);
        } else if (name == "screenshot") {
            if (args != 1) return wrongArguments("screenshot FILE");
            std::string why;
            Pixmap shot;
            if (session.window) {
                session.window->present();
                if (!session.window->screenshot(shot, &why)) return fail(why);
            } else {
                shot = viewer.frame();
            }
            if (!shot.save(words[1], &why)) return fail(why);
        } else if (name == "info") {
            printDocumentInfo(viewer, out);
        } else if (name == "dump") {
            printPageDump(viewer, viewer.currentPage(), out);
            if (pageFailed()) {
                out.flush();
                return false;
            }
        } else if (name == "text") {
            if (pageFailed()) return false;
            out << pdf::extractText(viewer.content(viewer.currentPage())->list);
        } else if (name == "glyphs") {
            if (pageFailed()) return false;
            printPageGlyphs(viewer, viewer.currentPage(), out);
        } else if (name == "find") {
            if (args != 1 || pdf::foldForSearch(decodeUtf8(words[1])).empty()) return wrongArguments("find WORD");
            std::string why;
            if (!printHits(viewer, words[1], out, &why)) {
                out.flush();
                return fail(why);
            }
        } else if (name == "font") {
            if (args != 1) return wrongArguments("font NAME");
            if (pageFailed()) return false;
            std::string why;
            if (!printFontProgram(viewer, viewer.currentPage(), words[1], out, &why)) return fail(why);
        } else if (name == "outlines") {
            int glyph = -1;
            if (args < 1 || args > 2 || (args == 2 && (!parseInt(words[2], glyph) || glyph < 0))) {
                return wrongArguments("outlines NAME [GLYPH]");
            }
            if (pageFailed()) return false;
            std::string why;
            if (!printOutlines(viewer, viewer.currentPage(), words[1], glyph, out, &why)) {
                out.flush();
                return fail(why);
            }
        } else if (name == "timing") {
            if (pageFailed()) return false;
            printTiming(viewer, viewer.currentPage(), out);
        } else if (name == "wait") {
            int ms = 0;
            if (args != 1 || !parseInt(words[1], ms) || ms < 0 || ms > 600000) return wrongArguments("wait MILLISECONDS");
            if (session.window) {
                const Uint32 until = SDL_GetTicks() + static_cast<Uint32>(ms);
                for (;;) {
                    session.window->present();
                    const Sint32 left = static_cast<Sint32>(until - SDL_GetTicks());
                    if (left <= 0) break;
                    if (!session.window->pump(left)) return true;
                }
            }
        } else {
            return fail("unknown command; see minipdf --help");
        }

        out.flush();
        // Keep the window in step, so a screenshot or an onlooker sees each command's effect.
        if (session.window) {
            session.window->present();
            if (!session.window->pump(0)) return true;
            session.window->present();
        }
    }
    return true;
}

}  // namespace minipdf
