# Design

minipdf is a PDF viewer whose parser, decompression, fonts and drawing are all written here.
The only library is SDL2, and only for the window. (The tests also compare the decompression
with zlib where it is installed; see Testing.) The aim is a viewer that opens a large manual
at once and turns pages faster than a key repeats.

## How a page gets to the screen

    file bytes ──► objects ──► page list ──► content interpreter ──► display list ──► renderer ──► page picture ──► frame ──► window
    (mmap)        (on demand)  (at open)     (per page)              (page units)     (per zoom)   (cached)

1. **File** (`src/base/file`): the file is memory-mapped, so opening does not read it.
2. **Objects** (`src/pdf/lexer`, `parser`, `object`, `document`): opening reads only the
   cross-reference data (a table, or in newer files a compressed stream) and the page tree. Every
   other object is parsed the first time something asks for it and then kept. Stream data stays
   in the mapped file; an object records where it is, and the data is unpacked when it is used
   (`src/base/inflate`, `src/pdf/filters`).
3. **Content interpreter** (`src/pdf/content`): runs a page's operators and tracks the graphics
   and text state. It reads tokens straight from the lexer, without building objects.
4. **Display list** (`DisplayList` in `content.h`): what the page draws, in page coordinates and
   independent of zoom. One list serves drawing at any size, text extraction and, later, search
   and selection. It holds text runs now, and the shapes that text in the clipping render modes
   clips later runs to; shapes and images will be added as further item kinds in paint order.
5. **Renderer** (`src/render`): draws a display list onto a `Pixmap` through a page-to-pixel
   matrix that carries zoom, page rotation and the crop box.
6. **Viewer** (`src/view/viewer`): the current document, page and window size, and the picture
   that should be on screen. It knows nothing about SDL.
7. **Window** (`src/app/window`): turns SDL events into viewer commands and copies the viewer's
   frame to the screen. The **script mode** (`src/app/script`) drives the same `Viewer` and
   `Window`, so what a script saves is what a person would see.

## Source layout

| Folder | Contents |
| --- | --- |
| `src/base` | file mapping, Flate decompression, points and matrices, UTF-8 |
| `src/pdf` | lexer, parser, objects, document, repair, filters, encodings, CMaps and ToUnicode maps, fonts, content interpreter, text extraction |
| `src/font` | the built-in font, the glyph list (glyph name to character) and the metrics of the 14 standard fonts; the `*_data.inc` files are made by `scripts/make_font_tables.py` |
| `src/render` | rasterizer, pixmap (and PNG/PPM output), glyph cache, page renderer |
| `src/view` | viewer state, page fitting, caches |
| `src/app` | `main`, the SDL window, the script mode and its reports |
| `tools` | test tools: the PDF writer (`pdfwriter`), its Flate compressor (`deflate`), the other filters in the writing direction (`encoders`) and `mkpdf`, which writes sample files. Nothing here runs Ghostscript |
| `scripts` | `make_font_tables.py`, which makes the font tables from Ghostscript |
| `tests` | the test program and its small harness (`check.h`); the scripts that make test data from other programs and compare minipdf with Ghostscript |

`minipdf_core` (everything but `src/app`) has no dependency besides the C++ library.

## Decisions

**Damaged files.** A hand-written parser meets broken input all the time, so the rules are fixed:

- The lexer and the object accessors never fail. A wrong type gives an empty value.
- What can be worked around is worked around and recorded as a warning (`Document::warnings`,
  `PageContent::warnings`): a wrong stream length, a loop in the page tree, an unknown operator.
- `PdfError` is thrown only when there is nothing sensible to continue with. It is caught at two
  places: opening a file, and reading one page. `NotSupported` is the kind of `PdfError` for a
  sound file that uses something minipdf cannot read yet (encryption, the filters that only
  images use); repair is never tried on those.
