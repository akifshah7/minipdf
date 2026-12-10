# Design

minipdf is a PDF viewer whose parser, decompression, fonts and drawing are all written here.
The only library is SDL2, and only for the window. (The tests also compare the decompression
and the compression with zlib where it is installed; see Testing.) The aim is a viewer that opens a large manual
at once and scrolls through it faster than a key repeats.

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
   independent of zoom. One list serves drawing at any size, text extraction, search and,
   later, selection. It holds text runs, filled shapes and lines, and images, with the order
   they are painted in, and the shapes that text in the clipping render modes clips what
   follows to. Of an image it holds where it lies and what it is, not its pixels.
5. **Renderer** (`src/render`): draws a display list onto a `Pixmap` through a page-to-pixel
   matrix that carries zoom, page rotation and the crop box.
6. **Viewer** (`src/view/viewer`): the document, where its pages lie under one another, how far
   the window is scrolled down them and the window's size, and from these the picture that
   should be on screen. It knows nothing about SDL.
7. **Window** (`src/app/window`): turns SDL events into viewer commands and scrolling, and copies
   the viewer's frame to the screen. The **script mode** (`src/app/script`) drives the same `Viewer` and
   `Window`, so what a script saves is what a person would see.

## Source layout

| Folder | Contents |
| --- | --- |
| `src/base` | file mapping, Flate decompression (`inflate`) and compression (`deflate`), MD5 and RC4, points and matrices, UTF-8 |
| `src/pdf` | lexer, parser, objects, document, repair, filters, the keys of locked files (`crypt`), encodings, CMaps and ToUnicode maps, fonts, images (`image`), content interpreter, text extraction, search, pages copied into a file of their own (`extract`), highlights added to a file (`highlight`), values written as PDF for both (`write`) |
| `src/font` | the built-in font, the glyph list (glyph name to character) and the metrics of the 14 standard fonts; the reader of TrueType font programs (`truetype`) and the outlines it gives (`outline`), which is also how a page's paths are kept; the `*_data.inc` files are made by `scripts/make_font_tables.py` |
| `src/render` | rasterizer, pixmap (and PNG/PPM output), outlines made into polygons (`flatten`), lines made into shapes (`stroke`), glyph cache, the pixels kept of images (`imagecache`), page renderer |
| `src/view` | viewer state, page fitting, caches |
| `src/app` | `main`, the SDL window, the script mode and its reports |
| `tools` | test tools: the PDF writer (`pdfwriter`), which packs with the compressor in `src/base`, the other filters in the writing direction (`encoders`), a TrueType font writer (`ttfwriter`) with the font the samples embed (`samplefont`), and `mkpdf`, which writes sample files. Nothing here runs Ghostscript |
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
  sound file that uses something minipdf cannot read yet (a password, encryption other than
  RC4, the filters that only images use); repair is never tried on those.
- A failure is always shown as one, never as an empty page. A file that cannot be opened gives a
  notice in the window; a page that cannot be shown gives a notice on the page, and the pages
  around it still work; a page whose content is damaged part way is shown as far as it goes,
  with a strip saying what is wrong. In script mode the same reason is printed and the exit status is 1 (see below).
- Everything that recurses or allocates from file data has a limit: nesting depth, reference
  chains, page-tree depth, saved graphics states, cross-reference sizes.
- Nothing is guessed silently. Content the viewer cannot draw yet is counted and reported by
  `dump`, never dropped without a trace.

**Bytes before the header** (`Document::readHeader`). A file may have other bytes in front of
`%PDF`: a mail header, or the response headers of a web server saved with the download. The
header is looked for in the first 64 KB (`kHeaderSearch`), and every offset the file gives
counts from where it is found (`Document::base_`), so such a file reads exactly as the file
without those bytes does and gets no warning. PDF readers have long allowed 1024 bytes there;
a server's headers run to a few thousand, which is why it is more. It is not the whole file,
so that a file of another kind that merely holds a PDF further in (an archive, a disk image)
is refused as no PDF file and not opened as whatever its first PDF and the bytes after it
make, and so that a large file of another kind is not read through to be refused.

**Locked files** (`pdf/crypt`, `base/md5`, `base/rc4`, `Document::readEncryption`). A file can
be encrypted: its trailer names an encryption dictionary, and every string and every stream
in the file is encrypted with a key of the object it is in. Most such files have an empty
user password. They are locked against printing or changing, which is what the owner
password is for, and are meant to be read by anyone; those open like any other file, with
nothing asked. What is read is PDF's standard security handler in its first two forms, both
RC4: revision 2 with a key of 40 bits, and revision 3 with 40 to 128. MD5, which makes the
keys, and RC4 are written here, like the decompression. What is decided here:

- *The key is made once, when the file is opened*: from the empty password, `/O`, `/P` and
  the first string of the trailer's `/ID`, and it is checked against `/U`. Where it does not
  fit, the file has a user password and is refused with that reason, since there is nowhere
  to type one yet. The later forms (versions 4 and 5, which are AES) and other security
  handlers are refused by what they are. All of these are `NotSupported`.
- *Strings are decrypted when their object is read from the file* (`readObjectAt`), with the
  key of that object, so everything above sees plain objects and nothing else in the viewer
  knows about locks. Stream data stays in the mapped file as before: a stream carries its
  key, and `Document::streamData` undoes the encryption before the filters. Objects inside
  an object stream are not encrypted one by one, since the stream is; the encryption
  dictionary, the trailer and cross-reference streams are not encrypted at all.
- *The permissions are not looked at.* `/P` says whether printing, copying and changing are
  allowed. The viewer shows the pages, and `text` prints their text, whatever it says.
- *A damaged locked file* is repaired like any other as long as its trailer is found:
  reading through the file gives the trailer's `/Encrypt` and `/ID`, and the key is made
  before any object stream is opened. With the end of the file lost there is no `/ID` and
  no key. Where the encryption dictionary is still in the file, the file says that (`... the
  end of the file, which holds part of what is needed to read it, is lost`); where that is
  lost as well, nothing left says that the file is encrypted, and its pages fail one by
  one with content that cannot be read.
- `info` has a line `encrypted` that says how the file is locked and that it opened without
  a password. The window says nothing: there is nothing for the reader to do.

**A stream whose length is wrong** (`findStreamEnd` in `pdf/repair`). A stream says how long
its data is, and the keyword `endstream` follows the data. Where `/Length` is no number, or
`endstream` is not where it leads, the end is looked for: the data ends at the next
`endstream` after which the object ends, which is `endobj`, the header of the next object
(some programs leave `endobj` out), the cross-reference data or the end of the file. That is
asked because the word can stand in the data itself: a page of text about PDF says
`endstream`, and taking the first one of all cut such a page off at that word. Where none of
the first 64 is followed that way, the first is taken, so that a file of streams that never
end properly is not read through once for each of them. The object gets a warning in `info`
and the page none, since all of it is there. A length that is right is used as it is,
whatever the data holds. Reading through a file for repair skips stream data the same way.

**Compressed files.** Three things in a file can be Flate-compressed, and all go through
`Document::streamData`, the one place stream data is handed out (but for the data of
images, which is unpacked when they are drawn, by the same code: see Images):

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

**Pictures saved as PNG** (`render/pixmap`, `base/deflate`). `save` and `screenshot` write
PNG files (or PPM, which is the pixels as they are), and the PNG data is Flate-compressed
by `base/deflate`: copies found within the last 32 KB through a hash of three bytes, with
a look one byte ahead for a longer one, and for each block of the output whichever is
smallest of stored bytes, the fixed codes and codes made for the block. It was the test
writer's compressor, in `tools`, and the pictures were stored unpacked, a Letter page at
100 dots per inch as 2.8 MB; it moved into `src/base` so that the viewer can use it, and
the writer still packs with it. That page of text is now 180 KB. What is decided here:

- *Rows as they are.* PNG can store each row as its difference from the pixel to the left,
  the row above, their mean or Paeth's pick, and choosing among them row by row is what
  encoders do for photographs. On pages it does harm: on six sample pages (text, shapes,
  embedded fonts, at 100 to 300 dots per inch) every one of those filters, and the usual
  rule for choosing among them, gave a larger file than no filter, by 4 to 23%. Runs of
  paper and of ink are what a page has, and a filter turns the edges of letters, which
  repeat as they are, into differences that do not. So every row has filter 0.
- *One pass, whole.* The picture's rows are put together in memory and compressed in one
  go, which takes about 85 ms for a Letter page at 100 dots per inch and 0.5 s at 300
  (zlib at its usual setting takes 30 ms and 0.2 s, for files 8% larger). The picture,
  its rows and the list of copies are all in memory at once, which for a picture with
  no two rows alike is several times its pixels.
- *Another program reads them.* The tests unpack the pictures with `base/inflate`, and a
  misreading that compressor and decompressor shared would go round unnoticed; see
  Testing for zlib and ImageMagick.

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

**An update that is cut off** (`Document::rebuild`). A file that was changed by adding to its
end has the changed objects twice, and the last copy wins. When the end of such a file is
lost, the last object in it is half there. A copy that the end of the file cuts off (the
object itself, or the data of its stream), or one in the damaged part of an object stream,
does not take the place of a whole copy before it: the object is read as it was before the
change. A page goes back as a whole: where its new page object is there and the new content
it names is cut off, the page object goes back to its earlier copy as well, which names the
content the page had. So a page whose new version is cut off is shown as it was, whole, and
not as a notice or as the top of the new one. Nothing of that is silent: `info` lists each
object taken from an earlier copy and why, `dump` says it of the page, and the window has a
strip under the page (`Page 3: the newest version of this page in the file cannot be read
whole; this is the one before it.`). The page is not called damaged, since what is shown is a
whole page. What is decided here:

- *The whole old page before half the new one.* The part of a changed page that did arrive is
  not shown where an earlier version of the page is in the file. An object with no earlier
  copy is used as far as it goes, as it always was: a page that is new and cut off shows what
  is left of it, under a strip that calls it damaged.
- *Object by object, and page by page.* Each object goes back by itself, so the objects of the
  update that are whole are used, and a file can come out part old and part new. Only a page
  is kept in step with what it refers to, and only with its content.
- *Only when the table is not used.* The file is read through, and this applies, when no
  `startxref` is found in its last 2048 bytes. When fewer bytes than that of an update
  follow the end of the file as it was before, the old `startxref` is still found, the old
  table reads, and the file opens as it was before the update, with nothing said about the
  update and none of its objects used.

One consequence of reading objects on demand: `info` lists the problems met so far, so damage to
a page that has not been read yet is not in it.

A page tree that loops (`Document::walkPages`). A kid may name a node the tree has been through
already: its own parent, itself, the top of the tree. Every object is taken once, the first
time the tree comes to it; a repeat is passed over with a warning and has no place among the
pages, so the pages are the ones that are there, each once, and a page listed twice is there
once. The catalog is where the tree hangs from and no part of it: a kid that names it is
passed over the same way, and a catalog that names itself as its page tree has lost the
tree, so the pages are found by reading through the file, as above. The tree is read 64
nodes deep.

A page the page tree lists but whose object cannot be read keeps its place, so the pages after it
keep their numbers. A file in which no listed page can be read does not open. A page fails when
its content is missing, or when its content had problems and nothing in it could be drawn; a page
that draws something is shown, with its problems as warnings in `dump`. Content that is
understood but not drawn yet (images of the kinds that are not read, shadings) is not a
failure: a page of nothing else still comes up empty, and `dump` says what was left out.

In script mode, `dump`, `text`, `save` and `timing` fail on a page that cannot be shown: the
script stops there with the reason on standard error and exit status 1. Turning to the page and
`screenshot` do not fail, because the window has something true to show. `find` reads every
page: it prints the hits of the pages it can read, says which it could not, and then fails
in the same way, so that a search that missed a page is not taken for one that found nothing
there. `text` and `save` with a list of pages (`text 10-14`, `save 10-14 page.png`) do
what the command on each of them in turn does: the pages up to one that cannot be shown
are printed or saved, and it fails there. `extract`
copies pages without reading their content: it fails on a page whose object cannot be
read, before anything is written, and copies a page with damaged content as it is (see
Pages into a file of their own). `highlight` reads every page it is given before it
prints or writes anything, and fails, with no file made, on one that cannot be shown,
when none of them has the text, and for a file that cannot be added to (see Highlights
added to a file).

