#include "app/script.h"

#include <SDL.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <initializer_list>
#include <string_view>
#include <vector>

#include "app/report.h"
#include "base/utf8.h"
#include "pdf/error.h"
#include "pdf/extract.h"
#include "pdf/highlight.h"
#include "pdf/search.h"
#include "pdf/text.h"

namespace minipdf {

const char* const kScriptHelp =
    "  open FILE          open a PDF file, in place of the one that is open\n"
    "  page N             go to page N (the first page is 1)\n"
    "  next, prev         go one page forwards or back\n"
    "  first, last        go to the first or last page\n"
    "  scroll N           scroll down by N pixels, or up when N is negative\n"
    "  zoom width         show every page at the scale at which the widest fills the\n"
    "                     window across (this is how a file opens)\n"
    "  zoom page          show each page as large as fits in the window whole\n"
    "  zoom in, zoom out  make the pages a step larger or smaller, with the middle\n"
    "                     of the window kept where it is\n"
    "  key NAME           press one of the keys above, e.g. Down, PageUp, Right, Home,\n"
    "                     L, Q, Shift+Space, Ctrl+Plus, Ctrl+Minus, Ctrl+0\n"
    "  resize W H         set the window size in pixels, 64 at least each way\n"
    "  save FILE [DPI]    save the current page as a picture, a PPM file when FILE\n"
    "                     ends in .ppm and else a PNG file: the whole page at the\n"
    "                     size the window shows it, or at DPI dots per inch (8 to\n"
    "                     1200). A picture has 200 million pixels at most\n"
    "  save PAGES FILE [DPI]\n"
    "                     save each of the pages given (12, 10-14 or 1-3,7) as a\n"
    "                     picture of its own, with the page's number put into\n"
    "                     the name: page.png gives page-10.png, page-11.png, ...\n"
    "                     It prints each name\n"
    "  screenshot FILE    save the window as it is, as a PNG or PPM file\n"
    "  extract PAGES FILE write some of the pages as a PDF file of their own:\n"
    "                     PAGES is one page, a range or a list of them, as in\n"
    "                     12, 10-14 or 1-3,7. The pages are copied as they are\n"
    "                     in the file, with the fonts and everything else they\n"
    "                     use, and it prints what the new file holds\n"
    "  highlight PAGES TEXT FILE\n"
    "                     mark TEXT with a highlighter wherever the pages given\n"
    "                     have it (found as find finds it) and write the file,\n"
    "                     with the highlights in it, as FILE, for other PDF\n"
    "                     viewers to show (minipdf does not draw them yet).\n"
    "                     The file is written as it is, with the highlights\n"
    "                     added at its end; FILE may be the file that is open.\n"
    "                     Several words go in double quotes\n"
    "  info               print what was read from the file as a whole: its size,\n"
    "                     version, objects, title, pages, how it is locked, and\n"
    "                     what was wrong with it\n"
    "  dump               print what was read from the current page: its size,\n"
    "                     fonts, every piece of text, shape and image with its\n"
    "                     place, what was not drawn, and what was wrong with it\n"
    "  text [PAGES]       print the text of the current page, in the order it is\n"
    "                     read in; or of the pages given, one after the other,\n"
    "                     as in text 12, text 10-14 or text 1-3,7\n"
    "  glyphs             print every glyph of the current page: where it starts,\n"
    "                     how far it advances, its size, font, code and text\n"
    "  find WORD          print every place in the document whose text has WORD,\n"
    "                     whichever case its letters are in: the page, where on\n"
    "                     it the hit starts, how long it is, the size of its type\n"
    "                     and its text; then how many hits there are, and how\n"
    "                     much text could not be searched. Several words in\n"
    "                     quotes are found across a line break as well, and a\n"
    "                     word where the page divides it with a hyphen at the\n"
    "                     end of a line\n"
    "  font NAME          print what was read from the program a font of the page\n"
    "                     embeds: its tables, its code maps and the glyph of each\n"
    "                     code. NAME is the font's name in `dump`, such as F1\n"
    "  outlines NAME [N]  print the outlines of that program's glyphs in the units of\n"
    "                     the font: all of them, or only glyph number N\n"
    "  timing             print how long the file took to open and the current\n"
    "                     page takes to read and draw\n"
    "  wait MS            keep the window up for MS milliseconds (600000 at most)\n"
    "  quit               stop the script here\n"
    "dump, text, glyphs, font, outlines, save and timing fail on a page that cannot\n"
    "be shown, as do find and highlight when one is among the pages they read, and\n"
    "extract on a page whose object cannot be read: the script ends there with the\n"
    "reason and exit status 1.\n";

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

std::string counted(int n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

// Writes a file whole, from its parts one after the other, or leaves none
// behind. With `fresh`, it is not written over a file that is there.
bool writeFile(const std::string& path, std::initializer_list<std::string_view> parts, std::string* error,
               bool fresh = false) {
    std::FILE* f = std::fopen(path.c_str(), fresh ? "wbx" : "wb");
    bool ok = f != nullptr;
    for (std::string_view bytes : parts) {
        if (ok && !bytes.empty()) ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    }
    const int problem = errno;
    if (f && std::fclose(f) != 0 && ok) {
        ok = false;
        *error = "cannot write " + path + ": " + std::strerror(errno);
    } else if (!ok) {
        *error = "cannot write " + path + ": " + std::strerror(problem);
    }
    if (!ok && f) std::remove(path.c_str());
    return ok;
}

// The name of the picture of one page out of several: the page's number
// before the ending of the name, with as many digits as the last page of
// the document has, so that the files sort in the order of the pages.
std::string numberedName(const std::string& path, int number, int pageCount) {
    std::string digits = std::to_string(number);
    const size_t width = std::to_string(pageCount).size();
    if (digits.size() < width) digits.insert(0, width - digits.size(), '0');
    const size_t slash = path.find_last_of('/');
    const size_t nameStart = slash == std::string::npos ? 0 : slash + 1;
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || dot <= nameStart) return path + "-" + digits;
    return path.substr(0, dot) + "-" + digits + path.substr(dot);
}

// True for what a list of pages is written with, whether or not it is one.
bool looksLikePages(const std::string& s) {
    return !s.empty() && s.find_first_not_of("0123456789-,") == std::string::npos;
}

// A word of the script as it is said back to whoever wrote it.
std::string quotedWord(const std::string& word) {
    return "\"" + word + "\"";
}

// The time now as a PDF file writes a date.
std::string pdfDate() {
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
    gmtime_r(&now, &utc);
    char text[32];
    std::strftime(text, sizeof text, "D:%Y%m%d%H%M%SZ", &utc);
    return text;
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
    highlights.clear();
    highlightsInFile = 0;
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
            // "save FILE [DPI]" is the current page. "save PAGES FILE [DPI]"
            // is a picture for each page of a list; two words are that when
            // the second is no number, since a number there has always been
            // the DPI.
            const char* usage = "save [PAGES] FILE [DPI]";
            if (args < 1 || args > 3) return wrongArguments(usage);
            int dpi = 0;
            const bool several = args == 3 || (args == 2 && !parseInt(words[2], dpi));
            const bool atDpi = args == 3 || (args == 2 && !several);
            if (several && !looksLikePages(words[1])) return wrongArguments(usage);
            if (atDpi && (!parseInt(words[args], dpi) || dpi < 8 || dpi > 1200)) return wrongArguments(usage);
            const std::string& file = words[several ? 2 : 1];
            std::vector<int> pages{viewer.currentPage()};
            std::string why;
            if (several && !pdf::parsePageList(words[1], viewer.pageCount(), pages, &why)) return fail(why);
            for (int index : pages) {
                const std::string label = "page " + std::to_string(index + 1);
                const std::string& problem = viewer.content(index)->error;
                if (!problem.empty()) {
                    out.flush();
                    return fail(label + " cannot be shown: " + problem);
                }
                // Without a DPI, the size the window shows the page at, which
                // for a page far taller than it is wide can be very large.
                const pdf::Document::Page& page = viewer.document().page(index);
                const double scale = atDpi ? dpi / 72.0 : viewer.scaleOf(index);
                if (page.shownWidth() * page.shownHeight() * scale * scale > 2e8) {
                    out.flush();
                    return fail((several ? label + ": " : std::string()) + "the picture would have more than 200 million pixels; " +
                                (atDpi ? "use a lower DPI" : "give a DPI"));
                }
                const std::string path = several ? numberedName(file, index + 1, viewer.pageCount()) : file;
                const Pixmap picture = viewer.renderPage(index, scale);
                if (!picture.save(path, &why)) {
                    out.flush();
                    return fail(why);
                }
                // The names are made here, so they are said.
                if (several) out << "wrote " << path << ": " << label << ", " << picture.w << " x " << picture.h << " pixels\n";
            }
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
        } else if (name == "extract") {
            if (args != 2) return wrongArguments("extract PAGES FILE");
            std::vector<int> pages;
            std::string why;
            if (!pdf::parsePageList(words[1], viewer.pageCount(), pages, &why)) return fail(why);
            // The open file is read from where it lies on the disk as it is
            // needed, so writing over it would take away what is being copied.
            std::error_code unused;
            if (std::filesystem::equivalent(words[2], viewer.path(), unused)) {
                return fail(words[2] + " is the file that is open; give the pages a file of their own");
            }
            pdf::Extract extract;
            try {
                extract = pdf::extractPages(viewer.document(), pages);
            } catch (const pdf::PdfError& problem) {
                return fail(problem.what());
            }
            if (!writeFile(words[2], {extract.bytes}, &why)) return fail(why);
            out << "wrote " << words[2] << ": " << counted(static_cast<int>(pages.size()), "page", "pages") << " ("
                << words[1] << " of " << viewer.pageCount() << "), " << counted(extract.objects, "object", "objects")
                << ", " << extract.bytes.size() << " bytes\n";
            if (extract.otherPages > 0) {
                out << "  left empty: "
                    << counted(extract.otherPages, "reference to a page that was not taken",
                               "references to pages that were not taken")
                    << "\n";
            }
            if (extract.missing > 0) {
                out << "  left empty: "
                    << counted(extract.missing, "reference to an object that is not in the file or cannot be read",
                               "references to objects that are not in the file or cannot be read")
                    << "\n";
            }
            if (extract.cutOff > 0) {
                out << "  copied as far as it goes: "
                    << counted(extract.cutOff, "stream that is cut off where the file ends",
                               "streams that are cut off where the file ends")
                    << "\n";
            }
        } else if (name == "highlight") {
            const char* usage = "highlight PAGES TEXT FILE";
            if (args != 3 || !looksLikePages(words[1])) return wrongArguments(usage);
            const std::u32string needle = decodeUtf8(words[2]);
            if (pdf::foldForSearch(needle).empty()) return wrongArguments(usage);
            const std::string& file = words[3];
            std::vector<int> pages;
            std::string why;
            if (!pdf::parsePageList(words[1], viewer.pageCount(), pages, &why)) return fail(why);

            // Every place the pages have the text, as `find` lists them.
            // Nothing is printed or written before all of them are read.
            std::vector<pdf::Highlight> added;
            std::vector<std::string> lines;
            size_t unreadable = 0, there = 0;
            int pagesMarked = 0, onlyPage = -1;
            for (int index : pages) {
                const std::shared_ptr<const pdf::PageContent> content = viewer.content(index);
                if (!content->error.empty()) {
                    return fail("page " + std::to_string(index + 1) + " cannot be shown: " + content->error);
                }
                const pdf::PageText text = pdf::pageText(content->list);
                unreadable += content->glyphsLeftOut;
                for (size_t i = 0; i < text.text.size(); ++i) {
                    if (text.text[i] == 0xFFFD && text.source[i].run >= 0) ++unreadable;
                }
                bool marked = false;
                for (const pdf::TextHit& hit : pdf::findText(content->list, text, needle)) {
                    const pdf::Highlight highlight = pdf::highlightOf(index, content->list, text, hit);
                    if (highlight.quads.empty()) continue;
                    auto same = [&](const pdf::Highlight& other) { return pdf::sameHighlight(other, highlight); };
                    // Marking a place twice would lay the colour on twice.
                    const bool already = pdf::hasHighlight(viewer.document(), highlight) ||
                                         std::any_of(session.highlights.begin(), session.highlights.end(), same) ||
                                         std::any_of(added.begin(), added.end(), same);
                    lines.push_back(hitLine(index, content->list, text, hit) + (already ? "  (highlighted already)" : ""));
                    if (already) {
                        ++there;
                        continue;
                    }
                    added.push_back(highlight);
                    marked = true;
                }
                if (marked) {
                    ++pagesMarked;
                    onlyPage = index;
                }
            }
            if (lines.empty()) {
                std::string where = pages.size() == 1 ? "page " + words[1] : "the pages " + words[1];
                if (unreadable > 0) {
                    where += ", of which " + counted(static_cast<int>(unreadable), "character is", "characters are") +
                             " in a font that does not say what they are";
                }
                return fail(quotedWord(words[2]) + " is not in the text of " + where);
            }

            // The file as it is, and after it the highlights made in it
            // since it was opened.
            std::vector<pdf::Highlight> all = session.highlights;
            all.insert(all.end(), added.begin(), added.end());
            pdf::Update update;
            try {
                update = pdf::highlightUpdate(viewer.document(), all, pdfDate());
            } catch (const pdf::PdfError& problem) {
                return fail(problem.what());
            }
            const std::string_view original = viewer.document().bytes();
            std::error_code unused;
            const bool inPlace = std::filesystem::equivalent(file, viewer.path(), unused);
            bool written = true;
            if (!inPlace) {
                if (!writeFile(file, {original, update.bytes}, &why)) return fail(why);
            } else if (all.size() == session.highlightsInFile) {
                written = false;  // the file has all of them
            } else {
                // The open file is read from where it lies on the disk, so
                // it is not written into: the new file is written beside it
                // and then takes its name, whole or not at all.
                const std::string beside = file + ".part";
                if (!writeFile(beside, {original, update.bytes}, &why, true)) return fail(why);
                std::filesystem::permissions(beside, std::filesystem::status(file, unused).permissions(), unused);
                if (std::rename(beside.c_str(), file.c_str()) != 0) {
                    why = "cannot write " + file + ": " + std::strerror(errno);
                    std::remove(beside.c_str());
                    return fail(why);
                }
                session.highlightsInFile = all.size();
            }

            out << hitHeading() << "\n";
            for (const std::string& line : lines) out << line << "\n";
            const std::string before = session.highlights.empty()
                                           ? std::string()
                                           : " and the " + std::to_string(session.highlights.size()) + " made before";
            session.highlights = std::move(all);
            const std::string made =
                added.empty() ? "no new highlight"
                              : counted(static_cast<int>(added.size()), "highlight", "highlights") + " on " +
                                    (pagesMarked == 1 ? "page " + std::to_string(onlyPage + 1)
                                                      : std::to_string(pagesMarked) + " pages");
            if (written) {
                out << "wrote " << file << ": " << made << before << ", " << original.size() + update.bytes.size()
                    << " bytes (" << update.bytes.size() << " added)\n";
            } else {
                out << file << " is left as it is: " << made << "\n";
            }
        } else if (name == "info") {
            printDocumentInfo(viewer, out);
        } else if (name == "dump") {
            printPageDump(viewer, viewer.currentPage(), out);
            if (pageFailed()) {
                out.flush();
                return false;
            }
        } else if (name == "text") {
            if (args > 1) return wrongArguments("text [PAGES]");
            if (args == 0) {
                if (pageFailed()) return false;
                out << pdf::extractText(viewer.content(viewer.currentPage())->list);
            } else {
                // The pages of a list one after the other, as going to each
                // and asking for its text would print them; the current page
                // stays where it is.
                std::vector<int> pages;
                std::string why;
                if (!pdf::parsePageList(words[1], viewer.pageCount(), pages, &why)) return fail(why);
                for (int index : pages) {
                    const std::shared_ptr<const pdf::PageContent> content = viewer.content(index);
                    if (!content->error.empty()) {
                        out.flush();
                        return fail("page " + std::to_string(index + 1) + " cannot be shown: " + content->error);
                    }
                    out << pdf::extractText(content->list);
                }
            }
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