- A failure is always shown as one, never as an empty page. A file that cannot be opened gives a
  notice in the window; a page that cannot be shown gives a notice on the page, and the pages
  around it still work; a page whose content is damaged part way is shown as far as it goes,
  with a strip saying what is wrong. In script mode the same reason is printed and the exit status is 1 (see below).
- Everything that recurses or allocates from file data has a limit: nesting depth, reference
  chains, page-tree depth, saved graphics states, cross-reference sizes.
- Nothing is guessed silently. Content the viewer cannot draw yet is counted and reported by
  `dump`, never dropped without a trace.

**Compressed files.** Three things in a file can be Flate-compressed, and all go through
`Document::streamData`, the one place stream data is handed out:

- *Page content* is unpacked each time a page is read; the parsed page is what is kept.
- *Object streams* hold most objects of a newer file (PDF 1.5), packed together. One is unpacked
  when an object in it is first needed, and the last few unpacked ones are kept (24 MB at most);
  each object parsed from one is kept like any other, so a stream is rarely needed twice.
- *Cross-reference streams* take the place of the table and the trailer. Their entries say, for
  each object, the offset it is at or the object stream and place it is in. Sections chained by
  `/Prev`, and a table with a stream beside it (`/XRefStm`), are read newest first as before.

`base/inflate` is the decompressor: a bit reader over the input, canonical Huffman codes
decoded by a 10-bit table with a bit-by-bit path for the rare longer codes, and the output
appended to a string. It never throws. When the data is damaged it stops and reports what it
had unpacked so far, and the caller decides: a page shows the part that came out, under a strip
saying the page is damaged (the last few characters before the damage can be wrong, since damaged
bytes may still decode to something before a code turns out invalid); an object stream gives the
objects before the damage; a cross-reference stream is not used at all and the file is rebuilt.
A checksum that does not match counts as damage. One stream may unpack to 256 MB at most, so
that a few bytes of input cannot fill the memory.

**The other filters** (`pdf/filters`). A stream names one filter or a list of them, and
`Document::streamData` undoes the list in order: Flate, LZW, ASCII85, ASCIIHex and RunLength, by
their full names or the short ones (`Fl`, `LZW`, `A85`, `AHx`, `RL`), each with its entry of
`/DecodeParms`. After Flate and LZW a predictor is undone when the entry asks for one: PNG (each
row as its difference from the row above or the byte to the left, chosen row by row) or TIFF
(each sample as its difference from the one to its left, for samples of 1 to 16 bits).
Cross-reference streams nearly always have a PNG predictor. The decoders keep to the rules of
`base/inflate`: they never throw, they stop at the first thing that is wrong and say what it is
and how many bytes in, and what they unpacked up to there is used as damaged Flate data is. What
they decide where PDF leaves room:

- *An end marker is expected.* Each filter ends its data with a marker (`>`, `~>`, the byte 128,
  the LZW end code). Data that stops without it counts as cut short and is reported, even when
  nothing else is wrong with it, because that is the only sign a cut leaves; so does anything but
  white space after the marker. Other viewers let both pass. The data is used either way.
- *Only bytes that are certain are given out.* A group of ASCII85 characters or a pair of
  hexadecimal digits that the end of the data cuts into is dropped, so what comes out of cut-off
  data is exactly the start of what was packed.
- *The first problem is the one reported.* In a list of filters, the later ones run on what the
  damaged one gave, and what they make of its ragged end is not reported as a second problem.
- *RunLength has nothing to check.* Every byte sequence is valid run-length data, so overwritten
  bytes unpack to other bytes without complaint until the data ends in the wrong place. The page
  then shows what the bytes say, and the content interpreter reports the operators it does not
  know.
- *LZW is read leniently where programs differ.* A missing clear code at the start is accepted,
  and a table that is full stays as it is until a clear code comes. `/EarlyChange` decides when
  the codes grow, and reading it wrongly gives nonsense, so it is taken from the file (default 1).