**Rasterizer** (`render/raster`). One scanline rasterizer serves glyphs and shapes.
Each pixel row is cut into thin bands, at every eighth of its height and wherever an edge of the
shape starts or ends, so that inside a band every edge is one straight line from top to bottom.
On the middle line of each band the edge crossings are sorted and walked with a real winding
number, and the covered stretches are added with exact horizontal coverage, weighted by the
band's height. Between two straight edges the middle line times the height is the area, so a
pixel's coverage is exact down the row as well as along it: a level edge, such as the top of a
bar half a pixel thick, counts for exactly the part of the pixel it cuts off, wherever it lies.
The winding number gives both PDF fill rules and makes overlapping shapes fill as their union,
which the stroked font, the overlapping contours of a font program's glyphs and the lines
drawn along paths rely on. Two things are still approximate: where two edges cross inside a band (the
pieces of a stroked line do) the area is out by part of a band at most an eighth of a pixel
high, and a row with more than 64 edge ends in it, detail far below a pixel, is cut into the
eighths alone. The bands at edge ends cost time, since each is a walk over the row's edges: the
first drawing of a page's glyphs takes about a third longer than with the eighths alone (the
page of `mkpdf truetype` 22 ms for 17, the dense page of `mkpdf text` 62 ms for 44, at the
window's size); pages drawn from the glyph cache take what they did.

Several shapes can be swept as one (`Rasterizer::nextShape`, `sweepShapes`). Each edge then
belongs to a shape, each shape has a winding number of its own along the line and is inside
by its own rule, and a stretch is covered from where the line enters the first shape to
where it has left them all: what is inside any of them, each place once. That is how
shapes of one colour that meet are painted (see Edges that meet, under Filled paths).
Such a sweep can have thousands of edges in a row, and sorting their crossings anew for
each band is what it would spend its time on; so the edges are kept in the order they were
crossed in at the band before, and only those that have changed places are moved, with an
outright sort where that would take long (a row in which hundreds of edges start). A
sweep of one shape is what it was, to the pixel.

**Built-in font** (`font/builtin`). There is no font library and there are no font files, so the
viewer carries its own font. Each glyph is a few centre lines (lines, elliptical arcs, cubic
curves) written as a short string, drawn with a round pen. One set of shapes therefore gives
regular, bold (a thicker pen), slanted (a shear) and fixed-pitch text at any size and angle. Each
glyph is fitted to the advance width the PDF font gives it, so text takes exactly the room the
file intends even though the shapes are not the real font's. It is the stand-in for every font
the file does not embed, and for the embedded ones that are not read (CFF and Type 1). The
glyphs of an embedded TrueType program are drawn from the program (see Drawing from a program
below), through the same rasterizer and glyph cache.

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
glyphs and a subtraction give it, exactly, at any size. A font program's glyph has no pen: its
outline is drawn as a line (`render/stroke`), half inside the shape and half outside, with the
corners drawn out to a point up to the usual limit of ten line widths; `j` is followed for
lines along paths only, and `M`, `J` and `d` not at all yet, so the outline of text is always
joined that way and never dashed. A line wider than the type is tall is drawn at that width, so that a
file cannot ask for a glyph bitmap of any size. Modes 4 to 7 add the glyphs to a shape that
takes effect at `ET` and lasts until `Q`: later runs carry the number of their shape, and the
renderer makes each shape's mask (a byte a pixel, within its parent's mask) when the first run
needs it and frees it after the last. A page keeps at most 64 such shapes. Filled paths are
clipped by them as text is. Changing from a clipping mode back to a plain one
inside a text object is not allowed in PDF; minipdf then simply paints, where Ghostscript paints
nothing.

**Glyph cache** (`render/glyphcache`). A rasterized glyph is kept under a key of character, style,
advance, the exact 2x2 matrix and the quarter-pixel position; for a glyph of a font program,
the program's number and the glyph's number take the place of the first three. Text uses few sizes and angles, so
pages are mostly drawn by copying cached glyphs: a page of text takes about 1-2 ms once the cache
is warm. Glyphs larger than 256 px are drawn directly, clipped to the page.

**Viewer and scrolling.** The pages lie one under the other in a column: a margin of 12 pixels,
the first page, 16 pixels of background, the next page, and so on to a margin under the last.
The window shows the part of the column it is scrolled to, and the scroll position is the
number of pixels of the column above the window's top. A column shorter than the window is
centred in it and does not scroll. The column is as wide as its widest page and a margin
either side, with each page centred in it; it is wider than the window only after zooming
in, and then has a scroll position sideways as well. What is decided here:

- *Two ways to fit, and no page wider than the window in either* (`Zoom`). *Fit width*, which
  is how a file opens, has one scale for the whole document: the one at which its widest
  page is as wide as the window less the margins. Wide windows then show large pages,
  taller than the window, that are scrolled down through; a narrower page is centred and
  does not fill the window across, which is what one scale means. The scale depends on the
  window's width alone, so a window that is only made higher shows more of the same
  pictures. The widest page is found when the file is opened; it is the shown width that
  counts, after rotation and `/UserUnit`. *Fit page* fits each page by itself, as when the
  window showed one page at a time: no page is taller than the window either, and a page
  of another size, or turned the other way, is shown at another scale than its
  neighbours. The window opens as high as the first page with its margins and as wide as
  the widest, so that the first page has it to itself in both.
- *Zoom in steps* (`Viewer::zoomBy`, Ctrl with plus and minus). A step makes every page a
  fifth larger or smaller (`kZoomStep`, 1.2: four steps are about twice the size), counted
  from the scale the current page had when the first step was taken. The scale is that
  one times 1.2 to the number of steps, not the last scale times 1.2 again, so steps in
  and the same number out give exactly the scale they started from, and the same tiles.
  A stepped zoom has one scale for all pages and does not follow the window; W and F go
  back to the fitted ones. It stops at 64 pixels to the point (a Letter page 39,000 pixels
  wide) and at a tenth of a pixel to the point, and before any side of any page would be
  longer than a hundred million pixels, so that a file with a huge `/UserUnit` cannot ask
  for positions that do not fit a number. A step that would pass a limit is not taken; one
  that leads back towards the limits always is.
- *What is read stays where it is.* Nothing says where on the page the reader's eyes are,
  so the point that keeps its place through a zoom step is the one in the middle of the
  window: the page it is on and how far across and down that page it lies (or, between
  two pages, how many pixels beyond the edge of the nearer), which is put back in the
  middle at the new size. At the ends of the document it cannot always be: zoomed out at
  the first page, there is nothing above to scroll to. And each step rounds to whole
  pixels. So the point is remembered from one step to the next for as long as the window
  has not been moved in between, and each step starts from the remembered point, not from
  where rounding and the ends of the document have left the window: steps in and out
  again lead back to the very pixels they started from. The current page stays the
  current page through a step while any of it is in the window.
- *Sideways.* Where zooming in has made the column wider than the window, it scrolls
  sideways: by a wheel that turns sideways or a touchpad, by the wheel with Shift held,
  by H and L, and by the Left and Right keys, which turn pages only while there is
  nowhere to go sideways. Going to a page and scrolling down leave the sideways position
  alone, so a column of text that has been brought into the window stays in it.
- *Where the pages lie is worked out for the whole document at once* (`Viewer::layOut`), when
  the file is opened and when the window changes size. It needs the page boxes only, which
  opening reads anyway, so no page is read or drawn for it, and for 3000 pages it takes
  about a tenth of a millisecond. Positions are 64-bit numbers: a long document in a tall
  window is more than two thousand million pixels high.
- *A frame is put together from pictures of tiles of pages.* A page has no largest size:
  fitted to the width in a window 1920 wide a Letter page is 2454 rows, a page 200 inches
  long 44,600, and zoomed in it is as many columns. So a page is not kept as one picture
  but as tiles of 1024 by 1024 pixels, those along its right and bottom edges what is left
  (`kTile`). A tile is drawn the first time a pixel of it is in the window, from the page's
  display list through the page's matrix moved by the tile's corner, and kept; a frame is
  the background and, copied onto it, the part of each tile that is in the window.
  Scrolling therefore draws no glyph and no shape unless a tile comes into view that is
  not kept: with the pictures there, a frame of 800 by 1000 pixels takes a third of a
  millisecond to put together and one of 1920 by 1080 about one. A page of up to 1024
  pixels each way is one tile, so in a window of ordinary size a page is drawn in one go
  as before; the tiles do not depend on the window, so changing its height, or its width
  under a stepped zoom, draws nothing again. What a tile costs beyond its pixels is the
  walk through the page's display list, which every tile of the page makes: glyphs of the
  built-in font outside the tile are passed over, and so are filled shapes that reach no
  pixel of the tile, by the box around their points; but a line is made into its pieces
  for every tile, to see how far it reaches, and each shape's path is made into its
  polygons again for every tile it is drawn in. Each pixel is worked out from the whole
  page's geometry, so tiles meet without a seam: each of the nine sample pages, shown in
  tiles in a window 1920 wide and again zoomed in five steps, is pixel for pixel the page
  drawn whole (which `save` still does). Type over 256 pixels to the em, which is not
  kept as glyph pictures but drawn where it goes, is drawn from another corner in a tile
  than in the whole page, and a pixel in a million then comes out one level of 255 apart.
- *What is kept is counted in pixels*, and is what must fit and no more
  (`keptPixelsLimit`), the least recently used tile going first: the tiles in the window
  and the two rows of tiles prepared above and below them. Down, that is the window's rows
  and four tiles (the first and last tile in the window stick out by less than a tile
  each, and two are prepared). Across, it is the window's width while no page is wider
  than the window, and otherwise one tile more than the window is tiles wide, rounded
  up. For a window of 800 by 1000 that is 16 MB of pictures fitted and 40 MB zoomed in;
  for 1920 by 1080, 38 MB and 61 MB; however long the document, however large its pages
  and however far it is zoomed in. (The process as a whole stays at 35 MB and 63 MB
  scrolling through the 3000 pages of the sample book in the smaller window, and at 77 MB
  and 86 MB in the larger; the rest is the frame, the parsed pages and the glyph cache,
  which larger type fills up to its own limit of 32 MB.)
- *Tiles are prepared when idle.* The window sleeps in `SDL_WaitEvent` when there is nothing
  to do, and before that draws the row of tiles below the ones in the window and then the
  row above, of the same page or the next, as far across as the window reaches, so that
  scrolling down or up into either is a copy. Nothing is prepared to the sides: reading
  goes down. Drawing happens on the main thread for now: a tile that comes into view
  before it was prepared (a jump, a move sideways, or scrolling faster than tiles can be
  drawn) is drawn then, and that frame waits for it. All pending input is handled before
  drawing, so a held key or a spinning wheel moves the window once for each frame, by all
  that has come in, instead of queueing frames up.
- *The current page* is the one the title names and the commands of a script speak of
  (`dump`, `text`, `save`). (`text`, `save` and `extract` given a list of pages speak of
  those and leave the current page alone.) After scrolling it is the page with the largest share of itself
  in the window (also when pages are taller than the window, where it is the one whose
  rows in the window are the larger part of it), and of several that are in it whole the
  first; at the end of the document
  it is the last page, which could otherwise never be the current one when the page before
  it fits in the window with it. After going to a page (`page N`, `next`, the End key) it is
  that page, also where the end of the document keeps its top from reaching the top of the
  window. So the current page is kept beside the scroll position and worked out from it only
  when the position changes; it is not a function of the position alone.
- *Going to a page* puts its top at the top of the window, under the margin. The gap between
  pages is wider than the margin so that a page as high as the window allows then has the
  window to itself, without the edge of the next page along the bottom.
