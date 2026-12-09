# minipdf

A PDF viewer with its own parser, fonts and drawing, built from scratch. The only library it uses
is SDL2, for the window.

So far it opens PDF files, plain or compressed (Flate, LZW, ASCII85, ASCIIHex and RunLength
streams, object streams, cross-reference streams), shows their text in a built-in font at the
positions the file gives, and turns pages. Text is complete for simple fonts: spacing, scaling,
rise and kerning, the eight render modes, the 14 standard fonts with their real widths, the
Latin encodings, `/Differences` and `/ToUnicode` maps. Composite fonts, which most files use
now, are read with `/Identity-H`, `/Identity-V` or a CMap of the file's own: codes of one to
four bytes, `/W` widths, the text from their `/ToUnicode` maps, and vertical writing.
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

`mkpdf --filters LIST ...` packs the content with the older filters instead, alone, with a
predictor, or one inside another, in the order a reader undoes them; `dump` says what a page is
packed with:

    ./build/mkpdf --filters lzw tour scratch/lzw.pdf               # also: hex, a85, rl, flate
    ./build/mkpdf --filters a85,flate:png tour scratch/chain.pdf   # also: lzw:tiff, lzw:late
    ./build/minipdf --no-window scratch/chain.pdf -e "dump; text"

| Keys | |
| --- | --- |
| Right, Down, PageDown, Space, N, J | next page |
| Left, Up, PageUp, Backspace, P, K, Shift+Space | previous page |
| Home, End | first and last page |
| Q, Escape | quit |

The mouse wheel also turns pages.

## Text

`mkpdf text` writes a page that uses everything text can use, and `mkpdf glyphs` a chart of the
510 characters of the built-in font:

    ./build/mkpdf text scratch/text.pdf
    ./build/minipdf --no-window scratch/text.pdf -e "text; save scratch/text.png 110"

Below, that page as minipdf draws it (left) and as Ghostscript does (right). The letter shapes
differ, since minipdf draws every font with its own; where each letter stands does not. Where
Ghostscript and Python are installed, `ctest` compares the place, advance and text of every
glyph with Ghostscript's (`tests/compare_with_ghostscript.py`); they agree to 0.01 pt.

![The text sample in minipdf and in Ghostscript](docs/text/text-sample-and-ghostscript.png)

`mkpdf composite` writes a page set in composite fonts: CIDs numbered three ways, both forms of
`/W`, maps of every form, and running text justified with `TJ`.

    ./build/mkpdf composite scratch/composite.pdf
    ./build/minipdf --no-window scratch/composite.pdf -e "dump; text; save scratch/composite.png 110"

![The composite font sample in minipdf](docs/text/composite-sample.png)

The fonts of that file are not embedded, so Ghostscript draws almost none of it; what it is
compared with here is where Ghostscript puts each glyph and what text it reads, which agree.
A composite font says what its characters are only in its `/ToUnicode` map. Without one, or
with one that is damaged, minipdf puts every glyph in its place as a box and says which font it
is and why, in `dump` and in a strip under the page:

    ./build/mkpdf broken nomap scratch/nomap.pdf     # also: badmap, --flate broken badmap
    ./build/minipdf scratch/nomap.pdf

![A page whose fonts have no ToUnicode map](docs/text/composite-no-map-window.png)

`mkpdf cmaps` writes a page of the rest of composite fonts: CMaps in the file with codes of
one, two and four bytes in one string, CMaps that build on another, and text that runs from top
to bottom.

    ./build/mkpdf cmaps scratch/cmaps.pdf
    ./build/minipdf --no-window scratch/cmaps.pdf -e "dump; text; save scratch/cmaps.png 110"

![The CMap and vertical writing sample in minipdf](docs/text/cmaps-sample.png)

Bytes in a string that are no code of the font's CMap are passed over without shifting the text
after them, and `dump` counts them; a damaged CMap is read as far as it goes:

    ./build/mkpdf broken badcode scratch/badcode.pdf   # also: badcmap, --flate broken badcmap
    ./build/minipdf --no-window scratch/badcode.pdf -e "dump; text"

The widths of the 14 standard fonts, the encodings and the glyph names are tables made from
Ghostscript's fonts by `scripts/make_font_tables.py`. Ghostscript is used to make those tables and
by the tests; the viewer itself does not use it.

## Script mode

A script runs commands against the same viewer and window that the keyboard drives, then exits:

    ./build/minipdf scratch/tour.pdf -e "info; dump; save scratch/page1.png"
    ./build/minipdf --no-window -e "open scratch/tour.pdf; page 2; text; save scratch/page2.png 150"

`info` prints what was read from the file, `dump` what was read from the current page (fonts,
every text run with its position, and what was not drawn), `text` the page's text, `glyphs`
every glyph with its place, advance, font, code and text. `save` writes the page as PNG or PPM. `--no-window` needs no display. `./build/minipdf --help` lists all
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
    ./build/mkpdf --filters a85,lzw broken shortdata scratch/short.pdf   # packed content cut short; also: baddata, nodata
    ./build/minipdf --no-window scratch/short.pdf -e "page 2; dump; text"

| | | |
| --- | --- | --- |
| ![A file that cannot be opened](docs/broken/stub-window.png) | ![A page that cannot be shown](docs/broken/badpage-page2.png) | ![A page whose compressed content is damaged](docs/packed/badflate-page2.png) |

## Tests

    cd build && ctest

`./build/minipdf_tests NAME` runs only the tests whose name contains NAME. To check for memory
errors, build with sanitizers into `build/asan`:

    cmake -S . -B build/asan -G Ninja -DMINIPDF_SANITIZE=ON && cmake --build build/asan
    ./build/asan/minipdf_tests