- DCT, CCITT, JBIG2 and JPX are still refused by name. They only pack images, so they will be
  written with the images.

**Repairing the cross-reference data** (`pdf/repair`, `Document::rebuild`, `correctOffsets`).
`scanFile` reads a file from start to end and lists every `N G obj` it finds, the trailer
dictionaries (and what cross-reference streams hold in their place), and which objects say they
are the catalog, pages, document information or object streams. It skips stream data (by
`/Length` when that is right, else to `endstream`), so text inside a stream that looks like an
object is not taken for one. `Document::rebuild` then unpacks each object stream it lists and
takes the objects inside as objects of the file, in file order with the rest, so a packed file
whose cross-reference stream is lost still yields its catalog and pages. The scan is used in
two ways:

- *The table cannot be read* (no `startxref`, an offset that leads nowhere, a damaged table, no
  trailer, or a table that does not lead to the catalog and page tree): the table is rebuilt from
  the scan alone. The last copy of an object in the file wins, as in a file updated in place. The
  trailer is the file's trailers merged; when none names a usable catalog, the object that says
  `/Type /Catalog` is used. When the catalog or the top of the page tree is lost, as in a file
  cut off before the end, the pages found in the file are shown in the order they are stored,
  each inheriting from whatever is left of the tree above it.
- *The table reads but an object is not where it says*: found the first time such an object is
  needed, since checking every offset at open would mean reading the whole file. The table is
  then checked against the scan once. Entries that are right are kept, so the table stays in
  charge of which copy of an object is current and which objects are deleted; wrong ones are
  replaced; objects the table does not mention are added.

One consequence of reading objects on demand: `info` lists the problems met so far, so damage to
a page that has not been read yet is not in it.

A page the page tree lists but whose object cannot be read keeps its place, so the pages after it
keep their numbers. A file in which no listed page can be read does not open. A page fails when
its content is missing, or when its content had problems and nothing in it could be drawn; a page
that draws something is shown, with its problems as warnings in `dump`. Content that is
understood but not drawn yet (shapes, images) is not a failure: such a page still comes up
empty, and `dump` says what was left out.

In script mode, `dump`, `text`, `save` and `timing` fail on a page that cannot be shown: the
script stops there with the reason on standard error and exit status 1. Turning to the page and
`screenshot` do not fail, because the window has something true to show.

**Rasterizer** (`render/raster`). One scanline rasterizer serves glyphs now and all shapes later.
Each pixel row is sampled on 8 sub-scanlines; on each, edge crossings are sorted and walked with
a real winding number, and the covered stretches are added with exact horizontal coverage. This
gives both PDF fill rules and makes overlapping shapes fill as their union, which the stroked
font and, later, stroked paths rely on. An exact-area rasterizer would be a little sharper on
near-horizontal edges; it can replace this one behind the same interface.

**Built-in font** (`font/builtin`). There is no font library and there are no font files, so the
viewer carries its own font. Each glyph is a few centre lines (lines, elliptical arcs, cubic
curves) written as a short string, drawn with a round pen. One set of shapes therefore gives
regular, bold (a thicker pen), slanted (a shear) and fixed-pitch text at any size and angle. Each
glyph is fitted to the advance width the PDF font gives it, so text takes exactly the room the
file intends even though the shapes are not the real font's. When font programs are read
(TrueType, CFF, Type 1), their outlines will go through the same rasterizer and glyph cache, and
the built-in font will remain the stand-in for fonts that are not embedded.

It has 510 characters: everything the Latin encodings of PDF can name (WinAnsi, MacRoman,
Standard), the accented letters of central and eastern Europe, and the Greek letters and the
commoner signs of the Symbol font. An accented letter is not drawn anew: it is its letter and
one of 13 marks, centred over or under it, from a list made out of the decompositions in the
Unicode character data. ZapfDingbats has no shapes (they are filled pictures, which a pen does
not draw) and shows as boxes. `mkpdf glyphs` writes a chart of the whole font.