- *Lines and windowfuls.* The arrow keys move by a line step, a twentieth of the window's
  height and at least 8 and at most 40 pixels, and a notch of the mouse wheel by three; a
  touchpad sends parts of a notch, and what is left under a pixel is kept for the next
  event. PageDown and Space move by the height of the window less one line step, so that
  what was at the bottom edge is still there to read on from. In a window that a page
  fills, which is how the window opens, that would be up to 32 pixels short of the next page
  every time, with the page cut off at the bottom. So where the top of a page would come to
  lie within that last line step, it is put at the top of the window instead (and going up,
  the end of a page at the bottom): everything above it was in the window before, so nothing
  is passed over, and such a window moves by whole pages however often the key is pressed.
- *When the window changes size or the fitting changes* (W, F) the pages change size, and
  the place is kept: what was in the top row of the window is in it afterwards. That is
  the page the row is in and how far down that page it lies, or, between two pages, how
  many pixels beyond the edge of the nearer (`placeAtTop`, `restorePlace`), so a line of
  text at the top of the window stays there whole, and a page at the top of the window
  stays there with its margin. The top is kept, where a zoom step keeps the middle,
  because a window made narrower then loses nothing that was in it: everything moves up
  towards the top row. The place is remembered like the point of a zoom step, and for the
  same reason: the edge of a window that is dragged gives a new size for every pixel it
  passes, each one rounds the place to a whole row, and a place worked out again from
  that row every time wanders (a row offset that is under half the page stays the same
  number of pixels while the page shrinks by one, so it ends up further down the page).
  For as long as the window has not been scrolled in between, each change of size
  therefore starts from the remembered point: the sizes on the way lead where one change
  would, and dragging back leads to the very row it started from, also from the end of
  the document, where the place cannot be kept. The current page is not worked out
  again; it stays the one it was.
- *The strip* along the bottom of the frame names its page (`Page 3 is damaged: ...`), since
  several can be in the window. There is one strip: for the current page, or else for the
  first page in the window that has something to say, so that no damaged page is on screen
  without it. It also says when a page is the version before one that is cut off.
- The parsed content of the pages near the current one is kept (32 pages, or as many as are
  in the window when those are more).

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
that is in the `/ToUnicode` map and, sometimes, in the font program, which is not asked for it
yet (a TrueType program in a composite font need not have a code map at all). So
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

**TrueType programs** (`font/truetype`, `font/outline`, `pdf/font`). A file that embeds a
TrueType font carries the font file as a stream: `/FontFile2` in the font descriptor, or
`/FontFile3` of the kind OpenType, which may have TrueType outlines in it. When a font is
loaded, the stream is unpacked through `Document::streamData` and handed to `TrueType::read`,
which keeps the bytes and finds the tables: the list of tables, `head` (the units to the em,
and which of its two forms `loca` has), `maxp` (how many glyphs), `hhea` and `hmtx` (the
advances), `cmap` (from character codes to glyphs) and `post` (the glyphs' names). Nothing of a
glyph is read until `TrueType::glyph` asks for it. Then its points are read from `glyf`, at the
place `loca` gives, and made into an `Outline`: closed contours of straight pieces and quadratic
curves, in the units of the font, which is what drawing takes. A font does not change after
it is read, so several threads may read glyphs from it. `font` and `outlines` in script mode
print what was read. What the reader decides where the format leaves room:

- *Points off the outline.* A point is on the outline or is the control point of a curve. Two
  control points in a row have a point on the outline half way between them, which the font
  leaves out. A contour whose first point is a control point starts at its first point on the
  outline; one with no point on the outline starts half way between its last point and its
  first. A contour of one point has no shape (fonts keep such points to fit parts by) and adds
  nothing to the outline.
- *Glyphs made of parts.* A glyph may be other glyphs, each scaled or sheared by up to four
  numbers and then moved: by an offset, or so that one of its points comes to lie on a point of
  the glyph so far. A flag says whether the offset is scaled along with the part, as fonts
  from Apple's tools have it, or not, as Microsoft's; when it is, the offset is multiplied by
  the lengths of the rows of the part's matrix and rounded to whole units, which is FreeType's
  reading (the comparison with FreeType is what showed the rounding). (Ghostscript's
  own reader leaves the offset alone whatever the flag says, and does not read parts fitted
  by points at all.) Parts may be made of parts 16 deep, and one glyph may have 4096 parts and
  131,072 points in all, which is beyond what the format's own 16-bit counts allow a sound
  font; a font whose glyphs name each other in a circle runs into the first of these.
- *Instructions.* The small programs that fit a glyph to the pixel grid are passed over. The
  outlines are the designed ones.
- *Code maps.* Formats 0, 4, 6 and 12 are read, which are what fonts for Latin text and
  Unicode fonts have. The others (2, 8, 10, 13, 14) are listed by `font` as not read.
- *Glyph names.* `post` in its formats 1 and 2 names the glyphs, mostly by their place in the
  list of the 258 glyphs of the first Macintosh fonts. That list is one of the tables
  `scripts/make_font_tables.py` takes from Ghostscript, in Ghostscript's spelling, so a name
  that is not found is looked for by the character it stands for: `mu` finds `mu1`, and
  `Delta` finds `increment`.
- *Collections.* Of a file with several fonts in it, the first is read.

*Damaged programs* follow the rules for damaged files. The reader never throws and never reads
past the bytes it has. A program is refused as a whole only when it is not a font, or lacks a
table without which no glyph can be found (`glyf`, `loca`, `head`); the PDF font then says so
(`embedded program cannot be read (it has no loca table, ...)`) and is drawn like a font that
is not embedded. A table that is cut short, a missing `maxp`, a `loca` with fewer places than
the font has glyphs: the program is read as far as it goes and says what is wrong (`read in
part`). A glyph whose data cannot be read (it stops early, its flags run on, a part is
missing) is refused by itself with the reason, and the glyphs around it read. Since glyphs are
read when asked for, that is found then and not when the font is loaded: `outlines` says it,
`dump` cannot. As with RunLength data, overwritten bytes can still be glyph data, and then give
a wrong shape without complaint; the checksums of the tables are not checked.

*Which glyph a code draws* (`matchGlyphs` in `pdf/font`). PDF has two rules for a simple font.
One that is not symbolic and names an encoding goes by glyph names: the name's character in the
program's Unicode code map, else the name's Mac OS Roman code in its Macintosh code map, else
the name itself among the glyph names. Any other font goes by the code alone, in the program's
symbol code map (where the codes are as they are or moved up to U+F000, U+F100 or U+F200) or
else its Macintosh one. Many files flag their fonts wrongly or embed programs with other code
maps than the rule expects, so where the rule finds nothing, what else there is is tried: the
glyph names for a font flagged symbolic that has an encoding, the code in a symbol map for a
font that names an encoding but whose program has no other map, and the code as a character
where a Unicode map is all the program has. `font` says which was used. In a composite font
the CID is the glyph number, unless `/CIDToGIDMap` is a stream of two bytes for each CID. The
result is `Font::glyphOf`, which the content interpreter asks for every glyph it places.

The program is unpacked when the font is first loaded, once for each font of a document, and
its bytes are kept as long as the font is. That costs a page the time to unpack its fonts the
first time it is read, and a document the memory of the fonts of the pages visited; the memory
budget planned for the caches will have to count them.

**Drawing from a program** (`pdf/content`, `render/flatten`, `render/glyphcache`,
`render/renderer`). A glyph in the display list carries the number of the glyph of its font's
program that draws it, which the content interpreter takes from `Font::glyphOf`. The renderer
names that glyph in the cache key together with the program's number (`TrueType::id`, which no
two programs read by the process share, so that a key stays good after its font is gone and
never means a glyph of another font). On a miss the cache reads the outline, maps it to pixels
by the run's matrix divided by the font's units to the em, and adds each contour to the
rasterizer as a polygon, to be filled by the non-zero rule: contours that run the other way
are holes, and contours that overlap, as the bars of the sample font and the parts of many
real glyphs do, fill once. What is decided here:

- *Curves.* A quadratic curve is cut into pieces of equal parameter, as many as keep the
  pieces within a twentieth of a pixel of the curve: n pieces are nowhere further from it than
  |start - 2 control + end| / 4n². Small type therefore costs a few pieces a curve and large
  type stays round. The pieces lie inside a rounding, so a round dot five pixels across
  encloses 2.5% less than its outline, and larger shapes lose less.
- *Anti-aliasing* is the rasterizer's: the share of each pixel that the shape covers, exact
  along the row and down it, so that a bar under a pixel thick has the weight its outline
  gives it wherever the glyph falls on the pixels (`test_glyphdraw` measures it down to 5.6
  pixels to the em: no pixel more than 0.06 from its true share, all glyphs together within
  0.5%, which is the straight pieces of the curves).
- *Place.* A glyph's origin is rounded to a quarter of a pixel each way, as for the built-in
  font, so the same letter has at most 16 pictures at one size, and in one line of text
  four. That keeps the spacing of a line even to an eighth of a pixel, but in small type it
  shows: a stem three quarters of a pixel wide is one dark column of pixels in two of the
  four places and two grey ones in the other two, so the same letter looks sharper here and
  softer there along a line. Whole pixels would give each letter one picture and make the
  gaps between letters uneven instead (the pitch of 6 point type at 100 dots per inch is 3.75
  pixels: three gaps of 4 and one of 3), as Ghostscript's picture of that page has them;
  fitting the stems to the pixels is the cure, and is planned.
