# minipdf

A PDF viewer with its own parser, fonts and drawing, built from scratch. The only library it uses
is SDL2, for the window.

So far it opens PDF files, plain or compressed (Flate content, object streams, cross-reference
streams), shows their text in a built-in font at the positions the file gives, and turns pages.
Shapes, images and the fonts inside files are next. `FEATURES.md` lists what works, what is
known to be wrong and what is planned; `CHANGELOG.md` has the history; `DESIGN.md` explains how
it is built.

![Page 1 of the sample file](docs/sample-page1.png)

## Build

    cmake -S . -B build -G Ninja && cmake --build build

## Use

`mkpdf` writes sample files to try it on:

    ./build/mkpdf tour scratch/tour.pdf      # also: hello OUT.pdf, book N OUT.pdf
    ./build/minipdf scratch/tour.pdf

That file is plain PDF 1.4 that can be read in a text editor. `mkpdf --flate ...` compresses the
pages' content, and `mkpdf --packed ...` writes what newer programs write: the content
compressed, and the objects and the cross-reference data packed into compressed streams. All
three show the same pages:

    ./build/mkpdf --packed book 3000 scratch/book.pdf
    ./build/minipdf scratch/book.pdf

| Keys | |
| --- | --- |
| Right, Down, PageDown, Space, N, J | next page |
| Left, Up, PageUp, Backspace, P, K, Shift+Space | previous page |
| Home, End | first and last page |
| Q, Escape | quit |

The mouse wheel also turns pages.

## Script mode

A script runs commands against the same viewer and window that the keyboard drives, then exits:

    ./build/minipdf scratch/tour.pdf -e "info; dump; save scratch/page1.png"
    ./build/minipdf --no-window -e "open scratch/tour.pdf; page 2; text; save scratch/page2.png 150"

`info` prints what was read from the file, `dump` what was read from the current page (fonts,
every text run with its position, and what was not drawn), `text` the page's text. `save` writes
the page as PNG or PPM. `--no-window` needs no display. `./build/minipdf --help` lists all
commands. Without a real screen, run the window under `xvfb-run -a`.

## Damaged files

A file whose cross-reference data is missing, wrong or cut off is opened by reading through it
for its objects, inside object streams too, and `info` says so. When a file cannot be opened at all the window says why
instead of not appearing; a page that cannot be shown says why instead of coming up empty, and a
page whose content is damaged part way is shown as far as it goes and marked. With a script, the reason is printed and the
exit status is 1. `mkpdf broken KIND OUT.pdf` writes damaged copies of the sample file to try:

    ./build/mkpdf broken truncated scratch/truncated.pdf   # also: shifted, notrailer, badpage, stub
    ./build/minipdf scratch/truncated.pdf
    ./build/mkpdf broken badflate scratch/badflate.pdf     # damaged compressed data; also: badobjects, badxref
    ./build/minipdf scratch/badflate.pdf

| | | |
| --- | --- | --- |
| ![A file that cannot be opened](docs/broken/stub-window.png) | ![A page that cannot be shown](docs/broken/badpage-page2.png) | ![A page whose compressed content is damaged](docs/packed/badflate-page2.png) |

## Tests

    cd build && ctest

`./build/minipdf_tests NAME` runs only the tests whose name contains NAME. To check for memory
errors, build with sanitizers into `build/asan`:

    cmake -S . -B build/asan -G Ninja -DMINIPDF_SANITIZE=ON && cmake --build build/asan
    ./build/asan/minipdf_tests