**Outlined text and text as a clip** (`render/renderer`). Render modes 1, 2, 5 and 6 draw the
outline of the glyphs with the stroke colour and line width. For a shape that is a pen dragged
along a line, the outline needs no stroker: it is what the shape drawn with a pen half a line
width thicker covers and the shape drawn with a pen as much thinner does not, so two cached
glyphs and a subtraction give it, exactly, at any size. (A font program's outlines will need the
stroker that paths need.) A line wider than the type is tall is drawn at that width, so that a
file cannot ask for a glyph bitmap of any size. Modes 4 to 7 add the glyphs to a shape that
takes effect at `ET` and lasts until `Q`: later runs carry the number of their shape, and the
renderer makes each shape's mask (a byte a pixel, within its parent's mask) when the first run
needs it and frees it after the last. A page keeps at most 64 such shapes. Only text can be
clipped so far, since only text is drawn. Changing from a clipping mode back to a plain one
inside a text object is not allowed in PDF; minipdf then simply paints, where Ghostscript paints
nothing.

**Glyph cache** (`render/glyphcache`). A rasterized glyph is kept under a key of character, style,
advance, the exact 2x2 matrix and the quarter-pixel position. Text uses few sizes and angles, so
pages are mostly drawn by copying cached glyphs: a page of text takes about 1-2 ms once the cache
is warm. Glyphs larger than 256 px are drawn directly, clipped to the page.

**Viewer and paging.** The viewer keeps the parsed content of nearby pages and the last few page
pictures. The window sleeps in `SDL_WaitEvent` when idle and uses idle time to prepare the next
and previous page, so turning the page is a copy. All pending input is handled before drawing, so
holding a key skips pages instead of queueing them. Drawing happens on the main thread for now.

**Standard fonts** (`font/metrics`, `font/glyphnames`, `pdf/encoding`). A PDF may use the 14
standard fonts with nothing but their names, so the viewer has to know them: which glyph each
code of each encoding means, which character each glyph name stands for, and how wide each
glyph is. None of that is typed in. `scripts/make_font_tables.py` reads it out of Ghostscript: the
widths of every glyph of the URW fonts Ghostscript uses for the 14 (1045 glyphs in each text
font, 222 in Symbol, 204 in ZapfDingbats), which were drawn to have the metrics of the Adobe
originals; the encodings; and the glyph list (6216 names). The script checks what it reads as
it goes: that the encodings agree with Python's cp1252 and mac_roman code pages except where
PDF defines them differently (it lists those places in the generated file), that every Courier
glyph is 600 wide, and that a slanted Helvetica is as wide as the upright one on every glyph an
encoding can name. The first tables here were typed from memory of the Adobe metrics; they
covered ASCII in six fonts, and all 570 of those numbers turned out to agree with Ghostscript.
What was wrong was what they did not cover and guessed: an accented letter as wide as its
letter holds except for the accented i, but Æ, æ, ø, ß, Þ and Ð, the signs from ¡ to ¿ and the
Euro were given the width of an n, and Symbol and ZapfDingbats the widths of Helvetica. The
tables are the URW fonts', not Adobe's AFM files, which are not on this machine; the two are
meant to be equal and have not been compared.

**From code to text** (`pdf/font`). A code of a simple font goes two ways. *To a glyph*: the
font's encoding (WinAnsi, MacRoman, MacExpert, Standard, or Symbol's and ZapfDingbats' own when
the file names none) gives each code a glyph name, and `/Differences` changes some. The name
gives the width in a standard font, and through the glyph list the character whose shape the
built-in font draws. *To text*: the font's `/ToUnicode` map, when it has one, says what text a
code stands for, which can be several characters (the ligature fi is "f" and "i") and need not
be what the glyph name says; otherwise the glyph's character is the text. When the glyph name
says nothing, as in embedded subsets whose glyphs are called g1, g2, the map's character is
also what gets drawn. In the Symbol font Delta, Omega and mu come out as the Greek letters,
where the glyph list has the signs that look like them. What an encoding means in a standard
font is worked out once and kept, since a file has many fonts and few encodings.