- *No fitting to the pixel grid.* The outlines are drawn where they are, with grey edges;
  the instructions a font carries for moving them onto pixels are not run. It keeps a page
  the same at every zoom, but small type is softer than fitted type. (Ghostscript does fit its text, which is why its picture of a line
  of text and minipdf's differ by up to a pixel per glyph.)
- *Size.* The file's own width for a glyph moves the text on; the glyph is drawn at the size
  the outline has, and not fitted to that width as the built-in font's shapes are. The advance
  in the program is not looked at.
- *Glyphs of any size.* A program may put points anywhere, so a glyph can be far larger than
  its type: one wider or taller than 1024 pixels is not kept but drawn where it goes, clipped
  to the page picture, as glyphs of type above 256 pixels are. A glyph is never left out
  because of where its origin is.
- *What the program cannot give.* A code the program has no glyph for draws its glyph 0,
  which a font keeps for that, like any other. A glyph whose data cannot be read is drawn by the built-in font from the character
  the code stands for, and `dump` counts those under `not drawn`; the content interpreter
  tries each glyph of a page once to know. A simple font whose program has no code map and no
  names that lead from its codes to any glyph is left to the built-in font as a whole, which
  at least shows the right letters. A composite font is drawn from its program by CID whether
  or not it has a `/ToUnicode` map; without one only its text is missing, which `dump` says
  and the window does not.
- A font dictionary written straight into a page's resources, not as an object of its own, is
  loaded again for every page, and its program is then another program to the glyph cache.

**Filled paths** (`pdf/content`, `render/flatten`, `render/renderer`). The operators `m l c v y
h re` build a path, and it is filled with the fill colour by one of PDF's two rules: `f` or
`F` by the non-zero winding rule, `f*` by the even-odd rule.
A filled path is an item of the display list: an `Outline` like a glyph's, in page units, with
cubic curves, a colour, its rule and the text clip in force. The renderer maps it to pixels,
cuts its curves into straight pieces (`flatten`), and gives each subpath to the rasterizer as
a closed polygon, so one sweep with a real winding number fills it. By the non-zero rule a
contour that runs the other way round inside another is a hole, one that runs the same way is
not, and a line that crosses itself fills what it winds around. By the even-odd rule the
sweep asks whether the winding number is odd, so the way a contour runs does not matter: a
contour inside another is a hole, a third inside that is filled again, and the middle of a
star drawn as one line, which the line goes around twice, is left open. What is decided here:

- *Points are put through the matrix when they are given.* A point of a path is in the
  coordinates that `cm` has set up at that moment, as PDF has it, so the path is kept in page
  units and nothing of the matrix is needed later. `v` and `y` become ordinary cubic curves,
  with the control point they leave out filled in; `re` becomes four corners and a close.
- *Subpaths.* A fill closes every subpath, so an open one is kept as it is and closed by the
  rasterizer. After `h` or `re`, a line or curve with no `m` before it starts a new subpath
  where the closed one started. An `m` that nothing is drawn from adds nothing. The path is
  not part of what `q` saves, and every painting operator, and `n`, ends it.
- *Curves.* A cubic curve is cut into pieces of equal parameter, as many as keep them within
  a twentieth of a pixel of the curve, as for the quadratic curves of glyphs: n pieces are
  nowhere further from it than 3/4 of the larger of |start - 2 c1 + c2| and |c1 - 2 c2 + end|,
  over n². A curve gets 128 pieces at most, which is enough for a quarter of a circle 3000
  pixels across.
- *Colours.* The display list has every colour as RGB, for text, fills and lines alike.
  Grey and RGB are taken as they are, and CMYK (`k`, `K`, and four numbers to `sc` or
  `SC`) by the rule PDF gives for turning DeviceCMYK into DeviceRGB: red is
  1 - min(1, cyan + black), and green and blue the same from magenta and yellow. The
  black is added to each ink, not multiplied in: (1 - c)(1 - k), which was here first,
  agrees wherever a colour has no black or nothing else, and is too light everywhere
  between (half cyan with half black keeps a quarter of its red, a dark blue comes out
  pale). Ghostscript gives the same numbers with `-dUseFastColor`; without it, it takes
  CMYK through the profile of a press, which no rule of this kind gives and which is
  left to the work on colour spaces.
- *Paint order.* The display list keeps its runs and its shapes in lists of their own, since
  text extraction wants the runs alone, and a third list says in which order they are
  painted. A shape painted after text covers it.
- *Shapes of any size.* The rasterizer takes no point further out than ten million pixels and
  would drop an edge that has one, which would leave the shape open. A polygon that reaches
  beyond a million pixels is therefore cut down to that square first (against each side in
  turn, with the cut-off part replaced by pieces along the side, which leaves the winding
  number of every point inside as it was, and with it what either rule makes of the point),
  so a rectangle of any size around the page still covers the page. A point more than 10⁹ points from the origin, or one that is no number at
  all after a damaged `cm`, is refused when the path is built: the operator is skipped with a
  warning, like one with too few operands.
- *What is not drawn yet.* Clipping paths (`W`, `W*`). A shape whose fill colour is a pattern
  (`/P1 scn`) is left out, not drawn in the colour that was set before. `dump` counts each
  kind under `not drawn`, and lists every shape that is drawn with the box around its points,
  its colour, what its path is made of, and `(even-odd)` where that is its rule.
- *Edges that meet* (`ShapePainter::paintRun`). Each shape is painted by the share of each
  pixel it covers. Where two shapes meet along an edge that falls inside a row or column
  of pixels, each covers part of those pixels, and painted one after the other they let
  what is under them show through a little: a pale line between two bars, as in most
  viewers that smooth edges this way. One path made of both pieces has no such line,
  since one sweep fills it. So shapes that follow one another in the paint order in one
  colour and under one clip, fills and lines alike, are painted as if they were one path:
  the rasterizer sweeps them together, each inside by its own rule, and covers what is
  inside any of them once. With one colour the order among them does not matter, so
  nothing else changes; it also means that a shape painted twice has edges no darker than
  painted once. What is decided here:
  - *Only those that share a pixel.* Sweeping many shapes together costs more than
    sweeping each (every band walks all their edges in the row) and rounds a pixel's
    share from other sums, a level of 255 apart in places. So of such a run only the
    shapes whose pixels touch are swept together: those whose boxes of pixels overlap,
    directly or through others (`groupByPixels`). The box of a fill is the one around
    the points of its path; for a line it is the box around the pieces the line is made
    of, measured by making them once more, since a guess at how far a pointed corner
    reaches would group lines that are well apart. Shapes that share no pixel are
    painted by themselves, exactly as before: the four sample pages of shapes and lines
    have not changed in a single pixel.
  - *The same in every tile.* The boxes are worked out from the whole page's geometry and
    no shape is left out of its group for lying outside the picture being drawn, so every
    tile sweeps the same shapes together and has the pixels of the page drawn whole. A
    group that reaches no pixel of the picture is passed over as a whole.
  - *Bounded.* Finding the groups goes through the boxes from left to right, or from the
    top down where fewer then lie side by side. A run that would take more than four
    million pairs of boxes is swept as one group, which is as right and only slower.
  - *What it leaves.* Shapes in two colours that meet inside a pixel still show a little
    of the paper between them, and so do shapes of one colour with something else
    painted between them in the paint order, and a shape next to a glyph. Getting those
    right takes knowing, for each pixel, which part of it each shape covers, not only
    how much.

**Lines along paths** (`pdf/content`, `render/stroke`, `render/renderer`). `S` draws a line
along the path in the stroke colour, `s` closes the path first, and `B`, `b`, `B*` and `b*`
fill the path and then draw the line over the fill. A line is a `Shape` of the display list
like a fill, with the same path, marked as a line, with its width and the matrix that was in
force when it was drawn. The renderer makes it into polygons (`strokeLine`, which also draws
the outlines of glyphs; the built-in font has its round pen next to it): a rectangle for each
straight piece and what
fills the gap on the outside of each corner, all wound one way, so that the rasterizer's
winding number fills their union once, also where a line crosses or runs back over itself.
What is decided here:

- *The pen is round in the units of the content.* PDF draws a line with a pen that is a
  circle, one line width across, in the coordinates of the moment of `S`. Where `cm` has
  stretched them one way more than the other, the pen is an ellipse on the page: a circle
  drawn through such a matrix has a thicker line at its sides than above and below. So the
  path, which is kept in page units, is taken to a space in which the pen is a circle again
  (the content's units, scaled evenly to the size of pixels so that the stroker's tolerances
  keep their meaning), the line is made there, and each of its pieces is brought back. The
  matrix is the one in force at `S`, not the one the points were given under. A matrix that
  squeezes everything flat leaves a pen that covers nothing, and the line is not drawn.
- *Width.* The line is as wide as the file says, to the fraction of a pixel, and painted by
  the share of each pixel it covers: a line a third of a pixel wide is a third as dark, and
  no line is made wider to be seen. A width of 0 is the one exception, which PDF defines as
  the thinnest line the device has: it is one pixel wide at every zoom.
- *Corners.* `j` chooses among PDF's three, and the shape keeps the choice of the moment of
  `S`. By default (0, a miter join) a corner is drawn out to a point as long as the point is
  no longer than ten line widths, which is down to an angle of 11.5 degrees between the two
  pieces, and cut off beyond that. Round (1): an arc of the line's width around the corner
  point, from the end of one outer edge to the start of the next. Bevel (2): cut off
  straight across between those two. All three differ only in the piece that fills the gap
  on the outside of the bend: the wedge between the two edge ends for a bevel, the wedge
  drawn out to a point for a miter, and a slice of a disc for a round corner, its arc cut
  into straight pieces that stay within a twentieth of a pixel of it. PDF words the round
  corner as a whole disc around the corner point; only the slice is added, which is the
  same wherever the pieces of the line are longer than half its width, and where they are
  shorter (a wide line along a tight curve) it keeps discs from showing behind an end that
  is cut off square. A path that turns straight back has half a disc there when corners are
  round and nothing otherwise. Since the corner is made in the space where the pen is a
  circle, a round corner through a matrix that stretches is part of an ellipse on the page,
  like the pen. A number other than 0, 1 or 2 is not taken, with a warning.
- *Ends, the limit and dashes.* An open subpath is cut off square where it ends (PDF's
  default, butt caps), a pointed corner has the limit of ten, and no line is dashed. `J`,
  `M` and `d` are read, and a line drawn while they ask for something else is drawn all the
  same and counted by `dump` under `not drawn`, so that a page of dashed lines does not
  pass for one that was drawn as written. (The limit counts only for a line whose corners
  are pointed.)
- *Open and closed.* A subpath is closed for a line only where the file closes it (`h`, `re`,
  or the closing that `s` and `b` do): it then has a corner where it starts. One that merely
  comes back to its start has two ends there. A subpath of one point, or of pieces without
  length, draws nothing, since ends that are cut off have nothing to show for it.
- *Curves* are cut into straight pieces as for fills, and the pieces are joined like any
  corner, by the kind `j` has set; their corners are far too blunt to show, so a curve
  looks the same with all three.
- *Lines of any size.* Each piece is cut down to the square the rasterizer can take, like a
  filled polygon, so a line from far outside the page crosses it where it should, and one
  wider than the page covers it.
- *Colour.* A line drawn in a pattern (`/P1 SCN`) is left out and counted, like a fill.

**Images** (`pdf/image`, `render/imagecache`, `render/renderer`). `Do` with an image
XObject, and an image written into the content between `BI` and `EI`, paint a picture into
the square that the matrix of the moment makes of the one from (0, 0) to (1, 1). Drawn are
images in grey and in red, green and blue, with 1, 2, 4, 8 or 16 bits to a sample and a
`/Decode` array, packed with any of the filters that are read. An image is an item of the
display list (`PlacedImage`): the image, its matrix, and the text clip in force. What is
decided here:

- *The pixels are not in the display list.* A page of a scanned manual is one picture of
  tens of megabytes, and the parsed pages near the current one are kept (32 of them), as
  are the pages `find` goes through. So an `Image` is what the dictionary says and where
  the data lies, and nothing of the data is read until the image is drawn. `find` and
  `text` never unpack a picture.
- *An image unpacks itself.* It keeps the file (which a document shares with it), the
  place and length of its data, the key of a locked file and its filters with their
  settings (`FilterStep`), and `Image::pixels` undoes them with `undoFilters`, which is
  the loop that was in `Document::streamData` and is still what that runs. So drawing
  needs no `Document`, a display list can be drawn after its document is gone, as the
  tests do, and unpacking can move to another thread with the drawing.
- *One image for each object.* `Document::image` loads an image XObject once, like a
  font, so the logo on every page is one `Image` with one number (`Image::id`), which is
  what its pixels are kept under. An inline image is a new one each time its page is read
  and holds a copy of its data, which is short.
- *Pixels are bytes.* Whatever the samples are, `Image::pixels` gives one byte for each
  component of each pixel with `/Decode` applied (`ImagePixels`), through a table of what
  each sample value stands for. Of 16 bits the first byte counts. That is what is drawn
  from and what is kept.
- *What is kept is bounded* (`ImageCache`). The viewer keeps the pixels of the images
  drawn last, 64 MB of them, the one used longest ago going first, so that the next tile
  of a page, or the page drawn again, does not unpack its pictures again. An image whose
  pixels would not fit by themselves is unpacked every time it is drawn. Paging through
  ten pages that are each one picture of 1700 by 2200 pixels (11 MB of pixels), the
  process levels off 75 MB above what it has for a book of text, and stays there going
  back and forth.
- *A pixel is painted when its middle is in the image, and painted whole.* The edges of
  an image are not smoothed as those of shapes are. Pictures are often cut into strips
  or tiles that meet edge to edge, and two smoothed edges that meet inside a pixel let
  the paper show between them (see Edges that meet); by the middle, every pixel belongs
  to one strip. Ghostscript paints images the same way, which is what lets the two be
  compared pixel by pixel. An image that is turned has a stepped edge for it.
- *Larger: the pixel under the middle. Smaller: the mean.* Where a pixel of the image is
  as large as one of the picture or larger, the picture's pixel takes the colour of the
  image's pixel under its middle: PDF asks for no smoothing unless the image has
  `/Interpolate`, which is not read, and it keeps a screenshot that is zoomed into
  sharp. Where the image has more pixels than the picture, taking one of them would
  drop the others, and fine lines and small type would come and go; the picture's pixel
  is then the mean of the image's pixels it covers, each by the part of it that is
  covered. That is exact for an image that stands upright; for one that is turned, what
  a pixel covers is taken as the upright box around it, which is a little too much. Each
  direction is judged by itself, so a picture can be smaller across and larger down.
- *Upright images go a quicker way* (`paintUprightImage`). What a column of the picture
  covers of the image is the same in every row, and what a row covers the same in every
  column, so both are worked out once. The page of one picture above takes about 45 ms
  to unpack and 35 ms to paint at the size of the window; drawn again, the 35.
- *A tile draws the images that reach it.* Whether an image reaches a pixel of the
  picture is found from its corners before its data is asked for. Every pixel is worked
  out from where its middle lies on the page, so tiles meet without a seam, as for text.
- *Damaged data is seen.* The rows that unpack before the damage are the picture's and
  are drawn; the rows that are missing are painted grey, not left as paper, so that a
  picture that is cut off does not pass for one that ends there, and one with no data at
  all is a grey box and not nothing. `dump` unpacks the page's images to say which are
  damaged and how many rows each has; the window has no strip for it.
- *What is not drawn is counted by what it is.* An image packed with a filter that is
  not read (`images packed with DCTDecode (JPEG)`), in a colour space that is not grey
  or red, green and blue (`images in the colour space Indexed`), an image mask, one with
  a number of bits there is none of, or of a size that cannot be read or is beyond 256 MB
  of pixels: each is left out and counted under `not drawn` in `dump`, by kind, when
  the page is read, since all of that is in the dictionary.
- *Colour spaces by their components.* `DeviceGray` and `DeviceRGB`, and the spaces that
  are those with a profile or a white point: `CalGray`, `CalRGB`, and `ICCBased` with one
  or three components. The profile is not read, so such a picture has the colours its
  numbers would have as plain grey or red, green and blue.
- *Masks are not read.* `/SMask` and `/Mask` say where an image lets the page show
  through. Such an image is drawn whole, and `dump` counts it.
- *Where an inline image ends.* Its data follows `ID` and is no PDF syntax: the bytes of
  a picture can say `EI` anywhere. Where the data is not packed, its length follows from
  its size, and `EI` is looked for after that many bytes. Where it is packed, or the size
  does not lead to an `EI`, the data ends at the first `EI` that stands alone, with white
  space either side, as before images were drawn.

**Text extraction** (`pdf/text`). The text starts out in drawing order, with a line break where
the baseline moves or the text goes back along it, and a space where there is a gap wider
than a fifth of the type size. Lines that were drawn in pieces are then put together, and
the lines of the page are put in the order they are read in where that can be told (both
below).
Letter-spaced text must not turn into single letters, and there are two ways it is made.
Character spacing (`Tc`) is part of each glyph's advance in the display list, so it makes no gap
at all. Letters moved one by one (numbers in a `TJ` array, or an operator per letter) do make
gaps; there the usual gap between the letters of one operator, or failing that of the line, is
taken as the letter spacing, when there are at least five gaps and most of them are alike, and
only what is wider than that by a fifth of the type size is a space.

*A line drawn in pieces out of order* (`mendLines`). Some files draw the letters of a word
from the last to the first, the second half of a line before the first, or a word in another
font after the rest of its line, into the room left for it. Drawing order alone would give
each piece a line of its own, and the word would be nowhere in the text. So what was drawn in
one go is a line only to begin with, and lines that belong together are put together: those
that run the same way (to within about a degree), lie on one baseline (within 0.3 of the
smaller type's height) and reach each other (no more than 0.8 of the larger type's height
between them along the line). Their pieces, a piece being a stretch with no gap in it wide
enough for a space, are sorted by where they stand along the line, and the mended line
takes the place of the first of them in the text. The gaps between the pieces are then
judged like any others, so the spaces between words and the letter spacing come out as for
a line drawn in order. Three things keep this from doing harm:

- *The same text twice.* A piece that says what the piece under it says, within a quarter
  of the type's height of it at both ends, is text drawn twice a hair apart to make it bold
  or give it a shadow. It is in the text once, the first drawing of it.
- *Text over other text.* Where pieces lie over each other by more than 0.3 of the type's
  height and say different things (a word and a row of underscores under it), sorting them
  into each other would leave neither readable. Those lines stay as they were drawn, each
  on its own.
- *The reach.* 0.8 of the type's height is more than a space between words in justified
  text and less than the gutter between columns, so the first lines of two columns, which
  share a baseline, stay two lines. Columns set closer than that would be read across.
- *Twice means in the same place.* Lines count as on one baseline when they are within 0.3
  of the type's height of the first of them, not of each other in a chain, and text drawn
  twice has to agree across the line as well as along it. A page of rows set closer than
  their type is high lost half its words before that was so.

A page that draws each of its lines in one go, which nearly every page does, is not touched
by this.

*Reading order* (`putInReadingOrder`, `ReadingOrder`). A file may draw its lines in any
order: a page of text from the bottom up, the foot before the body, and text in columns
line by line across the columns or with the right column first. The text and the search
are of use only in the order the page is read in, so the lines are put in that order
where the page shows what it is, from where the lines lie and nothing else. What is
decided here:

- *What is ordered.* The lines that run the way most of the page's text runs, cut into
  segments wherever a line has a gap of an em or more, since a line drawn across two
  columns is one line to begin with. Everything is worked out along and across that
  direction, so a page set sideways is ordered like an upright one; vertical writing,
  whose lines are columns read from the right, falls under the same rule but has not been
  tried. Text at other angles (a stamp up the margin, the label of an axis) stays behind
  the line it was drawn after.
- *Columns are found by the white between them.* A band of white at least an em wide that
  runs down through a part of the page, with text on both sides, may be the room between
  two columns: then what is left of it is read before what is right of it, and each side
  is looked at again by itself, which finds a third column, or a table inside a column.
  The band with the fewest lines across it is tried first, the wider before the narrower.
- *Lines across the band.* A title, an abstract, the caption of a wide figure and a page
  number lie across the band. The rows they are in cut the page into parts above and below
  them, which are read from the top down: the parts across as they are, the parts between
  them column by column, each part judged by itself. A row at the very top or bottom of the
  columns that stands more than twice the usual distance from them (a running head in two
  pieces, a line of footnotes) is read before or after the columns, not as the first line
  of one column and the first of the next. The last line of a caption or an abstract is
  often too short to reach the band: a line alone in its row, straight under a line that
  lies across, in the same type and starting where that one starts, is counted with it and
  not as the first line of the column under it.
- *Above a figure and under it.* A figure as wide as the page, halfway down it, has
  columns above it and columns below it. They are read both columns above, then the
  figure with its labels and caption, then both columns below, and that in whatever order
  the file draws them: a file that draws the left column whole, past the figure, and then
  the right one is read the same way. This is what the rule above gives, and it is the
  owner's choice of the two readings there are; the other runs down each column past the
  figure, and nothing in where the lines lie tells which a page means. A figure is known
  to lie across the columns only by a line of it that does, which is nearly always its
  caption.
- *A few lines next to a figure.* Two lines of each column under a figure are too few to
  be seen to be columns, and would be left as they are drawn. They are read as columns,
  the left ones before the right ones, when each starts where the lines of its column on
  the other side of the figure start (or up to 2.5 of the type's height in from there, as
  the first line of a paragraph does), ends within the column, is in the column's type
  (0.9 to 1.25 of its height, so a heading passes), has its row to itself on its side,
  and one of them at least is a full line. Rows further from them than 2.5 of the type's
  height are looked at by themselves, so the labels in the picture do not spoil it.
- *The labels in a figure.* The numbers and names in a picture stand under the columns
  with no line across the page between, and would be read as the last lines of the
  columns. At the top and the bottom of columns, rows that stand apart from the rest by
  more than twice the usual distance are taken off when half of them cannot be lines of
  the columns by where they start and end, or have two pieces on one side; they are read
  row by row, between the columns and the caption. Their type is not asked about here,
  since footnotes are smaller than the text and are lines of their column. Labels nearer
  to the text than that, or ones that start where its lines do, stay in the column they
  stand in.
- *What makes it columns: running text.* White between two things is also what a table
  has, and a chart, and a list with its numbers out in front. Text in columns is told from
  those by its lines being full: a line is full when the first word of the line under it
  would not have fitted on it, as measured against the right edge of its side (the furthest
  that two lines reach, so that one line sticking out does not make the others short). In
  text set flush on both sides the full lines end at that edge to within 0.15 of the type's
  height, which hardly anything else does: three such lines, and a third of all on the side,
  make it running text. Text set ragged has nothing so plain, and the sentences in the cells
  of a table can be full lines by chance, so there it takes five full lines and half of all.
  In Chinese, Japanese and Korean, which are written without spaces, every character counts
  as a word. Running text on one side of the band is enough, because a column of text may
  stand beside a table or a figure, or beside the three last lines of the article; a side
  must be more than one line high, though, so that a page number next to a running head
  is no column.
- *Labels are not a column.* What stands left of running text, is not running text itself
  and stands line for line next to it (three in four of its lines on a baseline of the
  other side, or half where there are fewer than eight) is the numbers of a list, the
  terms of a glossary, the first cells of a table: read with what it stands next to, not
  before it.
- *Where it cannot tell, the page is left as it is drawn.* Drawing order is right for most
  files, and a wrong guess is worse than none: sorting two columns by height that were not
  seen to be columns would shuffle them into each other. So a part of the page with a band
  of white through it that was not taken for columns (a table, a chart, labels beside their
  text, two short blocks side by side, text of one long word to the line) stays in the
  order it was drawn in. Only a part with no such band is one column and is read from the
  top down, when it is running text or has one piece of text in at least four rows of
  five; rows there are read from left to right, and a raised figure belongs to the row
  it shares more than half its height with, not to the line above. A table is therefore
  read by rows when it is drawn by rows and by columns when it is drawn by columns.
- *Bounded.* A page of more than 20,000 segments is left as it is drawn. For the rest the
  work is counted, and a page made to be slow keeps the drawing order for what is left
  when the count runs out; parts are taken apart at most 48 deep, and 12 bands are tried
  in each. On the sample book the whole of it adds less than a tenth of a millisecond to
  a page.

A page that is drawn in the order it is read in comes out as before. The text of every
sample page from before there was a reading order is byte for byte what it was, but for
one line: the turned page of `mkpdf tour` draws the label in its top-right corner last,
and it is now read first.

**Search** (`pdf/search`, with `pageText` in `pdf/text`). Search reads the text that
extraction gives, so that what is found is what `text` prints, spaces and line breaks put
back included. `pageText` is the extraction itself (`extractText` is its characters as
UTF-8): the text character by character, each with the run and glyph of the display list it
came from, and none for a space or line break that was put in. A hit is a stretch of those
characters, and its place on the page is read off the glyphs at its two ends. So far the
only user is `find` in script mode, which goes through every page and prints the hits. What
is decided here:

- *What counts as the same.* Both texts are folded before they are compared
  (`foldForSearch`): capitals become small letters, the ligature characters (U+FB00 to
  U+FB06, which a font without a map can name) become their letters, and every stretch of
  spaces and line breaks becomes one space. The case table is written here and covers
  Latin with its accented letters, Greek (the two small sigmas are one letter) and
  Cyrillic, one character for one; `ß` does not find `SS`, and an accented letter does not
  find the plain one.
- *Anywhere in the text.* The needle is found inside words as well (`age` in `page`), as
  find-as-you-type will want it. A hit starts no earlier than where the one before ended.
- *Across a line break.* A space in the needle matches a line break on the page, so two
  words are found where the line turns between them, and the hit then has a stretch on
  each line. The line that follows is the next one in reading order, also from the foot of
  one column to the head of the next, however the page draws its lines; where the reading
  order could not be told (see above), it is the line the page draws next.
- *A word divided at the end of a line* (`lineEndHyphens`, `matchEnd`). A page that sets
  `compres-` at the end of one line and `sion` at the start of the next has the word
  `compression`, and a search for it has to find it there. The text is left as the page
  has it, hyphen and line break; it is the comparison that passes over them. A hyphen
  that ends a line, with a letter straight before it and a letter first on the next
  line, may be a division: the needle is then also matched with the hyphen and the line
  break left out. Nothing on the page tells such a hyphen from the one in a word that
  is written with it (`well-`, `known`), so both readings are tried at every such
  place, each by itself: `well-known` finds it with the line break left out and the
  hyphen kept, `wellknown` finds it too, which costs a needless hit for a word nobody
  writes that way, and one needle can pass several line ends, each in its own way.
  With a figure either side (`pages 3-`, `5`) the hyphen is kept and only the line
  break may go: `3-5` finds it and `35` does not. The hyphen of the keyboard, the soft
  hyphen (U+00AD) and the hyphen proper (U+2010) count; a dash with a space before it,
  a hyphen followed by a space within a line, and a hyphen that starts a line do not.
  The hit runs from the first letter to the last, with a stretch on each line, the
  hyphen in the first; its text is the page's, `compres- sion`. The next line is the
  next in reading order, as above, so a word divided between the foot of one column
  and the head of the next is found; one divided between two pages is not, since a
  page is searched by itself.
- *A short word with its letters apart.* Extraction takes letters set apart for a word only
  from six letters on (five gaps alike), so a shorter one is single letters in the text:
  `w o r d`. A needle without a space is therefore also looked for in that form, where
  every letter stands by itself (nothing but a space or punctuation before the first and
  after the last) and every space between them was put in for a gap and is no space
  character of the file. The hit's text is what the page's text has, `w o r d`. Single
  letters that are words of their own in a row (`x y`) are found by `xy` that way, which
  does no harm.
- *Where a hit is.* For each line it lies on: the text position of its first glyph, which
  is what `glyphs` prints for that glyph, the way from there to where its last glyph's own
  advance ends (the character and word spacing after that glyph is not part of it), and
  the height of its type. That is a line along the baseline, at whatever angle the text
  runs, and down the column in vertical writing. It is not yet a box: how far a
  highlight should reach above and below the baseline is left to the work on highlights.
- *What cannot be searched.* Text whose font does not say what its characters are is
  U+FFFD in the page's text, and text in a font that is left out is not there at all;
  `find` counts both and says so after the hits. Invisible text and text hidden by a clip
  are found like any other, which is what a scanned page with its text laid under the
  picture needs.
- *Every page is read for every search.* Nothing of the text is kept between two
  searches beyond the parsed pages the viewer keeps anyway: the 3000 pages of the sample
  book take about 1.3 seconds, wherever in the book the word is, a third of it reading
  the pages, more than half putting their text together and the rest comparing. It was
  two and a half seconds, and the difference was no work on the text: each glyph of a
  page was an item with a string of its own in a list that grew as it was filled, a
  megabyte for a page of 3400 glyphs, which the allocator handed back to the system and
  fetched again for every page; and the content interpreter searched the built-in font
  for every glyph it placed. An item is now plain data in a list of the right size from
  the start, with its text left where the font keeps it (`Item` in `pdf/text`), and
  whether the built-in font has a character is read off a table
  (`font::builtinHasGlyph`).

**Lists of pages in a script** (`parsePageList` in `pdf/extract`). `text`, `save`,
`extract` and `highlight` take pages written as one number, a range or several of either with commas
(`12`, `10-14`, `1-3,7`): counted from 1, read in the order written, each page once. A
list that cannot be read, runs backwards, names a page the document does not have or
names one twice is refused before anything is done. What is decided here:

- *A list does not move the window.* The commands with a list say which pages they mean,
  so the current page and the scroll position are left alone, and what follows in the
  script still speaks of the page it spoke of before.
- *`text PAGES` and `save PAGES FILE` are the command once for each page.* They print
  and write exactly what going to each page and giving the command there would, and stop
  like that at a page that cannot be shown, with the pages before it done. A picture
  without a DPI has the size the window shows that page at, which under fit page is a
  scale of its own for each page (`Viewer::scaleOf`).
- *The pictures are named by the page.* `save 10-14 page.png` cannot write five pictures
  to one name, so the page's number is put before the ending of the name, after a
  hyphen: `page-10.png`. It has as many digits as the document's last page has, whatever
  pages are asked for, so that the files sort in the order of the pages and a page has
  the same name every time. Even one page asked for as a list is named that way. Since
  the names are made here, each is printed, where `save FILE` prints nothing.
- *Old scripts mean what they meant.* `save FILE DPI` has two words after it, and so has
  `save PAGES FILE`. The second word decides: a number there is the DPI, as it always
  was, and anything else is the file, with the first word then a list of pages.

**Pages into a file of their own** (`pdf/extract`, `extract` in script mode). `extract 10-14
part.pdf` writes pages 10 to 14 of the open document as a new PDF file; with `--no-window`
it is a command-line tool and no window opens. It is one of the two places where the
viewer writes PDF (the other adds highlights, below). The writer in `tools` is for tests and makes files out of nothing; this one
copies, and is part of `minipdf_core`. What is decided here:

- *Copied, not drawn again.* A page of the new file is the page object of the old one and
  every object that can be reached from it by references: its content, resources, fonts
  and their programs, pictures, annotations. An object is written from what the parser
  read of it, and a stream keeps the bytes the file stores, filters still on
  (`Document::storedData`). Nothing is unpacked, a page is neither read nor drawn, and a
  stream packed with a filter that minipdf cannot undo is copied like any other. So a
  page shows in the new file what it shows in the old one, in any viewer, including what
  minipdf does not draw yet.
- *Each object once, numbered as it is come upon.* Object 1 is the new catalog, 2 the one
  node of the new page tree, then the pages in the order asked for, then whatever they
  refer to, each given its number the first time a reference to it is written and written
  when its turn comes. An object that two pages use (a font) is in the file once.
- *What a page inherited is written into it.* The new tree is one node that gives its pages
  nothing. A page that lacks `/Resources`, `/MediaBox`, `/CropBox` or `/Rotate` gets them
  from what the document opened it with (`Document::Page`): the boxes and the turn as
  numbers, and the resources as one object for all the pages that inherited the same
  dictionary. In a sound file that is what the old tree gave the page. In a damaged one
  it is what the viewer shows, which is the point: following the pages' `/Parent` entries
  up the old tree was tried first, and in files with a damaged tree it found resources
  that the way down from the top does not lead to, so that the copy had text where the
  source shows none.
- *The other pages stay where they are.* A page can name other pages: a link has the page
  it leads to, an annotation the page it is on. A reference to a page that was not taken,
  to a node of the old page tree or to the old catalog is written as `null`; followed, a
  link to page 80 would bring page 80 along, its parent after it, and with that the whole
  document. The command counts these and says how many. A reference to a page that was
  taken leads to that page in the new file, so links among the pages taken still work.
- *The pages, and the title.* Only what the pages refer to is copied. What the catalog
  keeps about them is not: outlines, named destinations, page labels, the form its fields
  belong to, the structure tree, the metadata stream. The document information
  dictionary is, since the title and the author are as true of five pages as of the
  whole.
- *A plain open file.* The new file has a cross-reference table and a trailer, no object
  streams and no encryption, whatever the source has: objects that were packed are
  written out, and a locked file's strings and stream data are written as they are once
  the lock is off, which the document does on reading. The permissions are not looked at,
  as for `text`. The version in the header is the one the source states, in its header
  or, when later, in its catalog.
- *A failure is said, and then nothing is written.* A page whose object cannot be read
  would be an empty page in the copy, where the source says why there is none; the
  command fails instead, and the pages around it are not written either. The file is put
  together in memory and written in one go, so a failure leaves no half of a file, and
  one that cannot be written whole is removed. Three things are copied and counted, not
  refused, since the copy then has what the source has: a reference that leads to no
  object is `null` (which is what PDF says it means), a stream that the end of the
  source cuts off has what is left of it, and a stream whose `/Length` was wrong gets
  the length its data has. Damage inside a page's content is not seen at all, since the
  content is not read: it is copied, and the viewer says of the copy what it says of
  the source.
- *Not over the file that is open.* The open file is read from where it lies on the disk
  as objects are needed (see Memory-mapped files), so writing the new file over it would
  take away what is being copied. That is refused, by asking whether the two names are
  one file, not whether they are spelled alike.
- *Values are written anew.* The parser keeps values, not their spelling. Whole numbers
  are written as they are. Other numbers are written with a point, so that they stay
  what they were, with 14 significant digits and no exponent: the lexer reads the digits
  of a decimal with an error of a bit or two, and the shortest digits that give the
  number back would turn `0.000001234` into `0.0000012340000000000004`. A string that is
  printable ASCII is written in parentheses, any other in hexadecimal, so that no byte
  of it can be taken for an end of line; a name has `#` and two digits for every byte
  that could not stand in it.
- *Bounded by the source.* Every object is written once, and what an object nests is
  bounded by the parser's own limit. The new file is built as one string, so it takes its
  size in memory before it is written.

**Highlights added to a file** (`pdf/highlight`, `highlight` in script mode). `highlight 12
"some words" marked.pdf` marks the words on page 12 and writes the file with the marks in
it, for other viewers to show. What is decided here:

- *An annotation, as the format has it.* Each place is a `/Highlight` annotation of its
  page: `/QuadPoints` with four corners for each line it lies on, `/Rect` around them,
  the colour, the flag to print it, the page, and the date. This is what viewers list as
  a highlight and let their user change or remove. Each has an appearance stream
  (`/AP /N`), the picture a viewer is to draw: the quads filled with the colour, under a
  graphics state with the blend mode `Multiply`, so that white paper takes the colour and
  black letters stay black. Viewers that make their own picture of a highlight do the
  same from the quads; the ones that only draw what a file gives them, as Ghostscript
  does, need the stream. The quads of one highlight are one path filled once, each wound
  the same way, so that where two lines' quads overlap the colour is not laid on twice.
- *Added to the file, not written anew.* The new file is the old one byte for byte and
  after it an update, as PDF provides for changes: the new objects, a cross-reference
  section for them alone, and a trailer that names the old section as the one before
  (`/Prev`). Nothing the file has is read through, copied or lost on the way, including
  everything minipdf knows nothing of (bookmarks, forms, signatures, attached files),
  where writing the file out again as `extract` does would keep only the pages. It is
  also why the cost is a few hundred bytes for each highlight whatever the size of the
  file, and why cutting the new file off at the old length gives the old file back.
- *What the update holds.* For each highlight two objects, the annotation and its
  picture, with numbers after the last the file has. For each page that got one, the page
  object under its old number, as the parser read it (written by `pdf/write`, like the
  objects of `extract`), with `/Annots` as an array in the page: what the list had and
  the new references at its end. A list that was an object of its own is copied into
  the page and left behind, since nothing says that it is that page's alone. A page that
  was packed in an object stream comes out as an object of its own, which the newer
  entry for its number makes the one that counts.
- *The cross-reference section is of the file's kind.* A file that ends in a table gets
  a table and a trailer; one that ends in a cross-reference stream gets a stream (an
  object of its own with a row for each object of the update and for itself, not
  packed), since a file with cross-reference streams is not to be carried on with a
  table. Offsets count from the header, as the file's own do, so bytes in front
  of the header stay out of them (`Document::headerOffset`, `xrefOffset`,
  `xrefIsStream`).
- *A locked file stays locked.* Its `/Encrypt` and `/ID` go on into the new trailer, and
  the strings and streams of the update are encrypted with the keys of their objects
  (`Document::keyFor`; RC4 is its own inverse): the date, the picture, and the strings in
  the page's dictionary, which the document had decrypted on reading. The file says
  whether notes may be added to it (bit 6 of `/P`), and where it says no the command
  refuses. That is unlike `text` and `extract`, which do not look at the permissions:
  those read, and this changes the file its owner locked. Nothing is done to get round
  it; `extract` of all pages gives an open copy, as before.
- *Only onto cross-reference data that was read as written.* An update rests on the
  section it names. Where that had to be rebuilt by reading through the file, or
  corrected because objects were not where it said (`Document::xrefAsWritten`), another
  reader would start from the update, follow `/Prev` into the damage and repair the file
  its own way, with or without the highlights; so the command refuses and says that the
  file is damaged.
- *Where a highlight lies* (`highlightOf`). On each line of a hit the glyphs are taken
  one by one: from the text position to the end of the glyph's advance along the line,
  and across it from 0.22 of the type size under the baseline to 0.78 above, which
  together are the line where lines are set solid, so that neighbouring lines do not
  overlap. The quad is the smallest box around all of them along the direction of the
  line's first glyph, so it is straight where a hit has a raised figure in it (a quad
  from the first glyph's foot to the last one's would tilt), slanted with slanted text,
  and turned with turned text. In vertical writing it lies half an em to either side of
  the column's middle. The font's own ascent and descent are not asked for: minipdf
  does not keep them for the fonts it reads, and one rule for all keeps the highlights
  of a line with two fonts level. Coordinates are rounded to a
  thousandth of a point and used as rounded everywhere, so that the quads, the box and
  the picture agree to the digit.
