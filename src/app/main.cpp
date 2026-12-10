#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "app/script.h"

namespace {

const char* const kUsage =
    "minipdf " MINIPDF_VERSION " - a PDF viewer\n"
    "\n"
    "  minipdf FILE.pdf                    open the viewer\n"
    "  minipdf [FILE.pdf] -e \"COMMANDS\"    run script commands, then exit\n"
    "  minipdf [FILE.pdf] --script FILE    the same, with the commands in a file (- for standard input)\n"
    "\n"
    "It shows the text, the filled shapes, the lines and the pictures in grey and\n"
    "in colour of a PDF file, and scrolls and zooms through its pages. With a\n"
    "script it prints a file's text, searches it, saves pages as pictures, takes\n"
    "pages out into a file of their own and highlights text in the file. For\n"
    "example, pages 10 to 14 of a file as a file of their own, with no window:\n"
    "  minipdf --no-window FILE.pdf -e \"extract 10-14 PART.pdf\"\n"
    "and a phrase on page 12 highlighted, in a file that any viewer shows it in:\n"
    "  minipdf --no-window FILE.pdf -e 'highlight 12 \"some words\" MARKED.pdf'\n"
    "\n"
    "Files may be plain or compressed, and locked against printing or changing, as\n"
    "long as they open without a password (RC4 encryption; a file that needs a\n"
    "password, or is encrypted with AES, is refused and says so). A damaged file\n"
    "is opened as far as it can be. When a file cannot be opened, or a page cannot\n"
    "be shown, the window says why; with a script, the reason is printed and the\n"
    "exit status is 1.\n"
    "\n"
    "Not shown yet: pictures packed as JPEG, JPEG 2000 or fax, pictures with a\n"
    "palette or in CMYK, and image masks (dump says which a page has); patterns\n"
    "and shadings; annotations. Clipping paths are not applied, and dashed lines\n"
    "are drawn solid. Only TrueType fonts in the file are drawn as themselves; all\n"
    "other text is in a built-in sans-serif font, at the widths the file gives.\n"
    "Search is the find command of a script.\n"
    "\n"
    "Options:\n"
    "  -e COMMANDS    run these script commands, then exit\n"
    "  --script FILE  the same, with the commands in a file (- for standard input)\n"
    "  --no-window    with a script: do not open a window (works without a display)\n"
    "  --help, -h     show this text\n"
    "  --version      show the version\n"
    "\n"
    "Exit status: 0; 1 when the file cannot be opened or a script command fails;\n"
    "2 when the options are wrong.\n"
    "\n"
    "The window shows the pages one under the other. A file opens fitted to the\n"
    "width of the window, and the title names the page most in view.\n"
    "\n"
    "Keys:\n"
    "  Down, J and Up, K                        scroll a few lines\n"
    "  PageDown, Space                          scroll down a windowful\n"
    "  PageUp, Backspace, Shift+Space           scroll up a windowful\n"
    "  N and P                                  next and previous page\n"
    "  Right and Left                           the same; where zooming in has made the pages\n"
    "                                           wider than the window, scroll sideways\n"
    "  L and H                                  scroll sideways\n"
    "  Home, End                                first and last page\n"
    "  Ctrl+Plus, Ctrl+Minus                    zoom in and out a step, about the middle of\n"
    "                                           the window (the plus may be = or the keypad's)\n"
    "  W, Ctrl+0                                fit width: every page at the scale at which\n"
    "                                           the widest fills the window across\n"
    "  F                                        fit page: each page whole in the window\n"
    "  Q, Escape                                quit\n"
    "  The mouse wheel scrolls; with Shift held, or turned sideways, it scrolls sideways.\n"
    "\n"
    "Script commands, separated by newlines or semicolons. A word with spaces in it\n"
    "goes in double quotes, and # starts a comment that runs to the end of its line.\n"
    "All but open and quit need a file, given on the command line or opened by\n"
    "the script:\n";

int usageError(const std::string& message) {
    std::cerr << "minipdf: " << message << "\nTry: minipdf --help\n";
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    std::string file, script;
    bool haveScript = false, noWindow = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            std::cout << kUsage << minipdf::kScriptHelp;
            return 0;
        } else if (arg == "--version") {
            std::cout << "minipdf " MINIPDF_VERSION "\n";
            return 0;
        } else if (arg == "--no-window") {
            noWindow = true;
        } else if (arg == "-e" || arg == "--script") {
            if (i + 1 >= argc) return usageError(arg + " needs a value");
            if (haveScript) return usageError("give only one of -e and --script");
            haveScript = true;
            const std::string value = argv[++i];
            if (arg == "-e") {
                script = value;
            } else if (value == "-") {
                script.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
            } else {
                std::ifstream in(value, std::ios::binary);
                if (!in) {
                    std::cerr << "minipdf: cannot read the script " << value << "\n";
                    return 1;
                }
                script.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
        } else if (arg.size() > 1 && arg[0] == '-') {
            return usageError("unknown option " + arg);
        } else if (file.empty()) {
            file = arg;
        } else {
            return usageError("only one file can be opened");
        }
    }

    if (noWindow && !haveScript) return usageError("--no-window needs a script (-e or --script)");
    if (file.empty() && !haveScript) {
        std::cerr << kUsage << minipdf::kScriptHelp;
        return 2;
    }

    minipdf::Session session;
    session.useWindow = !noWindow;
    std::string error;
    if (!file.empty() && !session.open(file, &error)) {
        std::cerr << "minipdf: " << error << "\n";
        // Without a script someone is looking at the screen, not the
        // terminal: the window opens anyway and says why there is no page.
        if (!haveScript && !session.viewer.hasDocument() && session.showWindow(&error)) {
            session.window->runLoop();
        }
        return 1;
    }

    if (haveScript) {
        if (!minipdf::runScript(session, script, std::cout, &error)) {
            std::cout.flush();
            std::cerr << "minipdf: " << error << "\n";
            return 1;
        }
        std::cout.flush();
        return 0;
    }

    session.window->runLoop();
    return 0;
}