**Composite fonts** (`pdf/font`, `pdf/cmap`). Most files written now set their text in Type0
fonts, where a code stands for a CID, a number the font gives a glyph, and a CMap says how
strings are cut into codes and which CID each code is. With `/Identity-H`, which is what nearly
all of them use, a code is two bytes and is the CID. The CID font
below the Type0 font has the widths: `/DW` for every CID, and `/W` for the ones that differ, as
`first [w w ...]` or `first last w`. Nothing in these dictionaries says what character a CID is;
that is in the font program, which is not read yet, and in the `/ToUnicode` map, which is. So
the map is the whole of what the viewer knows about the text: it gives the text to extract and,
through the first character of that text, the shape the built-in font draws (a code that
stands for "fi" or "fl" is drawn as the ligature). A simple font keeps its 256 codes in
arrays; a composite font keeps its widths in an array by CID and its text in a table by code,
and `Font::widthOf`, `shapeOf` and `textOf` answer for either kind, so the interpreter, the
renderer and the extraction do not care which they have. A glyph in the display list carries
its code as a 32-bit number and the code's length. Word spacing (`Tw`) applies to the one-byte
code 32: never to a two-byte code, not even to 0x0020, but to the code `<20>` of a CMap that
has one-byte codes.

*CMaps in the file.* A CMap stream lists code ranges (`codespacerange`), which say what a code
is, and CIDs for codes (`cidrange`, `cidchar`, and `notdefrange` for the rest). The codes of
one CMap may be of one to four bytes, mixed in one string, as in the encodings of Japanese or
Chinese text. A string is cut by taking the shortest run of bytes that fits a range, where a
range is a box, each byte of the code between the same byte of its two ends, and not an
interval of numbers. A CMap may build on another (`usecmap`, and `/UseCMap` in its dictionary):
the other one is read first and this one laid over it, so that what it says of a code wins.
The CIDs are kept as ranges that do not overlap, in a sorted table for each code length; a
range added later cuts away what it covers of the earlier ones. The text of a code comes from
`/ToUnicode` by the code and its length, since `<41>` and `<0041>` can both be codes.

*Bytes that are no code.* Where the bytes at hand fit no range, they must not be allowed to
shift everything after them. The PDF standard says how many to pass over: as many as the range
they fit furthest has (the first byte of a two-byte code followed by a byte that cannot be its
second: two), or, when not even the first byte fits one, as many as the shortest range has.
Ghostscript does the same, and the sample with such bytes in it agrees with Ghostscript on
every glyph after them. For those bytes, and for a code that is in a range but has no CID,
nothing is shown and the position does not move; the standard would show the font's glyph for
"not defined" there, with its width, but Ghostscript and MuPDF show nothing, and files with
such codes were made by programs that never saw anything else. A warning counts them and
gives the first.

*Vertical writing.* `/Identity-V`, or a CMap with `/WMode 1`, makes the text run down the page.
Each glyph then has a second set of metrics: the point on it that is put at the text position
(from its origin on the baseline; by default the middle of its width, 880 up) and how far the
next glyph starts along the text's y axis (by default 1000 down). `/DW2` changes the default
for the font, `/W2` gives them CID by CID. The display list keeps the glyph's origin as for any
glyph, so the renderer draws vertical text without knowing, and next to it the vertical advance
and that point, from which the extraction and `glyphs` work out the text position. Character
spacing is added to the advance, so that a positive `Tc` draws the glyphs together; a number
in `TJ` moves along the column; horizontal scaling narrows the glyphs and leaves the advance
alone. A column is a line to the extraction.