- *The same place is marked once* (`hasHighlight`, `sameHighlight`). Before a place is
  marked, the page's annotations and the highlights of this run are looked through for
  one with the same corners; if there is one the place is listed as highlighted already
  and left. Giving the command twice therefore does not darken anything. Only an exact
  repeat is caught: a shorter or longer hit over the same words is another highlight.
- *A script's highlights go into the file together* (`Session::highlights`). The session
  keeps the highlights made since the file was opened, and each `highlight` writes the
  open file with all of them. The document in memory is never changed, so the other way
  would be for each command to write its own highlights only, and then `highlight 12 a
  out.pdf; highlight 14 b out.pdf` would leave `out.pdf` with the second one. Opening a
  file starts afresh.
- *The open file can be the file written.* Unlike `extract`, whose result is another
  document, the natural result here is the same document with a mark in it. The open
  file is mapped (see below), so it is not written into: the new file is written next
  to it as `FILE.part`, given the old file's permissions, and renamed over it, which
  swaps the name over whole or not at all and leaves the mapping on the old bytes. A
  `.part` file that is already there is not written over. When the file already has
  every highlight of the run (all were there, or an earlier command wrote them into
  it), it is left alone, and the command says so.
- *All or nothing.* The pages are all searched before anything is printed or written: a
  page that cannot be shown, text that is on none of the pages, or a file that cannot
  take an update ends the script with the reason, and no file is made. Text that is on
  some of the pages given and not on others is marked where it is.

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
  `tests/zlib_vectors.h`, made once through Python), against the project's own compressor
  (`base/deflate`, which the writer packs with and the viewer saves pictures with) in all
  block kinds, and, where zlib is installed, against zlib in both directions at test time. That
  is the only use of zlib: nothing in the viewer or the tools links it.
