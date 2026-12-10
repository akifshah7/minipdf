# minipdf

A PDF viewer with its own parser, fonts and drawing, built from scratch. The only library it uses
is SDL2, for the window.

This is version 1.0.0. It opens PDF files, plain or compressed (Flate, LZW, ASCII85, ASCIIHex
and RunLength streams, object streams, cross-reference streams), files that are locked but
open without a password, and files that arrive damaged. It shows their text at the positions
the file gives, their filled shapes and the lines along their paths, and scrolls and zooms
through their pages, which lie one under the other in the window. Text is complete for simple
fonts: spacing, scaling, rise and kerning, the eight render modes, the 14 standard fonts with
their real widths, the Latin encodings, `/Differences` and `/ToUnicode` maps. Composite fonts,
which most files use now, are read with `/Identity-H`, `/Identity-V` or a CMap of the file's
own: codes of one to four bytes, `/W` widths, the text from their `/ToUnicode` maps, and
vertical writing. Text in a TrueType font that the file embeds is drawn from the font's own
outlines, anti-aliased; fonts that are not embedded, and embedded fonts of the other kinds,
show in the built-in font. Filled paths are drawn, by either of PDF's fill rules, and lines
along paths at any width, with PDF's three kinds of corner. Pictures in grey and in red,
green and blue are drawn, whatever of the filters above they are packed with.