*When the map is missing or damaged.* The codes of such a font say nothing, and reading them
as if they were characters, which is what Ghostscript's text output does, gives a page of wrong
letters that look like text. minipdf places every glyph, since the widths do not need the map,
draws the ones it cannot name as boxes, gives U+FFFD for each in the text, and says which font
it is and why: no map, a map that cannot be unpacked, one that stops early, entries that cannot
be read, or codes on the page that the map does not have. `dump` lists that as a warning and
the window shows it in a strip under the page. The page is not a failure and the exit status
stays 0, because the file is as its writer made it. A damaged `/W` array is used as far as it
reads and reported the same way.

*What is left out.* The predefined CMaps for Chinese, Japanese and Korean encodings, which
are tables that are not part of minipdf: text in a font that names one is left out, and `dump`
says so. A CMap in the file that builds on one of them is read for what it adds, with a
warning. A CMap that cannot be read at all (no code ranges left) takes its font's text with
it; the rest of the page is shown, with a warning.

**Text extraction** (`pdf/text`). The text comes out in drawing order, with a line break where
the baseline moves and a space where there is a gap wider than a fifth of the type size.
Letter-spaced text must not turn into single letters, and there are two ways it is made.
Character spacing (`Tc`) is part of each glyph's advance in the display list, so it makes no gap
at all. Letters moved one by one (numbers in a `TJ` array, or an operator per letter) do make
gaps; there the usual gap between the letters of one operator, or failing that of the line, is
taken as the letter spacing, when there are at least five gaps and most of them are alike, and
only what is wider than that by a fifth of the type size is a space.

**Memory-mapped files.** If another program truncates the file while it is open, reading the
mapping can crash the viewer. Evince and others share this; copying the file would cost the fast
open.

## Testing

- `tests/` is one program with a small harness; `ctest` runs it plus an end-to-end run of `mkpdf`
  and `minipdf --no-window`.
- There are no PDF files on the machine, so tests build their inputs with `tools/pdfwriter`:
  `Writer` for ordinary documents, `RawPdf` for exact object structure, including broken files.
- Positions are tested twice: as numbers in the display list, and as ink in rendered pixels.
- `test_robust` opens tens of thousands of randomly damaged copies of a sample file and reads and
  draws their pages; the run must neither crash nor hang.
- `test_repair` damages sound files in the ways files get damaged (offsets off, bytes added,
  line ends converted, the end cut off, the table or trailer gone, an object blanked out) and
  checks that they read like the sound file, or fail with the right reason. `pdfwriter` has the
  functions that do the damage; `mkpdf broken KIND` writes such files to try by hand.
- `test_flate` checks the decompressor against data packed by zlib (stored in
  `tests/zlib_vectors.h`, made once through Python), against the writer's own compressor in all
  block kinds, and, where zlib is installed, against zlib in both directions at test time. That
  is the only use of zlib: nothing in the viewer or the tools links it.
- `test_packed` writes the same document plain, with compressed content, and fully packed, and
  checks that all three read alike, also after each kind of damage.
- `test_composite` covers composite fonts the same way: codes, both forms of `/W`, maps of
  every form, each way a font can fail to say what its characters are, and that the same word
  with the same widths is drawn pixel for pixel alike in a simple and a composite font; CMaps
  with codes of one to four bytes, how each kind of stray byte is passed over, CMaps built on
  others (also in a circle), damaged ones, and vertical writing with every source of its
  metrics.