- `test_render` takes a PNG apart chunk by chunk, checks each checksum with a second
  implementation, and unpacks the data to the pixels: for a picture of six pixels by
  hand, for a rendered page (which must also be under a fiftieth of the size of its
  pixels), for noise (which must not grow), and for pictures of one pixel and of none.
  Where ImageMagick is installed, `ctest` has it read the PNG of each page of the sample
  file, which must be, pixel for pixel, the PPM of the same page.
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
  Python; LZW and RunLength as two small PDF files written by ImageMagick, which, with the
  one Ghostscript writes for the TrueType comparison and the five it writes for locked files,
  are the only PDF files in the tests that the project's writer did not make; and from the filters of
  Ghostscript's PostScript interpreter every filter, LZW with `/EarlyChange` 0 and 1 through all
  code widths and a table that fills, and every predictor (TIFF and each PNG row filter) for
  samples of 1, 2, 4, 8 and 16 bits in one, three and four colours.
- In the other direction, where Ghostscript is installed, `ctest` has it read the sample file
  packed each way and compares the text it finds with the text it finds in the plain file, so
  the writer's encoders are checked by a reader that is not minipdf. Like zlib, Ghostscript is
  used by the tests only.
- `test_truetype` reads fonts made two ways. Some are put together in the test from bytes
  written out by hand (a glyph, a glyph made of parts, a code map in each format, a `post`
  table), so that the reader is checked against the format itself; the rest come from
  `tools/ttfwriter`, among them the sample font in four layouts. It checks every way a glyph
  or a font can be damaged for the reason given, cuts a font at every length and changes its
  bytes at random 6000 times, and does the same to a PDF with fonts embedded. The rules for
  matching codes to glyphs are each tried on a font laid out for it.
