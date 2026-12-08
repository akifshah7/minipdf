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
   and selection. It holds text runs now; shapes and images will be added as further item kinds
   in paint order.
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
| `src/pdf` | lexer, parser, objects, document, repair, filters, encodings, fonts, content interpreter, text extraction |
| `src/font` | the built-in font and the width tables of the standard fonts |
| `src/render` | rasterizer, pixmap (and PNG/PPM output), glyph cache, page renderer |
| `src/view` | viewer state, page fitting, caches |
| `src/app` | `main`, the SDL window, the script mode and its reports |
| `tools` | test tools: the PDF writer (`pdfwriter`), its Flate compressor (`deflate`) and `mkpdf`, which writes sample files |
| `tests` | the test program and its small harness (`check.h`) |

`minipdf_core` (everything but `src/app`) has no dependency besides the C++ library.

## Decisions

**Damaged files.** A hand-written parser meets broken input all the time, so the rules are fixed:

- The lexer and the object accessors never fail. A wrong type gives an empty value.
- What can be worked around is worked around and recorded as a warning (`Document::warnings`,
  `PageContent::warnings`): a wrong stream length, a loop in the page tree, an unknown operator.
- `PdfError` is thrown only when there is nothing sensible to continue with. It is caught at two
  places: opening a file, and reading one page. `NotSupported` is the kind of `PdfError` for a
  sound file that uses something minipdf cannot read yet (encryption, filters other than Flate);
  repair is never tried on those.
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
that a few bytes of input cannot fill the memory. `pdf/filters` undoes PNG and TIFF predictors,
which cross-reference streams nearly always use.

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

**Glyph cache** (`render/glyphcache`). A rasterized glyph is kept under a key of character, style,
advance, the exact 2x2 matrix and the quarter-pixel position. Text uses few sizes and angles, so
pages are mostly drawn by copying cached glyphs: a page of text takes about 1-2 ms once the cache
is warm. Glyphs larger than 256 px are drawn directly, clipped to the page.

**Viewer and paging.** The viewer keeps the parsed content of nearby pages and the last few page
pictures. The window sleeps in `SDL_WaitEvent` when idle and uses idle time to prepare the next
and previous page, so turning the page is a copy. All pending input is handled before drawing, so
holding a key skips pages instead of queueing them. Drawing happens on the main thread for now.

**Text widths.** A PDF may use the 14 standard fonts without giving widths, so their width tables
are in `font/metrics`. They were typed in from memory of the Adobe metrics, because this machine
has no font metric files to check them against; they should be compared with the real AFM files
when those are at hand. Files that carry their own `/Widths` do not depend on these tables.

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
- `cmake -S . -B build/asan -G Ninja -DMINIPDF_SANITIZE=ON` builds everything with
  AddressSanitizer and UndefinedBehaviorSanitizer; the tests should pass there too.
- The window is tried under `xvfb-run` with the script mode, and with real key presses from
  `xdotool`.

## Where planned work fits

- **Other filters** (ASCIIHex, ASCII85, RunLength, LZW): further cases in
  `Document::streamData`, which already undoes a list of filters in order and names the one it
  cannot read.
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