- `test_text` covers the fonts, encodings, ToUnicode maps, spacing, extraction and render modes
  with numbers and pixels worked out by hand. The check that these are right, and not merely what
  the code does, is Ghostscript: where it is installed, `ctest` runs
  `tests/compare_with_ghostscript.py` on the sample pages, which asks Ghostscript for every
  glyph's place, advance and text and compares them with what `minipdf -e glyphs` prints. All
  2936 glyphs of `mkpdf text` (every text operator, all 14 fonts, four encodings, two ToUnicode
  maps), the 5073 of `mkpdf tour` that run left to right and 2202 of the 2211 of `mkpdf
  composite` are within 0.01 pt, which is Ghostscript's rounding. The other nine are codes that
  stand for several UTF-16 units (ligatures, characters beyond U+FFFF): there Ghostscript 10.02
  reports widths out of unset memory, so only where they start and their text are compared;
  the sample puts each at the end of a string, so that the start of the next string checks the
  advance. Ghostscript also gives every CID above about 43,000 a width of zero whatever `/W`
  says, because the font it draws in their place has no such glyph; the sample keeps below
  that, and the unit tests cover the CIDs up to 65535. And its text output adds word spacing
  after the two-byte code 0x0020, which the PDF standard rules out and its own drawing does
  not do; `tests/word_spacing_with_ghostscript.py` therefore measures the ink Ghostscript draws
  for such a line with and without `Tw`, and holds minipdf to that.
- The page of `mkpdf cmaps` is compared the same way: all 1413 glyphs agree, and so do those of
  `mkpdf broken badcode`, where Ghostscript passes over the same 30 stray codes. For vertical
  writing Ghostscript's text output gives only where a string starts and how long it is, which
  checks the advances but not where the glyph hangs from the text position.
  `tests/vertical_with_ghostscript.py` checks that against Ghostscript's drawing: it measures
  how far the ink of a character moves between writing it across and writing it down, for the
  default and for `/DW2`, `/W2`, `/W`, `Tz` and `Tc`, in Ghostscript's picture and in minipdf's. Another run has `scripts/make_font_tables.py --check` confirm that the
  tables in the source are still what Ghostscript's fonts give. The outlines and the clipping
  were compared with Ghostscript's rendering by eye (`docs/text`).
- `test_filters` checks the other filters three ways: against data packed by other programs,
  against the writer's own encoders in `tools/encoders` for every filter, predictor and
  combination, and against data cut at every length or damaged at random. The second alone would
  prove little, since a misreading of the format shared by an encoder and its decoder goes round
  unnoticed; the data from elsewhere is what settles that the decoders are right. It is in
  `tests/filter_vectors.h` (`tests/make_filter_vectors.py` makes the file again): ASCII85 from
  Python; LZW and RunLength as two small PDF files written by ImageMagick, which are also the
  only PDF files in the tests that the project's writer did not make; and from the filters of
  Ghostscript's PostScript interpreter every filter, LZW with `/EarlyChange` 0 and 1 through all
  code widths and a table that fills, and every predictor (TIFF and each PNG row filter) for
  samples of 1, 2, 4, 8 and 16 bits in one, three and four colours.
- In the other direction, where Ghostscript is installed, `ctest` has it read the sample file
  packed each way and compares the text it finds with the text it finds in the plain file, so
  the writer's encoders are checked by a reader that is not minipdf. Like zlib, Ghostscript is
  used by the tests only.
- `cmake -S . -B build/asan -G Ninja -DMINIPDF_SANITIZE=ON` builds everything with
  AddressSanitizer and UndefinedBehaviorSanitizer; the tests should pass there too.
- The window is tried under `xvfb-run` with the script mode, and with real key presses from
  `xdotool`.

## Where planned work fits

- **Shapes and images**: new operators in the interpreter, new item kinds in the display list,
  filled through the existing rasterizer. A stroker turns paths into polygons.
- **Font programs**: a font gives outlines for its glyphs; `GlyphCache` already separates "which
  glyph, at what matrix" from "how its outline is made".
- **Search and selection**: glyph positions and characters are already in the display list.
- **Zoom and scrolling**: the viewer computes one fitted scale today; a free scale and an offset
  replace it without touching the renderer.
- **Background drawing**: display lists are immutable once built, so pages can be drawn on worker
  threads. The glyph cache then needs a lock or one cache per thread.

`FEATURES.md` lists what works and what is planned.