- There are no font files on this machine, so every font the reader has seen was written by
  `ttfwriter`, and a misreading of the format shared by the two would go unnoticed. Ghostscript
  settles that, as it does for the filters. It has two TrueType readers, its own and FreeType,
  and `tests/truetype_with_ghostscript.py` has both read the sample font file and print every
  glyph's outline (`charpath`, `pathforall`), which is compared point by point with what
  `minipdf -e outlines` prints for the same font embedded in a PDF: all 101 glyphs against
  FreeType, and 97 against Ghostscript's own reader, which stops short of the other four
  (parts fitted by points, and offsets scaled with their part). Through FreeType, Ghostscript
  scales the glyphs of a font by a factor up to one percent off, so that comparison takes one
  common factor out first. The script then has Ghostscript write a PDF that uses the font: the
  program in that file has Ghostscript's tables around the glyph data and Ghostscript's choice
  of codes, and minipdf must find the right outline for each of its 122 characters.
- `test_glyphdraw` checks the drawing from a program against what the outlines enclose,
  worked out apart from the renderer. A font of squares gives pictures whose pixels can be
  counted by hand: where a glyph is on the page, its size, the greys of edges that fall inside
  a pixel, a hole, two contours that overlap, the line of outlined text with its pointed
  corners, text as a clip, glyphs kept and glyphs too large to keep. For the sample font, with
  its curves, rings and parts, each pixel's share of every glyph is found by trying many points
  in the pixel against the winding of the outline, at five sizes from 40 pixels to the em down
  to 5.6 (4 point type at 100 dots per inch), and the rasterizer must agree to 0.08 of a pixel
  everywhere and to 0.4% over the whole font, 0.6% at the two smallest sizes. `test_render`
  has bars a third and a twentieth of a pixel thick at 23 heights in a row of pixels, which
  must have the same ink at each, and sweeps several shapes as one: rectangles that meet
  across and down, triangles that share a slanted edge and a hundred strips 0.07 of a
  pixel high are covered whole between them, shapes wound in opposite directions do not
  cancel, each is inside by its own rule, and a shape added forty times is the shape
  once.
- `tests/truetype_drawing_with_ghostscript.py` compares pictures with Ghostscript's. Its
  text is fitted to the pixel grid, so for the comparison glyph by glyph it is made to fill
  each glyph's outline as a shape (`charpath fill`, with the fill counted by pixel middles):
  94 glyphs at 100 points then have the middle of their ink within 0.12 pixels of minipdf's,
  their ink within 1.0%, and the two pictures within 3.3% of the ink of each other, the rest
  being Ghostscript's coarser greys. The 16 lines of the sample page are compared as text in
  both at 300 dots per inch, within the wider limits that the fitting needs. The page of
  `mkpdf sizes`, 72 points down to 4, is compared line by line for where the ink starts and
  ends (within a pixel), how high its middle is and how much there is (within 1.3%): within
  a line Ghostscript sets small glyphs on whole pixels, so the pictures cannot be laid over
  each other. `compare_with_ghostscript.py` also finds all 1254 glyphs of that page where
  Ghostscript's text output has them.
- `test_shapes` covers filled paths the same two ways. As numbers: the path each operator
  builds, through the matrix in force; subpaths after `h` and `re`; which operators fill and by
  which rule, which are counted as not drawn, and what a damaged path leaves. As pixels: a rectangle whose edges
  fall inside pixels has exactly the greys of the parts it covers; bars a twentieth of a pixel
  wide and a wedge have the ink of their size wherever they fall; holes, overlaps and a line
  that crosses itself are filled by their winding, and by the even-odd rule the same paths
  have the holes that rule gives them (squares and circles two and three deep, the middle of
  the star with the area of its pentagon); seven paths of curves with loops, cusps and
  overlaps agree at three sizes and by both rules, pixel by pixel, with the winding of the
  path tried at 144 points in each pixel; text and shapes cover each other in order; a shape is clipped by text; and shapes
  a hundred million points across cover what they should. Shapes of one colour that meet
  inside a pixel: two bars side by side and one above the other, two triangles of a
  square and a line along the edge of a fill have no lighter pixel between them and are,
  pixel for pixel, the one path of both pieces; a shape painted twice, or three thousand
  times (which is past the bound on finding groups), is the shape painted once; shapes
  that share no pixel have the greys they had; a bar of another colour, text, and a
  shape under another clip keep their place in the paint order; and a page of squares
  that meet with lines across them, drawn in parts of 41 by 37 pixels as tiles are, is
  the page drawn whole.
- `test_lines` does the same for lines. As numbers: what `S`, `s`, `B` and `b` put in the
  display list, with the width, the matrix and the kind of corner of the moment, and what is
  counted when a file asks for dashes, other ends or another limit. As pixels: level, upright and slanted lines have the ink
  of their length times their width, down to a fifth of a pixel wide and wherever they fall;
  the width follows `cm`, also one that stretches or mirrors; an open path has its ends cut
  off and a closed one a corner there; a corner is pointed up to ten line widths and cut off
  beyond, tried just either side of that; a width of 0 is one pixel at every zoom; a line
  that crosses itself is no darker there; and lines from a hundred million points away, or
  that wide, cover what they should. Circles drawn through four matrices that turn, widen
  and slant the pen agree at three widths and two sizes, pixel by pixel, with the distance
  from the path in the content's units, tried at 64 points in each pixel. For the three
  kinds of corner: a right angle has the ink of its two sides and of a square, a quarter
  disc or half a square outside the bend, and differs nowhere else; a corner too sharp for
  a point is drawn the same pointed and cut off; a path that turns straight back has half a
  disc when round; and lines around a triangle and a five-sided shape, through the four
  matrices, agree pixel by pixel with what the sides of the shape say the line covers (the
  shape grown by half the line width with its sides kept straight, that with a slice off
  each corner, or everything within half the line width of it).
- `tests/shapes_with_ghostscript.py` has Ghostscript draw the pages of `mkpdf shapes`, `mkpdf
  evenodd`, `mkpdf lines` and `mkpdf joins` and compares the pictures shape by shape, at 100 and 172 dots
  per inch (sizes at which the pages are a whole number of pixels high; at others the two
  programs put the page half a pixel apart). Ghostscript draws at four times the size and
  scales down, which places its edges to a sixteenth of a pixel. On the first page the
  middle of each shape's ink is within 0.12 pixels of Ghostscript's, its ink within 0.4%, and
  the pictures within 0.5% of the ink of each other; on the second, where four paths are
  filled by each rule, within 0.01 pixels, 0.1% and 0.2%; and the lines of the third that are
  at least a pixel and a half wide within 0.17 pixels, 0.5% and 2.3% (a line's ink is all
  edge). Thinner lines are within 10%, which is the sixteenth of a pixel that Ghostscript
  places an edge to; that they have the ink of their width is what `test_lines` says. Lines
  of width 0 are left out: Ghostscript draws them as wide as one of the points it tries.
  The 24 lines of the fourth page, eight paths with each kind of corner, are within 0.04
  pixels, 0.4% and 0.6%; drawn with pointed corners throughout, 13 of the 16 that are round
  or cut off would be outside the limits.
  Ghostscript is told to count a pixel as inside by its middle, not to move lines onto whole
  pixels, and to convert CMYK by the plain formula. The CMYK disc of the first page and
  the CMYK line of the third are a dark blue with black in it, so that the rule for CMYK
  is compared as well: with the black multiplied in, those two groups have 5% and 3%
  less ink than Ghostscript's and are outside the limits (`test_content` has the rule
  as numbers, for text, fills and lines). For the row of fine detail the limits are
  wide (2 pixels, 12%, 25%), because a bar thinner than the sixteenth of a pixel that
  Ghostscript tries gets no ink from it, or too much; that such shapes are right is what the
  unit tests say. The three shapes of the first page with text across them or clipped by text
  are left out, since Ghostscript's letters are another font's.
- `test_images` covers images the same two ways. As numbers: the bytes that samples of 1
  to 16 bits become, in grey and in colour, with rows that end inside a byte; what
  `/Decode` makes of them; the same pixels from an image packed with each filter and
  predictor, alone and one inside another, in a file that is plain, compressed, packed
  and locked both ways; which colour spaces are taken for grey and for red, green and
  blue; and each kind of image that is not drawn, counted under its own name. As pixels:
  a picture of four colours is where its matrix puts it, upright, turned by quarters,
  mirrored and on a turned page, with nothing painted around it; a picture shown larger
  has its pixels with no grey between them, and one shown smaller the mean of what each
  pixel covers, also where three pixels go into two; a picture of one colour covers the
  pixels of its area whichever way it lies; a picture cut into strips is, shown larger,
  pixel for pixel the picture whole, and shown smaller lets none of the ground under it
  through; a black picture clipped by text is that text in black; and a page of
  pictures drawn in parts of 41 by 37 pixels is the page drawn whole. Data that stops
  early or is overwritten gives the rows before it and grey for the rest. Inline images
  are read with their short names, packed five ways, with `EI` among their bytes, with a
  colour space of the page's own, and without an end. The cache is held to its limit and
  its order, and 3000 files damaged at random must neither crash nor hang. The two files
  from ImageMagick in `test_filters`, one image each, are now drawn, and their pixels
  held to the samples they were made from.