From the command line, with or without a window, it prints a file's text in the order it is
read in, searches it, saves pages as pictures, takes pages out into a PDF file of their own
and highlights text in a file so that other viewers show it ([Script mode](#script-mode)).

It does not draw JPEG pictures yet, which most photographs in PDF files are, among other
things: [What it does not do yet](#what-it-does-not-do-yet) is the short list, and `FEATURES.md` the
full one of what works, what is known to be wrong and what is planned. `CHANGELOG.md` has
the history; `DESIGN.md` explains how it is built.

![Page 1 of the sample file](docs/sample-page1.png)

## Build

It needs a C++20 compiler (g++ 13 is what it is built with), CMake 3.20 or newer, Ninja,
pkg-config and SDL2 with its headers; nothing else.

    cmake -S . -B build -G Ninja && cmake --build build
    ./build/minipdf --version      # minipdf 1.0.0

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

A file that is locked against printing or changing, but opens without a password, opens
like any other: its RC4 encryption (PDF's standard security handler, keys of 40 to 128 bits)
is undone as it is read, and `info` says how it is locked. A file that needs a password, or
is encrypted with AES, is refused and says which it is. `mkpdf --lock` writes locked files:

    ./build/mkpdf --lock 128 tour scratch/locked.pdf      # also: --lock 40, --password WORD
    ./build/minipdf --no-window scratch/locked.pdf -e "info; text"

The window scrolls through the whole document: the pages lie one under the other with a
small gap between them, and the title names the page that has most of itself in view. A file
opens fitted to the width: all pages have one scale, the one at which the widest page of the
document fills the window across, so a wider window gives larger pages, which you scroll
down through. F fits each page whole into the window instead, and W goes back. When the
window is resized the pages are fitted again, and the line at its top stays at its top.

![The window scrolled to where one page ends and the next begins](docs/viewer/scrolling.png)

| Keys | |
| --- | --- |
| Mouse wheel; Down, J and Up, K | scroll a few lines |
| PageDown, Space | scroll down a windowful |
| PageUp, Backspace, Shift+Space | scroll up a windowful |
| N and P | next and previous page: its top at the top of the window |
| Right and Left | the same; zoomed in, they scroll sideways |
| Home, End | first and last page |
| Ctrl+Plus, Ctrl+Minus | zoom in and out a step, about the middle of the window |
| W, Ctrl+0 | fit width: every page at the scale at which the widest fills the window across |
| F | fit page: each page as large as fits in the window whole |
| L and H; the wheel with Shift, or turned sideways | scroll sideways, where the pages are wider than the window |
| Q, Escape | quit |

A windowful keeps a few lines of what was in the window. Where a page fills the window, as
it does when the window opens, it is one page exactly.

![A wide window: the page fitted to the width, and fitted whole](docs/viewer/fit-width-and-fit-page.png)

Ctrl+Plus makes the pages a fifth larger and Ctrl+Minus a fifth smaller (the plus may be
the = key or the keypad's). Whatever is in the middle of the window stays in the middle,
and as many steps out as in lead back to exactly where you were. Below, the same window
before and after two steps in:

![The window before and after zooming in two steps](docs/viewer/zoom-steps.png)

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

## Fonts in the file

A TrueType font that a file embeds is read (its tables, the outline of each glyph, and which
glyph each character code of the PDF font draws) and its text is drawn from those outlines:
filled with anti-aliased edges at any size and angle, outlined, or used as a clip, as the
render mode says. `mkpdf truetype` writes a page set in six embedded fonts, each laid out and
matched to its glyphs another way (`dump` lists them as `/F2`, `/F4` and so on):

    ./build/mkpdf truetype scratch/truetype.pdf
    ./build/minipdf --no-window scratch/truetype.pdf -e "dump; font F2; outlines F2 30; save scratch/truetype.png 100"

![The TrueType sample in minipdf](docs/text/truetype-sample.png)

The six fonts are one design, a sample font of bars and rings whose small letters are its
capitals at three quarters of their size, so every line should look like the first; the
headings are in standard fonts, which the file does not embed, and show in the built-in font.
The glyphs are drawn as their outlines are, without the fitting to the pixel grid that a
font's instructions ask for.

`mkpdf sizes` sets the same font at the sizes a document mixes, from a 72 point heading down
to footnotes of 4 points, with raised footnote marks in the body text:

    ./build/mkpdf sizes scratch/sizes.pdf
    ./build/minipdf --no-window scratch/sizes.pdf -e "save scratch/sizes.png 100"

![The page of sizes in minipdf at 100 dots per inch](docs/text/sizes-sample.png)

At 100 dots per inch the headings are solid black with a pixel of grey at their edges. From
about 14 points down a bar of a letter is under two pixels wide, so the text is more grey than
black; it reads well down to 8 points, with effort at 7 and 6, and the 5 and 4 point lines are
grey smudges in which only the larger capitals can be made out, as they are in Ghostscript's
picture of the page. Text of these sizes needs more dots per inch, or the fitting that is not
done.

`font F2` prints the program's tables, code maps and problems and the glyph of every code.
`outlines F2 30` prints glyph 30, the A, and `outlines F2` every glyph; each contour is a line
of `M` (start), `L` (straight piece), `Q` (curve: control point, end) and `Z` (back to the
start), in the units of the font:

    glyph 30 "A": advance 600, 3 contours, 12 points, box 48 -12 552 711
      M 48 16 L 271 711 L 357 683 L 134 -12 Z
      M 329 711 L 552 16 L 466 -12 L 243 683 Z
      M 158 293 L 443 293 L 443 203 L 158 203 Z

There is no font file on the machine this was written on, so the fonts are made by the
project's own writer (`tools/ttfwriter`; `mkpdf font scratch/sample.ttf` writes the sample font
as a file), and Ghostscript, which has two TrueType readers in it, reads the same file to say
whether minipdf reads it right (`tests/truetype_with_ghostscript.py`) and draws the same
glyphs for comparison (`tests/truetype_drawing_with_ghostscript.py`). A program that is
damaged is read as far as it goes; a glyph that cannot be read says why, and on the page the
built-in font draws it:

    ./build/mkpdf broken badfont scratch/badfont.pdf
    ./build/minipdf --no-window scratch/badfont.pdf -e "outlines F2"

## Shapes

Paths of lines and curves (`m l c v y h re`) that a page fills are drawn, in the fill colour
and in paint order with the text, with the same anti-aliasing as glyphs. `f` and `F` fill by
the non-zero winding rule and `f*` by the even-odd rule. `mkpdf shapes` writes a page of
shapes filled by the first:

    ./build/mkpdf shapes scratch/shapes.pdf
    ./build/minipdf scratch/shapes.pdf
    ./build/minipdf --no-window scratch/shapes.pdf -e "dump; save scratch/shapes.png 100"

![The page of shapes in minipdf at 100 dots per inch](docs/shapes/shapes-sample.png)

`dump` lists every shape with the box around its points, its colour and what its path is
made of:

    shapes         x0        y0        x1        y1  colour   path
                54.00    632.00    154.00    696.00  #595959  1 subpath: 4 lines
                72.00    412.00    136.00    476.00  #2961BF  2 subpaths: 8 curves

`mkpdf evenodd` writes a small page with four paths, each filled by both rules, to see what
each makes of a line that crosses itself and of circles inside each other:

    ./build/mkpdf evenodd scratch/evenodd.pdf
    ./build/minipdf --no-window scratch/evenodd.pdf -e "dump; save scratch/evenodd.png 100"

![The page of the two fill rules in minipdf at 100 dots per inch](docs/shapes/evenodd-sample.png)

`S` draws a line along a path and `s` closes the path first, in the stroke colour and at the
width `w` sets; `B` and `b` fill a path and draw the line over the fill. Ends are cut off
square, as PDF has them unless a file says otherwise. `mkpdf lines` writes a page of lines:

    ./build/mkpdf lines scratch/lines.pdf
    ./build/minipdf --no-window scratch/lines.pdf -e "dump; save scratch/lines.png 100"

![The page of lines in minipdf at 100 dots per inch](docs/shapes/lines-sample.png)

`dump` says of each line how wide it is on the page:

                54.00    512.00    154.00    568.00  #595959  1 subpath: 4 lines  (line 3 wide)
               450.00    184.80    538.00    211.20  #2961BF  1 subpath: 4 curves  (line 2.4 to 8 wide)

`j` sets the corners of a line: 0 for a miter join, PDF's default, which draws the corner out
to a point (up to ten line widths long, beyond which it is cut off), 1 for a round join and
2 for a bevel join, cut off straight across. `mkpdf joins` writes a small page with the same
paths drawn each way:

    ./build/mkpdf joins scratch/joins.pdf
    ./build/minipdf --no-window scratch/joins.pdf -e "dump; save scratch/joins.png 100"

![The page of line joins in minipdf at 100 dots per inch](docs/shapes/joins-sample.png)

`dump` names the corners that are not the default:

               240.00    518.00    292.00    544.00  #2961BF  1 subpath: 2 lines  (line 14 wide, round corners)
               322.00    518.00    374.00    544.00  #2961BF  1 subpath: 2 lines  (line 14 wide, corners cut off)

Dashes, round and square ends, another limit for pointed corners (`d`, `J`, `M`) and clipping
paths (`W`) are not followed yet: such lines are drawn solid with the default ends and
limit, and `dump` counts them under `not drawn`. Ghostscript draws the four pages for
comparison in `tests/shapes_with_ghostscript.py`.

## Images

Pictures in grey and in red, green and blue are drawn: image XObjects in `DeviceGray` and
`DeviceRGB` (and in `CalGray`, `CalRGB` and `ICCBased` with one or three components, taken
as the plain ones), with 1 to 16 bits to a sample and a `/Decode` array, packed with Flate,
LZW, ASCII85, ASCIIHex or RunLength, and images written into the content (`BI`). A picture
lies where the page's matrix puts it, at any size and angle. `mkpdf images` writes a page
of them:

    ./build/mkpdf images scratch/images.pdf
    ./build/minipdf scratch/images.pdf
    ./build/minipdf --no-window scratch/images.pdf -e "dump; save scratch/images.png 100"

![The page of images in minipdf at 100 dots per inch](docs/images/images-sample.png)

A picture that is shown smaller than it is has, in each pixel, the mean of the pixels of
the image under it, so the fine lines of a scan stay where they are; one that is shown
larger keeps its pixels as they are. A picture that a file cuts into strips shows no line
where they meet. `dump` lists every image with its place, its size and what it is:

    images         x0        y0        x1        y1  picture
                54.00    560.00    270.00    704.00  216 x 144 pixels, DeviceRGB, 8 bits a sample
                54.00    228.00    150.00    292.00  96 x 64 pixels, DeviceRGB, 8 bits a sample, packed with FlateDecode

Nothing of a picture is unpacked until it is drawn, and the viewer keeps no more than 64 MB
of the pixels it drew last, so its memory stays flat through a file of large pictures. A
picture whose data is damaged is drawn as far as its rows go and is grey below, and `dump`
says why.

The pictures that are not drawn yet are left out, and `dump` counts them under `not drawn`
by what they are, as in `images packed with DCTDecode (JPEG): 2`: those packed as JPEG,
JPEG 2000 or fax, those with a palette (`Indexed`) or in CMYK, and image masks. Ghostscript
draws the page for comparison in `tests/images_with_ghostscript.py`.

## Script mode

A script runs commands against the same viewer and window that the keyboard drives, then exits:

    ./build/minipdf scratch/tour.pdf -e "info; dump; save scratch/page1.png"
    ./build/minipdf --no-window -e "open scratch/tour.pdf; page 2; text; save scratch/page2.png 150"

Commands are separated by semicolons or line ends; a word with spaces in it goes in double
quotes, and `#` starts a comment that runs to the end of its line. `--script FILE` reads the
commands from a file, or from standard input when FILE is `-`. The exit status is 0, or 1
when the file cannot be opened or a command fails, with the reason on standard error, or 2
when the options are wrong. `page N`, `next`, `prev`, `first` and `last` go to a page.

`info` prints what was read from the file, `dump` what was read from the current page (fonts,
every text run with its position, every filled shape, line and image, and what was not drawn), `text` the page's text, `glyphs`
every glyph with its place, advance, font, code and text, `font` and `outlines` what was read
from a font program the file embeds. `find WORD` looks through the whole document and prints
every place that has the word, in capitals or small letters: the page, where on it the hit
starts, how long it is and its text. It goes by the text as it stands on the page, so a word
is found also where the file draws it letter by letter, with its letters apart, or in pieces
out of order, and where the page divides it with a hyphen at the end of a line (`compres-`,
`sion`).

`text` and `find` read a page in the order it is read in, not the order the file draws it
in: text in columns column by column, and a page from the top down, also where the file
draws its lines across the columns, from the bottom up or in no order. `mkpdf columns`
writes an article in two columns whose first five pages are the same page drawn in five
such orders; all five print the same text, and a sentence that runs from the foot of the
first column to the head of the second is found on each. Pages 9 and 10 have a figure
across both columns halfway down: both columns above it are read first, then its caption,
then both columns under it, whichever way the file draws them:

    ./build/mkpdf columns scratch/columns.pdf
    ./build/minipdf --no-window scratch/columns.pdf -e "page 5; text"
    ./build/minipdf --no-window scratch/columns.pdf -e 'find "the manual and expects"'

Where a page gives no sign of what it is (a table, a chart, labels beside their text), it
is left in the order it is drawn in. `save` writes the whole page as PNG or PPM, at the size
the window shows it or at a given DPI. `scroll N` moves
the window N pixels down the document, or up when N is negative, `zoom page`, `zoom
width`, `zoom in` and `zoom out` change the zoom, and `key Down`, `key PageDown` or `key
Ctrl+Plus` does what the key does; `screenshot` then saves the window as it is scrolled, and
the current page is the one most in view:

    ./build/minipdf --no-window scratch/tour.pdf -e "resize 520 660; scroll 450; screenshot scratch/window.png; text"
    ./build/minipdf --no-window scratch/tour.pdf -e 'find turned; find "crop box"'

`text` takes a list of pages as well: `text 10-14` or `text 1-3,7` prints the text of those
pages one after the other, wherever the window is, and leaves the current page as it was:

    ./build/minipdf --no-window scratch/columns.pdf -e "text 6-8"

`save` takes a list of pages too, before the file: `save 10-14 scratch/page.png 100` writes
a picture for each of those pages, with the page's number put into the name before its
ending (`page-10.png` to `page-14.png`; in a document of a hundred pages or more
`page-010.png`, so that the files sort in the order of the pages), and prints each name:

    ./build/minipdf --no-window scratch/columns.pdf -e "save 6-8 scratch/columns.png 100"

`extract PAGES FILE` writes some of the pages as a PDF file of their own: one page, a range
or a list of them, as in `12`, `10-14` or `1-3,7`. With `--no-window` no window opens, so
this is how to take pages out of a file from the command line:

    ./build/mkpdf book 20 scratch/book.pdf
    ./build/minipdf --no-window scratch/book.pdf -e "extract 10-14 scratch/part.pdf"

The pages are copied as they are in the file, with the fonts and everything else they use
and nothing of the other pages, so they show in the new file what they show in the old one.
The new file is an ordinary open one whatever the old one is (packed, locked or damaged). It
keeps the document's title and author but not its bookmarks, and a link to a page that was
not taken leads nowhere. The command prints what it wrote and what it left out, and it will
not write over the file that is open.

`highlight PAGES TEXT FILE` marks some text with a highlighter and saves that into the PDF,
so that it shows in any other viewer too. The text is looked for on the pages given, as
`find` looks for it (whichever case its letters are in, across a line break, inside longer
words), and every place that has it is marked; several words go in double quotes:

    ./build/minipdf --no-window scratch/book.pdf -e 'highlight 12 "cross-reference table" scratch/marked.pdf'

It prints the places it marked and what it wrote. The new file is the old one, byte for
byte, with the highlights added after its end, so its bookmarks, forms and whatever else
it has stay as they are, and a locked file stays locked. FILE may be the file that is open,
which then gets the highlights itself; a place that is highlighted already is not marked
again, and several `highlight` commands that write one file leave it with all their
highlights. minipdf does not draw annotations yet, so its own window and `save` do not show
the highlights it has written; other viewers do. The command fails, and writes nothing, when
the text is not on those pages, and for a file that is damaged or locked against notes.

`timing` prints how long the file took to open and the current page takes to read and draw,
`wait MS` keeps the window up for so many milliseconds, and `quit` ends the script.

`--no-window` needs no display. `./build/minipdf --help` lists all
commands, keys and options. Without a real screen, run the window under `xvfb-run -a`.

## Speed

Opening reads only the cross-reference data and the page tree; everything else is read when
it is needed. `mkpdf book N` writes long files to time it on:

    ./build/mkpdf book 1000 scratch/book1000.pdf
    ./build/minipdf --no-window scratch/book1000.pdf -e "timing"

    file: opened in 2.56 ms (1000 pages, 2069 objects)
    page 1: read content 0.22 ms, draw 776 x 1004 px 16.53 ms, draw again 2.10 ms, glyph cache 430 shapes

These are from the machine it was written on, as are the rest: under `xvfb-run`, the first
page of that book is in the window about 130 ms after the program starts, nearly all of it
the window itself, since a file of one page takes 120. `find` goes through the 1000 pages in
about 0.45 seconds, wherever the word is, because it reads every page each time. Paging down
through all 1000 pages, the memory of the process levels off after the first hundred and
grows by less than a megabyte over the rest: pages are drawn and kept in tiles, only those
in and around the window, and the tiles, the parsed pages and the glyphs kept each have a
limit. Pictures cost more than text: a page that is one picture of 1700 by 2200 pixels
comes up in about 80 ms, where a page of the book takes 16, and paging through ten of
them the process levels off 75 MB higher than for the book, at the 64 MB of pixels that
are kept and what it takes to unpack one.

## Damaged files

A file whose cross-reference data is missing, wrong or cut off is opened by reading through it
for its objects, inside object streams too, and `info` says so. When a file cannot be opened at all the window says why
instead of not appearing; a page that cannot be shown says why instead of coming up empty, and a
page whose content is damaged part way is shown as far as it goes and marked. With a script, the reason is printed and the
exit status is 1. Other things that go wrong on the way are read past: up to 64 KB of
something else before the `%PDF` header (a mail header, a server's response headers), stream
lengths that are wrong, a page tree that loops, and, where nothing in the file is
compressed, line ends changed by a transfer in text mode. A file that was changed by adding
to its end and then cut off shows each changed page as it was before the change, and says
so. `mkpdf broken KIND OUT.pdf` writes damaged copies of the sample file to try:

    ./build/mkpdf broken truncated scratch/truncated.pdf   # also: shifted, notrailer, badpage, stub
    ./build/minipdf scratch/truncated.pdf
    ./build/mkpdf broken badflate scratch/badflate.pdf     # damaged compressed data; also: badobjects, badxref
    ./build/minipdf scratch/badflate.pdf
    ./build/mkpdf --filters a85,lzw broken shortdata scratch/short.pdf   # packed content cut short; also: baddata, nodata
    ./build/minipdf --no-window scratch/short.pdf -e "page 2; dump; text"

| | | |
| --- | --- | --- |
| ![A file that cannot be opened](docs/broken/stub-window.png) | ![A page that cannot be shown](docs/broken/badpage-page2.png) | ![A page whose compressed content is damaged](docs/packed/badflate-page2.png) |

## What it does not do yet

`FEATURES.md` has all of this at length, with what is planned.

- **JPEG pictures are not drawn**, which is what most photographs in PDF files are, and
  neither are JPEG 2000 and fax pictures, which is what most scans are. Of the rest, only
  pictures in grey and in red, green and blue are drawn: none with a palette or in CMYK,
  and no image masks. A picture's own mask is not applied, so a cut-out picture covers
  what is behind it, and a picture shown larger than it is is not smoothed. What is left
  out leaves an empty place on the page; `dump` says what it was. Form XObjects are not
  drawn either.
- **Only embedded TrueType fonts are drawn as themselves**, and without fitting to the pixel
  grid. Fonts that are not embedded, and embedded CFF and Type 1 fonts, are drawn in the
  built-in font: one sans-serif design of 510 characters, at the widths the file gives.
  Characters it lacks (Cyrillic, Chinese, Japanese, Korean, ZapfDingbats) show as boxes,
  though their text is still read. Text in Type 3 fonts, and in fonts that name one of the
  predefined CMaps for Chinese, Japanese and Korean, is left out.
- **Clipping paths are not applied; dashes, round and square line ends and the miter limit
  are not followed.** Patterns, shadings and transparency are not drawn, colours are grey,
  RGB and CMYK by PDF's plain rules, and the extended graphics state is not read.
- **Files that need a password, or are encrypted with AES, do not open.**
- **Search is the `find` command of a script.** The window has no search, no text selection
  or copying, and shows no links, bookmarks or annotations, the highlights that
  `highlight` writes included.
- **Zoom is by the keyboard, in steps**, and scrolling by wheel and keys: no zooming with
  Ctrl and the wheel, no scroll bar, no dragging.
- **It has hardly been tried on PDF files from elsewhere.** There are none on the machine it
  was written on, so it has been tested on files from `mkpdf` and a few from Ghostscript and
  ImageMagick, with Ghostscript reading the same files to compare.

## Tests

    cd build && ctest

`./build/minipdf_tests NAME` runs only the tests whose name contains NAME. To check for memory
errors, build with sanitizers into `build/asan`:

    cmake -S . -B build/asan -G Ninja -DMINIPDF_SANITIZE=ON && cmake --build build/asan
    ./build/asan/minipdf_tests image

Give it a name there: the whole run, about two minutes as built normally, was stopped
after ten under the sanitizers.