- `tests/images_with_ghostscript.py` has Ghostscript draw the page of `mkpdf images` at
  100 and 172 dots per inch and compares the pictures image by image. The 20 that are
  shown at their size or larger are compared pixel by pixel, since both programs take the
  pixel of the image under the middle of each pixel: they differ by half a level of 255
  on average (1.4 for the one whose green `/Decode` turns round, which Ghostscript
  rounds another way), and three pixels in a thousand, those on the line between two
  pixels of an image, by more than a tenth. The one shown smaller is compared with
  Ghostscript's picture at four times the size, scaled down, which is the mean as well:
  within 3 levels on average, and half a level in the colour of the whole. The two with
  text across them or clipped by text are left out. The limits sit a little above those
  numbers: one pixel in a hundred and 1.6 levels on average for the 20, and 4.5 levels
  and one level of colour for the smaller one. A picture upside down, mirrored or a
  pixel out of place is far beyond them.
- `test_search` covers search: which glyph each character of the page's text came from
  (the file's own spaces, the ones put back in, a code that stands for two letters); the
  folding, letter by letter where the case table has its exceptions; and hits with their
  place and length worked out by hand from Helvetica's widths, for a word in one operator,
  across two, through `TJ` and `Tc`, in text turned a quarter turn, and over a line break.
  Lines drawn in pieces out of order are checked as text and as hits: letters backwards,
  halves swapped, words from right to left, a word set into a line afterwards, the same at
  an angle, text drawn twice, and what must stay as drawn (text over text, pieces too far
  apart, a raised figure, two columns). A word of four letters set apart is found, and
  single letters that are no word are not. A word divided at the end of a line is found
  by the word, by a part of it across the division and with words around it, with its
  place on both lines; a word written with a hyphen by either spelling, a range of
  figures only with its hyphen, three lines in one hit; and a hyphen within a line, a
  dash at the end of one and a line without a hyphen join nothing.
  `find` is run on files of several pages, on files with pages whose content is missing
  and on one with a font that has no map.
- `test_reading` covers the reading order. `tools/pdfwriter` sets a page of an article as a
  list of lines in the order they are read in (`setArticle`: a running head in two pieces,
  a title and an abstract across the page, sections in columns, a foot) and draws the
  lines in any of five orders (`inDrawOrder`: as read, line by line across the columns,
  from the bottom up, the last column first, shuffled); the text must be the same for all
  five. That is tried for two columns set flush and ragged, three columns, columns with
  nothing across them, a last column of three lines, one column, columns of words each
  placed by itself with no space characters, and columns of Chinese. The other half is
  what must stay as it is drawn: a numbered list with its numbers out in front, a table
  drawn by rows and one drawn by columns, two blocks that give no sign of being columns
  (the test fails when they are sorted by height), text up the margin. `find` is checked
  to follow a sentence from the foot of one column to the head of the next on pages drawn
  out of order, and to find a word divided between the two. A page of 24,000 pieces and one of 6,000 lines in no order must come out
  whole, and 300 pages of words put down by chance, at any place and angle and through
  matrices with numbers too large to work with, must neither crash nor hang nor gain a
  character (this is the test that showed the words lost to "drawn twice"). A page with a
  figure across both columns is read both columns above it, the figure, both columns
  below it in all five orders and when it is drawn down each column past the figure: set
  flush and ragged, in three columns, with a caption whose last line is short, with
  numbers in the picture, with two or three lines above or under the figure and with two
  figures; `find` follows a sentence from the foot of the left column above the figure
  to the head of the right one, and finds none from there to under the figure. `ctest`
  also reads `mkpdf columns`, whose first five pages are one page in the five orders and
  whose last two are the page with a figure, drawn across the columns and with each
  column whole.
- `test_crypt` checks MD5 against the test suite of its standard and against Python's digests
  around the ends of its blocks, RC4 against its known answers, and locked files two ways.
  Files the writer locks, in each revision and key length, plain, compressed and packed,
  with the encryption dictionary in the trailer or as an object of its own, must read like
  the open file; damaged, they must be repaired like open ones or say why not. That alone
  would prove little, since encrypting and decrypting are the same code. So five files that
  Ghostscript wrote are kept whole in `tests/crypt_vectors.h` (`tests/make_crypt_vectors.py`
  makes it again): one open, three locked in each form with an empty user password, which
  must give the title and the text of the open one, and one with a user password, which
  must be refused. And where Ghostscript is installed, `ctest` has it read the files that
  `mkpdf --lock` writes, with the owner password too, which checks `/O`, and has it lock the
  tour file itself for minipdf to read.
- `test_extract` takes pages out of a book whose pages differ in size, fonts, turn and
  crop box, and holds the copy to the source page by page: the boxes, the text, and the
  picture pixel for pixel. The copy must also be a sound file to the reader, read by its
  table with nothing to work around. That is tried for pages in and out of order, a copy
  of a copy, and a source written each way the writer can (compressed, packed, with the
  other filters, a nested page tree, locked in both forms), where the content must be,
  byte for byte, what the source stores once its lock is off. What a page inherits
  through two levels of tree, links to pages taken and not taken, every kind of value
  (numbers, names and strings that need escaping, a picture in a filter minipdf cannot
  undo), and each kind of damage with what it leaves in the copy have a test each. 4000
  randomly damaged files must give a sound copy of whichever of their pages can be
  copied, which reads as the page does in the damaged file; this is the test that showed
  what following `/Parent` does. As with the filters and the locks, a reader that is not
  minipdf settles that the writer is right: where Ghostscript is installed, `ctest` has
  it read pages taken from five sample files (the book, the book locked and packed, the
  tour with its turned and cropped pages, the pages with embedded TrueType and with
  composite fonts), without a complaint about anything it had to repair and with the
  text it finds on those pages of the source. Moving every offset of the table by one,
  or giving a stream a wrong length, fails those runs. The same file has the tests for
  `text` and `save` with a list of pages, which must print, and write byte for byte,
  what going to each page and asking for its text or its picture gives, also up to a
  page that cannot be shown; for `save` at a DPI and at the window's size under both
  ways of fitting, where the pages have a scale each. One run of `ctest` holds the
  pictures of pages 10 to 14 of the book to those of the five pages taken out of it.
- `test_highlight` checks where a highlight lies against the widths of the standard
  fonts (a word in a line, text running up the page, a hit over two lines, a raised
  figure in smaller type, vertical writing), and then the files: a book written each way
  the writer can (plain, compressed, packed, a nested page tree, locked in both forms,
  locked and packed) gets six highlights on three pages, and the result must start with
  the source byte for byte, read by its tables with nothing to work around and one more
  section than before, of the source's kind, show every page as it was, in text and in
  pixels, and have each highlight on its page as it was made: corners, box, page, date
  and a picture that fills one path for each line under `Multiply`. In a locked file the
  date and the picture must not be readable in the bytes. The annotations a page already
  has, in the page or in a list of its own, must still be there with their strings, also
  in a locked file; a file is added to twice; bytes in front of the header and a last
  line without an end are allowed for; and what cannot be added to is refused with its
  reason. 3000 randomly damaged files must be refused or give a file that reads as it
  did, with the highlights. The script test covers what is printed, two commands writing
  one file, writing over the open file, a repeat, and every way of failing. Since
  minipdf does not draw what it writes here, Ghostscript settles whether the highlights
  show (`tests/highlight_with_ghostscript.py`): for seven sample files (the book plain,
  packed, and locked both ways, the tour's turned and cropped page and its page of text
  operators, the page of embedded fonts) it must read the result without a complaint,
  find the same text, and draw the page so that every pixel inside a highlight is the
  old pixel with the colour multiplied into it, every pixel outside is the old pixel,
  and each highlight has ink of the text under it. Offsets moved by one, a picture left
  unencrypted in a locked file, a missing `/Prev` and a blend mode other than `Multiply`
  each fail these tests.
- `cmake -S . -B build/asan -G Ninja -DMINIPDF_SANITIZE=ON` builds everything with
  AddressSanitizer and UndefinedBehaviorSanitizer; the tests should pass there too.
- `test_viewer` checks the column as numbers and as pixels: where each page, edge and gap
  is in the frame; that scrolling moves the picture by exactly as many rows and stops at
  both ends; which page is the current one; what the line steps and the windowfuls move by,
  and that a window a page fills moves by whole pages; that the place is kept when the
  window changes size or the zoom changes, as the row the window is then at and as a line
  of text that is still whole in its top rows at five sizes; that a window dragged
  narrower a pixel at a time, at page 200 of 400, is where one change of size puts it,
  and dragged back, or back and forth by a corner, is at the row and the pixels it
  started from; and that what is around the window is prepared
  when idle. For fit width: that all pages have the scale of the widest; that a page four
  windows high comes by row for row, a windowful at a time, each row equal to that of the
  page drawn whole, across the place where two tiles meet; and that of two pages 18,259
  rows high, scrolled through by lines, windowfuls and jumps, never more is kept than the
  limit, with the text at the foot of the first still where the file puts it. For the
  stepped zoom: the scale of each step; where the window is afterwards, as numbers; that
  a line of text whose foot is in the middle of the window is still there, and as much
  larger or smaller as it should be, after each of six moves in and out; that steps in
  and out lead back to the same pixels, also from the top of the document where the
  middle cannot be kept; that scrolling sideways moves the picture by exactly as many
  columns and stops at both edges; that a page of large type zoomed in to 3337 by 4318
  pixels is, wherever four tiles meet in the window, the page drawn whole to within one
  level of 255; that no more is kept than the limit, eight and twelve steps in; and that
  zooming stops at its limits. One
  test opens the real window on SDL's `dummy` video driver, which needs no display, puts
  wheel and key events in SDL's queue and compares what the window then holds.
- The window is also tried under `xvfb-run` with the script mode, and with real key presses
  (Ctrl with plus, equals and minus among them) and turns of the mouse wheel, with and
  without Shift, from `xdotool`.

## Where planned work fits

- **The rest of shapes**: `render/stroke` has the three kinds of corner and lacks round and
  square ends, a limit for pointed corners that the file sets (it takes one already), and
  dashes, which cut a path into pieces before it is made into a line; the settings are
  already read. A clipping path is a mask
  like the one text makes, built from a path.
- **The rest of images**: a decoder for JPEG, JPEG 2000 or fax data is one more filter
  for `undoFilters`, and the other colour spaces one more way to make an `ImagePixels`
  from samples; neither changes the display list or the drawing. A mask needs a value
  for each pixel of how much of it is painted, which `paintImage` can take as it takes
  the clip.
- **Font programs**: TrueType programs are drawn from. CFF and Type 1 programs will give the
  same `Outline`, with the cubic curves that paths already use, and a number like
  `TrueType::id` for the cache key; nothing else in the renderer changes.
- **Search and selection**: `pageText` ties every character of a page's text to its glyph
  in the display list, and `findText` gives the hits of one page with a line along the
  baseline for each. Search in the window needs the hits kept for the pages in view,
  drawn over the tiles as highlights (a box around each line of a hit), and a place to
  type; selection is the same map read the other way, from a point on the page to a
  character.
- **More zoom**: `Viewer::pageSize` gives a page its scale: fitted to the width, fitted to
  the page, or stepped. Actual size, a scale typed in, and zooming about the mouse (Ctrl
  and the wheel) are other ways to set the stepped scale; `zoomBy` already keeps a point
  of the document at a place in the window (`spotAt`, `putSpotAt`), and takes the middle
  only because the keyboard has no better one.
- **Background drawing**: display lists are immutable once built, so pages can be drawn on worker
  threads. The glyph cache then needs a lock or one cache per thread.

`FEATURES.md` lists what works and what is planned.
