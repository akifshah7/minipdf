# Changelog

What changed, newest first. `FEATURES.md` has the full list of what works, what is known to be
wrong, and what is planned.

## 1.0.0 - 2026-12-10

The first release, and the first working state. As of 2026-12-09 the viewer opens PDF
files, plain, compressed or damaged, shows their text, their filled shapes and their lines, and scrolls through their
pages. Text in a
TrueType font that the file embeds is drawn from that font's own outlines, anti-aliased; all
other text is in a built-in font. The shapes are the newest of it, all from 2026-12-09:
filled paths by both fill rules, lines along paths at any width, and the three kinds of
corner that `j` sets. Below they are the entries Shapes, Lines and Line joins under
**Viewer**, the pages of `mkpdf` for them under **Test tools**, the four entries under
Changed that follow the ones on the window, and what they leave out under Known problems.
Newer still, of the same day, is the window itself: it scrolls continuously through the
document where it showed one page at a time, it fits the pages to its width, at one
scale for the whole document, where it fitted each page whole, and it zooms in and out in
steps about the middle of the window (the first three entries under **Viewer**, the first
nine under Changed, and the entries on zoom and on what is kept in memory under Known
problems). What that left to do is in the plan in `FEATURES.md`: zoom by Ctrl and the
wheel, a zoom indicator, fitting again after stepping, and a bound on the fonts kept.
Search has a beginning, of 2026-12-10: `find` in a script prints every place in the
document that has a word (the entry on `find` under **Viewer**, the one on `pageText`
under Changed, and the one on search under Known problems); the window has no search yet.
With it came the order text is read in: text in columns comes out column by column, and
a page from the top down, whatever order the file draws its lines in (the entry on
reading order under **Viewer**, `mkpdf columns` under **Test tools**, the entry on `text`
under Changed, and two under Known problems).
Also of 2026-12-10 is what the search needed from the text: a line that the file
draws letter by letter or in pieces out of order is found as it stands on the page (in
the entry on text extraction under **Viewer**), and where a figure lies across the
columns halfway down a page, both columns above it are read before the figure and both
columns under it after, however the file draws them (the entry on a figure across the
columns, after the one on reading order). Two things found on the way are not done and
have an entry each under Known problems and a line in the plan: a wide figure with no
line across the columns is not seen, and a line that sticks out into a narrow gutter
cuts the columns in two.
A session of 2026-12-09 by this machine's clock went through files as they
arrive damaged or odd, one kind at a time, each tried on the sample book of 20 pages and
compared with the sound book page by page, in a script and in the window. Six kinds
already read as they should and were left alone: the book cut in half (its first ten
pages), every stream length wrong, a page tree that loops, line ends changed by a
transfer in text mode, an update whose `startxref` points nowhere, and a page box with
its corners the other way round. Four things were wrong on the way and are put right:
the header behind more than 1024 bytes of something else, the word `endstream` in a
page's text where the stream length is wrong, the catalog named among the pages or as
its own page tree, and an update that is cut off, which now goes back to the copy before
(the entries under Changed from the one on the `%PDF` header to the one on object
streams). One thing is new: locked files with RC4 and an empty user password open (the
last entry under **Reading files**, `mkpdf --lock` under **Test tools**, the entry on
encrypted files under Changed).
What was found and left as it is has an entry each under Known problems, from the one on
a file that is cut off to the one on stream lengths, and the two that can be put right
have a line in the plan in `FEATURES.md`.

The latest session, of 2026-12-09 and 2026-12-10, put right four things that were
wrong in use, each of them made to happen first and then mended, with a test that
fails without the change:
- A window that is dragged to another size keeps its place, where the line at its top
  used to drift out of it (the entry on a resized window under Changed, and the
  sentence on one in the entry on zoom under Known problems).
- `find` finds a word that the page divides with a hyphen at the end of a line, which it
  used to pass over (in the entry on `find` under **Viewer**, and in the one on search
  under Known problems).
- CMYK colours with black in them are as dark as PDF's rule makes them, where they came
  out pale (the entry on CMYK under Changed, and the one under Known problems).
- Two bars of one colour that touch no longer have a pale line between them (the last
  entry under Changed; what is left of such seams is in the entry on lines under Known
  problems).

What was found on the way and left as it is has a line each in the plan in
`FEATURES.md`: the current page is not worked out again after a resize, a word divided
between two pages is not found, CMYK does not go through a colour profile, shapes of
two colours that meet still show a seam, and each tile of a page with many shapes makes
all its lines into their pieces again. There are eight more unit tests, 301 in all.

The entry for 2026-12-10, the newest: four things for working on a file from the command
line, with `--no-window` and so with no window opening.
- Pages can be taken out of a file into a PDF file of their own, as in `minipdf
  --no-window manual.pdf -e "extract 10-14 part.pdf"` (the entry on `extract` under
  **Viewer**, the one on `test_extract` under **Test tools**, the one on `storedData`
  under Changed, and the one on pages taken out of a file under Known problems).
- `text` and `save` take a list of pages (`text 10-14`, `save 10-14 page.png 100`), so
  that the text of several pages, or a picture of each, needs one command (the two
  entries after the one on `extract`).
- The PNG files that `save` and `screenshot` write are compressed, where they held the
  pixels unpacked: a page of text at 100 dots per inch is 180 KB where it was 2.8 MB
  (the first entry under Changed, and the one on PNG files under Known problems).
- A phrase can be highlighted and the highlight saved into the PDF, as in `minipdf
  --no-window manual.pdf -e 'highlight 12 "torque wrench" marked.pdf'`, where other
  viewers show it (the entry on `highlight` under **Viewer**, the one on
  `test_highlight` under **Test tools**, the one on `pdf/write` under Changed, and the
  one on highlights under Known problems). The file is added to, not written anew, so it
  keeps everything it has.

What was found on the way and left as it is is in `FEATURES.md`, each with an entry
under its limits, a line in its plan, or both: minipdf does not draw annotations and so does not show the highlights it
writes, which have been seen in Ghostscript's drawing of the pages only, there being no
viewer with a window on this machine; a highlight has one colour, goes by the size of
the type for its height, marks every place the pages have the text and cannot be taken
off again; a file whose cross-reference data had to be repaired, or that is locked
against notes, cannot be highlighted; what a document keeps about its pages elsewhere
(bookmarks, labels, forms) does not go along with pages taken out of it; a script has
double quotes only; and a large PNG is compressed whole in memory. There are 21 more
unit tests, 322 in all, and thirteen more end-to-end runs, 160 in all; every one of
them passed at the end of the day, and the unit tests under the sanitizer build as well.

The last session of 2026-12-10 began by measuring, on the book of 1000 pages that
`mkpdf book 1000` writes. Its first page is in the window about 130 ms after the program
starts, under `xvfb-run`; a file of one page takes 120, so nearly all of that is the
window coming up, and nothing was changed for it (the times are in `README.md` under
speed, and the window's own share has a line in the plan in `FEATURES.md`).

Then `find` was timed on that book, for a word on page 997
only: 0.8 seconds, the same wherever the word is, since every page is read. Over half of
that was not work on the text, and is gone: it now takes 0.45 seconds (the entry on
`find` at the end of Changed, and the entry on search under Known problems). What is
left is one thread reading every page for every search, which has a line in the plan in
`FEATURES.md`. There is one more unit test, 323 in all.

The window was then paged down through all 1000 pages with the memory of the process
watched: it levels off after the first hundred pages, at about 163 MB, and grows by
less than a megabyte over the rest, so no further limit was put on it.

Last on 2026-12-10 it was called 1.0.0, which is what `--version` and the top of
`--help` now say, and the help and `README.md` were gone through against what the program
does (the last two entries under Changed). Nothing else in what the program does
changed for it. There are two more end-to-end runs, 162 in all.

After that, still on 2026-12-10 and before anything was released, images: pictures in
grey and in red, green and blue are drawn (the entry Images under **Viewer**, `mkpdf
images` under **Test tools**, the entries on `dump`, on stream data and on the help under
Changed, and the entries on images under Known problems). A 1.0 that showed no picture
of a manual was not much use for manuals. What it leaves out is most of what real files
have, and is said in `FEATURES.md` first among the limits: JPEG pictures, which
photographs are, pictures with a palette, and masks. There are 15 more unit tests, 338
in all, and six more end-to-end runs, 168 in all.

At the end of that session everything was run once more: the 338 unit tests and all 169
runs under `ctest`, of which the unit tests are one, passed, the comparisons with
Ghostscript among them. Under the sanitizer build the tests of images, content, filters,
drawing, the viewer, documents and locked files passed, and the page of `mkpdf images`
was read and drawn, plain and locked, with nothing reported. Three things found on the
way are left as they are, with a line each in the plan in `FEATURES.md` and the last two
in the entry on the tests under Known problems: most of the time to the first page is
the window coming up; the whole of the unit tests was stopped under the sanitizer build
after ten minutes without an end; and a window opened under that build ends with a leak
reported inside a system library, and so with status 1. No picture of a real manual has
been drawn yet.

This is the first release, and the only PDF files from elsewhere it has been tried on
here are two small ones from ImageMagick and a few pages from Ghostscript, some of them
locked. Locked datasheets from elsewhere are reported to open with it; they are not on
this machine.

### Added

**Viewer**
- A window (SDL2) that scrolls continuously through the whole document: the pages lie one
  under the other with a small gap, none wider than the window, and the mouse wheel and the
  Down and Up keys move the window over them a few lines at a time, PageDown, Space,
  PageUp and Backspace a windowful. Next, previous, first and last page by keyboard. The
  title names the page most in view. The pages are refitted on resize, with the place in
  the document kept; what is just below and above the window is prepared while idle.
- Two zooms. Fit width, which is how a file opens and what the W key and `zoom width` go
  back to: one scale for all pages, at which the widest page of the document fills the
  window across, so that in a wide window the pages are larger than the window and are
  scrolled down through. Fit page (the F key, `zoom page`): each page as large as fits in
  the window whole. Changing the zoom keeps the place in the document.
- Zoom in steps: Ctrl with plus (or =, or the keypad's plus) makes every page a fifth
  larger and Ctrl with minus a fifth smaller, from a tenth of a pixel to the point up to
  64; `zoom in` and `zoom out` in a script, and `key` takes `Ctrl+` and `Shift+` before
  a key's name (`key Ctrl+Plus`). What is in the middle of the window stays there, and
  steps in and the same number out lead back to the very picture they started from.
  Ctrl+0 goes back to the fitted width, as W does. Where zooming in makes the pages wider
  than the window, the window scrolls sideways: by a wheel turned sideways or a touchpad,
  by the wheel with Shift held, by H and L, and by Left and Right. A page is drawn and
  kept in tiles of 1024 pixels each way, only those in the window and just above and
  below it, so a page many windows high or wide costs no more memory than a small one.
- Text drawn at the positions, sizes, angles and colours the file gives, in a built-in font
  with regular, bold, slanted and fixed-pitch forms. All text operators, simple fonts with
  `/Widths` and `/Encoding`.
- The eight text render modes: filled, outlined (stroke colour from `G RG K SC SCN`, line width
  from `w`), both, invisible, and each with the glyphs as a clipping shape for the text after.
- The 14 standard fonts by name alone: the widths of every glyph of each, the encodings
  (Standard, WinAnsi, MacRoman, MacExpert, Symbol's and ZapfDingbats' own) and the glyph list
  come from Ghostscript's fonts and resources through `scripts/make_font_tables.py`.
- `/Differences` by any name of the Adobe Glyph List, and `/ToUnicode` maps of simple fonts,
  which give the text (a ligature as its letters) and, where glyph names say nothing, the shape.
- Composite fonts, which most files written now use for their text: Type0 fonts with
  `/Identity-H`, two bytes to a code, widths from `/DW` and `/W`, and the text from `/ToUnicode`
  maps with codes of any length (`bfchar`, `bfrange`, arrays, ligatures as their letters,
  characters beyond U+FFFF). The glyphs are drawn in the built-in font from what the map says
  they are.
- CMaps in the file: codes of one to four bytes mixed in one string, CIDs by range and one by
  one, and CMaps that build on another one (`usecmap`). Bytes that are no code, and codes
  without a CID, are passed over by the standard's rule, so that the text after them stays in
  step, and a warning counts them. A damaged CMap is used as far as it reads.
- Vertical writing: `/Identity-V` and CMaps with `/WMode 1`, with `/DW2` and `/W2`. The text
  runs down the page and is extracted column by column; `dump` marks such runs `(top to
  bottom)` and `glyphs` marks their glyphs `down`.
- A composite font that cannot say what its characters are (no `/ToUnicode` map, or one that is
  damaged, cut short or lacks codes the page uses) is placed and drawn as boxes, with a warning
  in `dump` and a strip under the page in the window that names the font and the reason. A
  damaged `/ToUnicode` map of a simple font and a damaged `/W` array are reported as well.
- The built-in font has 510 characters: the WinAnsi, MacRoman and Standard repertoires with
  their accented letters, the accented letters of central and eastern Europe, Greek, and the
  commoner signs of the Symbol font.
- Text extraction with spaces and line breaks put back. Letter-spaced text comes out as words,
  whether spaced with `Tc` or by moving each letter. A line that the file draws in pieces
  out of order (its letters or words from right to left, a word set into it afterwards)
  reads in the order it stands in, and text drawn twice a hair apart, as for bold, is read
  once.
- Reading order: the text of a page comes out in the order it is read in, also where the
  file draws it in another. Text in two or more columns is read column by column, whether
  the file draws it that way, line by line across the columns, the right column first or
  in no order at all; a title, an abstract and a page number that lie across the columns
  keep their places, and a running head is read before the columns. One column is read
  from the top down, also where it is drawn from the bottom up or with its foot first.
  Columns are known by the band of white between them and by the full lines of running
  text, set flush or ragged, also in Chinese, Japanese and Korean. A table, a chart, and
  a list with its numbers out in front are left in the order they are drawn in. `text`
  and `find` both go by this order, so several words are found from the foot of one
  column to the head of the next.
- A figure across the columns. Where a figure as wide as the page stands halfway down
  it, both columns above it are read first, then the labels in it and its caption, then
  both columns under it, in whatever order the file draws them, also when it draws each
  column whole past the figure. The short last line of a caption is read with the
  caption and not as the first line of the column under it, two or three lines of the
  columns above or under the figure are read as columns, and the numbers and names in
  the picture are read with the figure, not as the last lines of the columns.
- Script mode (`-e "..."`, `--script FILE`, `--no-window`): `open`, paging, `scroll`, `zoom`,
  `key`, `resize`, `save` (PNG or PPM), `screenshot`, `info`, `dump`, `text`, `glyphs`,
  `timing`.
- `font NAME` prints what was read from the program a font of the page embeds, and `outlines
  NAME [N]` the outlines of its glyphs.
- `find WORD` in a script looks through the whole document and prints every place whose
  text has the word, whichever case its letters are in (Latin, Greek and Cyrillic): the
  page, where on it the hit starts, how long it is along its line, the size of its type
  and its text, and then how many hits there are. The word is found inside longer words as
  well; several words in quotes are found also across a line break. A word is found
  however its line is drawn: letter by letter, in pieces out of order, or, for a short
  word, with its letters set apart (`w o r d`). A word that the page divides with a
  hyphen at the end of a line (`compres-`, `sion`) is found by the word, with the hit on
  both lines, and a word written with a hyphen where the line ends at the hyphen. It says
  how many
  characters it could not search because their font does not say what they are. Where a
  page cannot be shown, the hits of the other pages are printed and the script ends with
  the reason and exit status 1.
- `extract PAGES FILE` in a script writes some of the pages as a PDF file of their own:
  one page, a range or a list of them (`12`, `10-14`, `1-3,7`), in the order given. With
  `--no-window` it takes pages out of a file from the command line. Each page is copied
  as the file has it, with every object it uses, each once and its streams still packed,
  and with what it inherited from the page tree written into it, so it shows in the new
  file what it shows in the old one. Nothing of the other pages comes along: a reference
  to one of them is left empty. The new file is a plain open file with a cross-reference
  table, also where the old one is packed, locked or was found by reading through it,
  and keeps the title and author. The command prints the file, the pages, and how many
  objects and bytes it wrote, and under that what it left empty. It does not write over
  the file that is open, and where a page's object cannot be read it writes nothing and
  ends the script with the reason and exit status 1.
- `highlight PAGES TEXT FILE` in a script marks text with a highlighter and saves that
  into the PDF: every place where the pages given have the text, found as `find` finds
  it, becomes a highlight annotation with the picture a viewer draws for it, so that
  other viewers show and list it. FILE is the open file byte for byte with the
  highlights added after its end as an update with a cross-reference section of the
  file's kind, so nothing else in the file changes and a locked file stays locked; FILE
  may be the open file itself. A place that is highlighted already is left, and several
  commands of a script that write one file leave it with all their highlights. It prints
  the places as `find` does and then the file, how many highlights on which page, and
  the bytes written and added; it fails, writing nothing, when the text is not on the
  pages, a page cannot be shown, or the file is damaged or locked against notes.
- `text PAGES` prints the text of one page, a range or a list of them (`text 12`, `text
  10-14`, `text 1-3,7`), one after the other in the order given, where `text` alone prints
  the current page. The current page is not moved by it. It prints what `text` on each
  of the pages in turn prints, and like that stops at a page that cannot be shown, with
  the pages before it printed.
- `save PAGES FILE [DPI]` saves a picture for each page of a range or a list, one file a
  page: `save 10-14 page.png 100` writes `page-10.png` to `page-14.png`. The number goes
  before the ending of the name and has as many digits as the document's last page
  (`page-010.png` in a document of 400 pages), and each name is printed with the page
  and the size of the picture. Each picture is the one that going to the page and saving
  it gives, at the DPI or at the size the window shows that page; the current page is
  not moved, and it stops at a page that cannot be shown, with the pictures before it
  written. `save FILE [DPI]` is what it was.

- Shapes: paths built with `m l c v y h re` and filled with `f` or `F` by the non-zero winding
  rule or with `f*` by the even-odd rule, in the fill colour, anti-aliased like the text and
  in paint order with it. Holes, overlaps and lines that cross themselves are filled as the
  rule says; a shape is clipped by text used as a clip. `dump` has a line `shapes` with
  their number and lists each with its box, colour and path, and `(even-odd)` where that is
  its rule.
- Lines: `S` draws a line along the path and `s` closes it first, in the stroke colour and at
  the width `w` sets, to the fraction of a pixel (a width of 0 is one pixel). The pen is
  round in the units `cm` has set. Ends are cut off square, which is PDF's default. `B`,
  `b`, `B*` and `b*` draw the line over their fill. `dump` lists each line with its width
  on the page; lines for which the file asks for dashes, other ends or another limit for
  pointed corners are drawn plain and counted under `not drawn`.
- Images: pictures in grey and in red, green and blue are drawn, where a page with a
  picture used to show the room for it. Image XObjects in `DeviceGray` and `DeviceRGB`
  (and in `CalGray`, `CalRGB` and `ICCBased` of one or three components, without their
  profiles), with 1 to 16 bits to a sample and a `/Decode` array, packed with any of the
  filters that are read, also in a locked file; and inline images. A picture lies where
  its matrix puts it, at any size and angle, in paint order with text and shapes, and is
  clipped by text. Shown smaller than it is, each pixel is the mean of the image's pixels
  under it; shown larger, the pixels stay sharp; cut into strips, it shows no line
  between them. Nothing of a picture is unpacked until it is drawn, and the viewer keeps
  64 MB of the pixels drawn last, so memory stays flat through a file of large pictures.
  Damaged data gives the rows before the damage and grey for the rest. `dump` has a line
  `images` and lists each with its place, size, colour space, bits and filters, and
  counts the images that are not drawn by what they are.
- Line joins: `j` sets the corners of a line to pointed up to ten line widths and cut off
  beyond (0, a miter join, the default), round (1) or cut off straight across (2, a bevel
  join). `dump` says of a line when its corners are round or cut off.

**Reading files**
- A hand-written lexer and parser; objects loaded on demand from a memory-mapped file;
  cross-reference tables with `/Prev` sections; page trees of any depth with inherited
  `/Resources`, `/MediaBox`, `/CropBox`, `/Rotate`; `/UserUnit`.
- Compressed files: Flate streams with PNG and TIFF predictors, cross-reference streams and
  object streams. The inflate code is written here; one stream may unpack to at most 256 MB.
- The other stream filters: LZW (with `/EarlyChange`), ASCII85, ASCIIHex and RunLength, by
  their full or short names, alone or several in a list, with PNG and TIFF predictors after
  Flate and LZW. The TIFF predictor now also reads samples of 1, 2 and 4 bits.
- Locked files with an empty user password open like any other, with no password asked
  for: RC4 encryption by the standard security handler, revision 2 with a 40-bit key and
  revision 3 with 40 to 128 bits. MD5 and RC4 are written here (`base/md5`, `base/rc4`,
  `pdf/crypt`). `info` has a line `encrypted` that says how the file is locked. A locked
  file that is damaged is repaired like an open one where its trailer can still be found.

**Fonts in the file**
- Embedded TrueType font programs are read (`/FontFile2`, and `/FontFile3` of the kind OpenType
  with TrueType outlines): the tables `head`, `maxp`, `loca`, `glyf`, `hhea`, `hmtx`, `cmap`
  and `post`.
- Text in an embedded TrueType font is drawn from the program's outlines, anti-aliased, at any
  size and angle and in every render mode: filled by the winding of the contours, outlined
  with a line along the outline, and as a clipping shape. Curves are cut into straight pieces
  to within a twentieth of a pixel. The glyphs go through the glyph cache like the built-in
  font's. A glyph the program cannot give is drawn by the built-in font and counted by
  `dump`; a composite font with a program is drawn whether or not it has a `/ToUnicode` map.
- Glyph outlines, read from the program when asked for: contours of straight pieces and
  quadratic curves in the units of the font, from simple glyphs and from glyphs made of other
  glyphs (moved, scaled, sheared, fitted point to point, parts of parts).
- Which glyph of the program each code draws, by PDF's rules for simple fonts (glyph names
  through a Unicode or Macintosh code map or the program's glyph names; the code itself
  through a symbol or Macintosh code map) and for composite ones (the CID, or `/CIDToGIDMap`).
- A damaged program is read as far as its tables go and says what is wrong; a glyph whose data
  cannot be read is refused by itself, with the reason.

**Damaged files**
- The cross-reference data is rebuilt by reading through the file, inside object streams too,
  when it is missing, unreadable or does not lead to the pages. Offsets that are off are
  corrected when an object is not where the table says.
- Files cut off before the end show the pages that are left. A page whose object is missing
  keeps its place. Damaged compressed content is shown as far as it unpacks, and the page is
  marked.
- Data packed with any of the filters that is cut short, or has bytes in it that cannot be, is
  used up to that point, and the page says which filter stopped, how many bytes in and why. A
  stream that stops without its end marker counts as cut short.
- A file that cannot be opened and a page that cannot be shown say why in the window. In script
  mode the reason goes to standard error and the exit status is 1.

**Test tools**
- `tools/pdfwriter`, a PDF writer for tests, with its own Flate compressor; `mkpdf` writes the
  sample files `hello`, `tour` and `book N`, plain, with `--flate` or with `--packed`, and
  eight kinds of damaged file (`broken KIND`).
- `mkpdf --filters LIST` packs the pages' content with any list of filters (`hex`, `a85`, `rl`,
  `lzw`, `flate`, with `:png`, `:tiff` and `lzw:late`), and `broken shortdata`, `baddata` and
  `nodata` damage such content. The encoders are in `tools/encoders`.
- `mkpdf --lock 40` and `--lock 128` lock any sample file with RC4 and an empty user
  password, and `--password WORD` gives it a user password; `pdfwriter` does the locking
  (`Layout::lock`). `tests/crypt_vectors.h` holds five small files that Ghostscript wrote,
  four of them locked (`tests/make_crypt_vectors.py`). Where Ghostscript is installed, seven
  of the end-to-end runs have it read what `mkpdf` locked and lock the tour file for
  minipdf to read.
- `mkpdf text` writes a page of everything text can do and `mkpdf glyphs` a chart of the
  built-in font; `pdfwriter` takes fonts of the caller's own making, with encodings, widths and
  ToUnicode maps.
- `mkpdf composite` writes a page set in composite fonts, and `broken nomap` and `broken
  badmap` the same page with the maps gone or one of them damaged; `pdfwriter` writes composite
  fonts.
- `mkpdf cmaps` writes a page of those CMaps and of vertical writing, `broken badcode` the same
  page with stray bytes in its strings, and `broken badcmap` with a damaged CMap.
- `tools/ttfwriter` writes TrueType fonts for tests from glyphs given point by point, in every
  layout the reader has to know, and `tools/samplefont` is the font the samples embed.
  `pdfwriter` embeds font programs. `mkpdf truetype` writes a page set in six embedded
  TrueType fonts, `mkpdf font` the font itself as a file, and `broken badfont` the page with
  damaged glyph data.
- `tests/truetype_with_ghostscript.py` compares every outline of the sample font with what
  Ghostscript's own TrueType reader and FreeType inside Ghostscript make of the same file, and
  reads a PDF that Ghostscript writes with the font in it.
- `mkpdf sizes` writes a page in one embedded font at mixed sizes: headings from 72 points
  down, body text with raised footnote marks, and footnotes down to 4 points.
- `tests/truetype_drawing_with_ghostscript.py` compares the drawing with Ghostscript's: every
  glyph of the sample font filled as a shape, and the lines of the sample page and of the page
  of sizes as text. `tests/test_glyphdraw.cpp` checks the drawing against what the outlines
  enclose, from 40 pixels to the em down to 5.6.
- `mkpdf shapes` writes a page of filled paths: lines, rectangles, curves, holes and overlaps,
  colours, paint order with text, shapes through `cm` and clipped by text, and fine detail.
  `mkpdf evenodd` writes a small page of the two fill rules: a star and rings of circles,
  each filled with `f` and with `f*`. `mkpdf lines` writes a page of lines: widths from 0 to
  8 points, open and closed paths, sharp corners, outlines over fills, curves, lines
  through `cm` and lines thinner than a pixel. `mkpdf joins` writes a small page of the
  three kinds of corner, the same eight paths drawn with each.
  `tests/shapes_with_ghostscript.py` compares the shapes and lines of the four with
  Ghostscript's pictures (for shapes the middle of the ink within 0.12 pixels and the ink
  within 0.4%, for lines within 0.17 pixels and 0.5%, for the corners within 0.04 pixels
  and 0.4%), and `tests/test_shapes.cpp` and
  `tests/test_lines.cpp` check the paths and the drawing against areas worked out by hand
  and, for lines, against how far a pen of their width reaches and what each kind of
  corner covers.
- `mkpdf images` writes a page of pictures in grey and in colour: 1 to 16 bits to a
  sample, at their size, smaller, larger and turned, packed with each filter, cut into
  strips, written into the content, clipped by text and turned round by `/Decode`.
  `pdfwriter` writes image XObjects (`Picture`, `Writer::addImage`, `Page::image`,
  `packSamples`). `tests/images_with_ghostscript.py` compares the page with Ghostscript's
  picture of it at 100 and 172 dots per inch, image by image: pixel by pixel where an
  image is shown at its size or larger (half a level of 255 apart on average, three
  pixels in a thousand by more than a tenth), and by its mean where it is shown smaller.
  `tests/test_images.cpp` has the samples as numbers and the drawing as pixels.
- `mkpdf columns` writes ten pages of an article set in columns: one page drawn in five
  orders, whose text has to be the same in each, the same set ragged, in three columns
  and with a last column of three lines, and twice with a figure across both columns
  (`Article::figureTop` and what follows it), drawn across the columns and with each
  column whole. `pdfwriter` sets a page as lines with their
  places (`Line`, `Page::line`, `Page::wrap`, `setArticle`) and hands them out in the
  order to draw them in (`inDrawOrder`).
- `tests/word_spacing_with_ghostscript.py` checks against Ghostscript's drawing that word
  spacing leaves two-byte codes alone, and `tests/vertical_with_ghostscript.py` that a glyph
  written down the page hangs from the text position as its metrics say.
- Where Ghostscript and Python are installed, `ctest` compares the place, advance and text of
  every glyph of the sample pages with Ghostscript's (`tests/compare_with_ghostscript.py`; they
  agree to 0.01 pt) and checks the font tables in the source against Ghostscript's fonts. On
  the page with stray bytes in its strings the two pass over the same 30 places and agree on
  all 1413 glyphs of the page.
- `tests/test_extract.cpp` holds pages taken out of a file to the pages of the source:
  their boxes, their text and their picture pixel for pixel, from files written every
  way the writer can, damaged ones and 4000 damaged at random. Where Ghostscript is
  installed, five of the end-to-end runs have it read pages taken from the sample
  files: it must have nothing to repair in them and find the text it finds on those
  pages of the source.
- `tests/test_highlight.cpp` checks where highlights lie and what adding them does to a
  file: books written every way the writer can must start with the source, read cleanly
  with one more cross-reference section of the source's kind, show every page as it
  was, and hold each highlight as it was made; annotations a page has are kept, a file
  is added to twice, what cannot be added to is refused, and 3000 files damaged at
  random are refused or come out reading as they did. Where Ghostscript is installed,
  one end-to-end run (`tests/highlight_with_ghostscript.py`) has it read and draw seven
  sample files with highlights: nothing to repair, the same text, every pixel inside a
  highlight the page with the colour multiplied into it, and every pixel outside
  unchanged.
- 338 unit tests and 168 end-to-end runs under `ctest`, among them 80,000 randomly damaged
  files and 6,000 randomly damaged fonts that must neither crash nor hang; a sanitizer build
  (`-DMINIPDF_SANITIZE=ON`). The tests
  compare the Flate code with zlib where zlib is installed. That is the only use of zlib, and
  nothing in `minipdf` or `mkpdf` links it.
- The other filters and the predictors are checked against data that the project's writer did
  not make (`tests/filter_vectors.h`): ASCII85 from Python, LZW and RunLength in two PDF files
  written by ImageMagick, and every filter, both settings of `/EarlyChange` and every predictor
  at every sample size from Ghostscript. Where Ghostscript is installed, 12 of the end-to-end
  runs have it read the files `mkpdf --filters` writes. Nothing else uses Ghostscript.
- `DESIGN.md`, `FEATURES.md` and this file.

### Changed

- PNG files are Flate-compressed. `save` and `screenshot` stored the pixels unpacked, so
  a Letter page at 100 dots per inch was 2.8 MB whatever was on it; the sample book's
  page of text is now 180 KB, and a page with little on it less. The pixels are the
  same, and the PPM files are what they were. The compressor is the one the test writer
  had (`tools/deflate`), moved to `src/base/deflate` so that the viewer can use it;
  `tools/deflate.h` still gives it to the writer and the tests under the names they
  know. Rows are stored without PNG's row filters, which make pages larger. Saving takes
  longer for it: about 85 ms a page at 100 dots per inch. Where ImageMagick is
  installed, one more end-to-end run has it read the PNG of every page of the sample
  file and holds the pixels to the PPM of the same page.
- The window no longer shows one page at a time, centred. A page gone to (`page N`, `next`,
  Right, End) is at the top of the window, with the next page below it where there is room;
  only a document shorter than the window is centred.
- The keys: Down, Up, J and K scroll a few lines, where they turned the page. PageDown,
  Space, PageUp, Backspace and Shift+Space scroll a windowful, which in a window that a
  page fills is still exactly one page. The mouse wheel scrolls, three line steps a notch.
  Right, N, Left and P turn the page as before, and Home and End go to the first and last.
- The strip along the bottom of the window names the page it speaks of (`Page 2 is damaged:
  ...`, `Page 1: font /F3 ...`, where it said `This page is damaged: ...` and `Font /F3
  ...`), and is there while such a page is anywhere in the window, not only when it is the
  current page.
- `screenshot` shows the window as it is scrolled, so more than one page can be in it;
  `save`, `dump` and `text` are of the current page, which after scrolling is the page with
  the largest share of itself in the window.
- `Viewer` has a scroll position (`scrollBy`, `scrollPosition`, `scrollLimit`) and `Command`
  has `ScrollDown`, `ScrollUp`, `ScreenDown` and `ScreenUp`. The page pictures it keeps are
  counted in pixels where it kept six pages.
- A file opens fitted to the width where every page was fitted whole. In the window as it
  opens the first page looks the same, since the window has that page's shape; the
  difference shows once the window is made wider, where the pages now grow with it, and
  in a file whose pages differ in width, where all now have the scale of the widest. F
  gives the old fitting back.
- `save FILE` without a DPI saves the whole page at the size the window shows it, which at
  fit width can be more than the window holds; it refuses a picture of more than 200
  million pixels, as `save FILE DPI` does. `Viewer::pageImage` draws that picture when
  asked and returns it by value; the viewer keeps tiles of pages, not whole pages
  (`keptPixels`, `keptPixelsLimit`).
- The window opens as high as the first page with its margins and as wide as the widest
  page at that scale; it was 24 pixels too wide for the first page.
- Left and Right scroll sideways where the pages are wider than the window, and turn the
  page only where there is nowhere to go sideways; N and P always turn it.
  `Window::commandForKey` takes Ctrl as well as Shift, and `Command` has `ZoomIn`,
  `ZoomOut`, `PanLeft`, `PanRight`, `Left` and `Right`.
- `dump` has a line `shapes` after `text` on every page (`shapes     none` where there are
  none, else as in `4 filled, 47 lines`), and `filled or stroked shapes` is gone from `not
  drawn`.
- Page 2 of `mkpdf tour` shows its blue rectangle, and the line under it says so. The
  compressed page is a few bytes shorter for it, so `broken badflate` now loses the page from
  306 bytes in, where it was 346.
- The display list keeps the order in which runs and shapes are painted (`DisplayList::order`),
  and `font::Outline` has cubic curves. `render/stroke` can hand the pieces of a line to its
  caller, and `flatten` says which contours an outline closes.
- `strokeLine` in `render/stroke` takes one of the three kinds of corner and cuts the ends of
  an open line off square; the round pen of the built-in font, which it drew by default, is
  a function of its own beside it (`strokeWithRoundPen`). The built-in font is drawn as
  before.
- `text` prints a page in the order it is read in where it printed it in the order it is
  drawn in. A page drawn in reading order prints as before; one drawn otherwise now has
  its lines from the top down and its columns one after the other, and the pieces of a row
  that stands by itself from left to right.
- `pdf/text` gives the text of a page character by character with the glyph each came from
  (`pageText`), which is what search works on; `extractText` is those characters as UTF-8
  and gives what it gave for every line drawn in one go. `base/utf8` reads UTF-8 as well
  as writing it (`decodeUtf8`).
- `Document::storedData` gives a stream's data as the file stores it, with its filters
  still on and only the lock of a locked file taken off; `streamData` starts from it.
  `--help` shows how to take pages out of a file. `Viewer::scaleOf` gives the scale any
  page is shown at, where `scale` gave the current page's.
- The code that writes values as PDF (numbers, names, strings, arrays and dictionaries)
  moved out of `pdf/extract` into `pdf/write`, where `pdf/highlight` uses it as well;
  `extract` writes what it wrote. `Document` says what an update of the file has to
  know: its bytes, where its header and its last cross-reference section are and whether
  that is a stream, whether the cross-reference data is used as written
  (`xrefAsWritten`), and the key of an object in a locked file (`keyFor`). The line
  `find` prints for a hit is a function of its own (`hitLine`), which `highlight` prints
  too; a control character in the text of a hit is printed as `?` there, as in the other
  reports, where it was printed as it is. `--help` shows how to highlight a phrase.
- `text` with anything after it used to print the current page whatever that was; what
  follows it is now a list of pages, and anything else is refused.
- `dump` says of a font with an embedded TrueType program `embedded TrueType program read (101
  glyphs)`, or what is wrong with it, where it said `embedded program not read yet`; it still
  says that of CFF and Type 1 programs. A font descriptor that names a `/FontFile2` which is
  not in the file is reported as such.
- `dump` ends a font's line with `drawn from the program` where it draws the font's own
  glyphs, and lists under `not drawn` the glyphs of such a font that cannot be read and are
  shown in the built-in font.
- A composite font with an embedded TrueType program and no usable `/ToUnicode` map is no
  longer shown as boxes: its glyphs are drawn, the warning says that only the text cannot be
  read, and the window no longer puts a note under the page for it.
- A subset TrueType font without an encoding now shows the right letters (the second font
  of `mkpdf truetype`): its glyphs come from the program, not from a guessed encoding.
- The rasterizer's coverage is exact down a row of pixels as well as along it: a row is cut
  where the edges of a shape start and end, not only into eighths, so a level edge counts
  for the part of a pixel it really cuts off. A bar three tenths of a pixel thick has that
  much ink wherever it lies; it had a quarter or three eighths. This changes pixels on every
  page a little (on the page of `mkpdf sizes` a fifth of the inked ones, by less than a
  tenth of full black), also in the built-in font, and the first drawing of a page's glyphs takes
  about a third longer.
- The code that draws a line with a round pen moved from the built-in font to
  `src/render/stroke`, which also makes pointed corners.
- `make_font_tables.py` also writes the list of the 258 standard Macintosh glyph names
  (`src/font/macglyphs_data.inc`).
- `make_font_tables.py` moved from `tools/` to `scripts/`, so that nothing in `tools/` runs
  Ghostscript.
- `glyphs` gives the text position of each glyph, which for vertical writing is the point at
  its top and not its origin, and codes of any length.
- A string that ends in half a two-byte code is reported with the other bytes that are no
  code (`2 codes on this page are not in its CMap (the first is <00>); skipped`).
- A font that is left out says why in `dump`, as in `not supported yet (its codes are read by
  the CMap /UniJIS-UCS2-H, which minipdf does not have)`.
- `dump` names the filters a page's content is packed with, as in `(766 in the file, packed with
  ASCII85Decode, FlateDecode)`, where it used to say `compressed`.
- Text in standard fonts moves where the old width tables guessed: Æ, æ, ø, ß, Þ, Ð and the
  accented i, the signs from ¡ to ¿, the Euro, and everything in Symbol and ZapfDingbats now
  have their own widths. The ASCII widths, which were typed from memory, all proved right.
- Symbol and ZapfDingbats text is extracted as Greek letters, signs and dingbats, where it came
  out as the Latin letters of the same codes.
- Opening and closing quotation marks are drawn apart, and the centred dot, the minus and the
  accents have shapes of their own instead of borrowing a look-alike.
- The `%PDF` header is found up to 64 KB into a file, where it was found only in the first
  1024 bytes. A download saved with a few thousand bytes of the server's response headers in
  front of it was refused as `not a PDF file (no %PDF header)`; it now opens and reads as the
  file without them does.
- A stream whose `/Length` is wrong ends at the next `endstream` after which its object ends
  (`endobj`, the next object, the cross-reference data or the end of the file), where it
  ended at the first `endstream` of all. A page whose text has that word in it was cut off
  there, with nothing on the page to say so; it is now read whole.
- A kid of the page tree that names the catalog is passed over with a warning, like a kid
  that names its parent; it was shown as an empty page among the real ones. A catalog that
  names itself as its page tree gives the pages found by reading through the file, where it
  gave one empty page.
- A file that was changed by adding to its end and then cut off inside the change: an object
  whose newest copy is cut off is read from the copy before it, and a page whose new content
  is cut off goes back to its earlier page object and content. Such a page is shown whole as
  it was before the change, where it said that it cannot be shown or showed the top of the
  new version. A strip under the page (`Page 3: the newest version of this page in the file
  cannot be read whole; this is the one before it.`), `dump` and `info` say so.
  `Document::earlierCopyUsed` and `PageContent::earlier` tell which objects and pages.
- The last object of an object stream whose data the end of the file cuts off is no longer
  taken for whole when the stream is not compressed.
- An encrypted file is no longer refused whatever it is. Where it still cannot be opened,
  the message starts as before, `the file is password-protected (encrypted)`, and goes on
  to say what stands in the way: a user password, a kind of encryption that is not read
  (with its `/V` and `/R`), another security handler, or a dictionary that cannot be read.
- A window that is resized keeps what is in its top row there, exactly: the page that row
  is in and how far down the page, where it kept how far the top was through the current
  page and the gap after it, which let the line at the top slip by about a line when the
  size changed a lot. And the place no longer drifts while a window is dragged. Every
  pixel the edge passes is a new size, each rounded the place to a whole row, and the
  next started from that row: dragging the window of the 400-page book from 717 pixels
  wide to 380 at page 200 moved the text up by five lines, out of the top of the window,
  and after a drag back and forth it was not back where it started. The point kept is now remembered until
  the window is scrolled, as the point of a zoom step is, so the sizes on the way lead
  where one change of size would, and dragging back leads to the very row it started
  from. Changing between fit width and fit page keeps the place the same way.
- CMYK colours (`k`, `K`, and four numbers to `sc` and `SC`) become RGB by PDF's rule,
  1 - min(1, c + k) for each of the three inks, where the black was multiplied in,
  (1 - c)(1 - k). A colour with black and another ink in it was too light: the dark blue
  `1 0.7 0.1 0.5 k` came out #002673 where the rule, and Ghostscript with
  `-dUseFastColor`, give #000066. Colours without black, and black alone, are what they
  were. The CMYK disc of `mkpdf shapes` and the CMYK line of `mkpdf lines` are now that
  dark blue (they were `0.9 0.1 0 0 k`), so that the comparison with Ghostscript's
  pictures sees the rule; `docs/shapes/shapes-sample.png` and `lines-sample.png` are
  drawn again.
- Shapes of one colour that meet have no pale line between them. Two bars that touch
  along an edge inside a pixel each cover part of that pixel, and painted one after the
  other they let the paper show through: between two bars of #000066 that meet three
  quarters of the way into a pixel, that pixel came out #303082. Shapes that follow one another
  in the paint order in one colour and under one clip, fills and lines alike, are now
  painted as one where their pixels touch: the rasterizer sweeps several shapes
  together, each inside by its own rule, and covers what is inside any of them once
  (`Rasterizer::nextShape`, `ShapePainter::paintRun`). They come out, pixel for pixel,
  as the one path of all their pieces would. A shape painted twice no longer has darker
  edges than painted once. Shapes that share no pixel are painted as before, and the
  sample pages have not changed in any pixel. A filled shape that reaches no pixel of a
  tile is now passed over before its path is made into polygons.
- `find`, and `text` over many pages, take a little over half the time they took: 0.45
  seconds where it was 0.8 for the 1000 pages of `mkpdf book 1000`, and 1.3 where it was
  2.5 for 3000. Putting a page's text together kept each glyph as an item with a string
  of its own, in a list that grew as it was filled, and that memory was handed back to
  the system and fetched again for every page; an item is now plain data in a list of
  the right size (`pdf/text`). Reading a page asked the built-in font about every glyph
  by a search, which is now a look into a table (`font::builtinHasGlyph`), so a page of
  the book is read in two thirds of the time. What is printed has not changed by a byte
  for any sample file.
- The version is 1.0.0, where `--version` said 0.1. It is set in one place, the
  `project()` line of `CMakeLists.txt`, and `--version` and the first line of `--help`
  say it; `ctest` checks both.
- `dump` has a line `images` after `shapes` on every page (`images     none` where there
  are none) and a table of the images drawn. Under `not drawn`, `images` and `inline
  images` are gone: an image that is not drawn is counted by what it is, as in `images
  packed with DCTDecode (JPEG): 2`.
- The filters of a stream are undone by `undoFilters` in `pdf/filters`, from a list of
  them with their settings (`FilterStep`, `Document::filterSteps`), so that an image can
  unpack its data when it is drawn, without its document. `Document::streamData` runs
  the same code and gives what it gave; a stream whose `/Filter` is an empty list is
  now handed out as one with no filter, where in a locked file what was handed out was
  no longer there.
  `drawDisplayList` takes an `ImageCache` for the pixels of images, and the display
  list has a third kind of item.
- `--help` no longer says that images are not shown: it says which are and which are not.
- `--help` says what it left out: what the program does and what kinds of file it opens,
  what it does not show yet, `-e`, `--script` and `-h` among the options, the exit
  statuses, how a script is written (double quotes, `#` for a comment), the limits of
  `resize`, `save` and `wait`, what `info`, `dump` and `find` print, and which commands
  fail on a page that cannot be shown. `README.md` names the version and what it takes
  to build, and has locked files, the rest of the script mode (`--script`, `timing`,
  comments, exit statuses), what else is got over in a damaged file, a section on speed
  with the times measured for a book of 1000 pages, and a list of what the program does
  not do yet.

### Known problems

- Hardly tried on PDF files from elsewhere: the machine it was built on has none but the two
  from ImageMagick, a page that Ghostscript writes with the sample font in it and a few
  pages that Ghostscript writes and locks.
- A file that is cut off still lists the pages it lost, where the list of pages arrived:
  half of the sample book of 20 pages opens with 17, ten sound and seven that say their
  object is missing. What arrived of a page whose page object lies after the cut is not
  shown. A file cut off before the object streams that hold its pages (half of a
  `mkpdf --packed` book) is refused, since no pages are found.
- Line ends changed by a transfer in text mode are got over only where nothing in the file
  is compressed or binary; otherwise each page shows what unpacks before the first changed
  byte or says that its content cannot be unpacked.
- An update that `startxref` does not lead to is not seen: where `startxref` names the
  cross-reference section from before the update, or the update is cut off within about
  two thousand bytes of the old end of the file, the file opens as it was before, with no
  warning. Nothing looks for a newer section after the one named.
- Where a changed page's new version is cut off, the earlier version is shown whole and
  what arrived of the new one is not. Only a page goes back together with its content;
  another object whose newest copy is whole but refers to one that is cut off is used as
  it is.
- An object among the kids of the page tree that is no page (a font, the document
  information) is shown as an empty page, with nothing to say that it is none. Only the
  catalog and the nodes of the tree are passed over.
- A header more than 64 KB into a file is not found, and the file is refused as not a PDF
  file.
- A stream whose `/Length` is wrong is cut short where its own data says `endstream` and
  then `endobj` or the header of an object, and at the first `endstream` in it when none
  of the first 64 is followed by the end of an object.
- The metrics of the standard fonts are those of the URW fonts in Ghostscript, which are meant
  to equal Adobe's; they have not been compared with Adobe's own files.
- All text but that in an embedded TrueType font is drawn in the built-in font's one
  sans-serif design. There, ZapfDingbats, the rarer Symbol signs and characters outside the
  font's 510 are drawn as boxes; that includes every script but Latin and Greek, which
  composite fonts are mostly used for. Their text is still extracted.
- The predefined CMaps of Chinese, Japanese and Korean encodings are not there: text in a
  font that names one is left out. A composite font without a usable `/ToUnicode` map gives
  no text: with an embedded TrueType program its glyphs are drawn all the same, without one
  it shows boxes.
- A code that its CMap gives no CID shows nothing and takes no room, as in Ghostscript and
  MuPDF; the standard would have the font's "not defined" glyph there.
- Vertical text is upright glyphs in a column: the forms a font keeps for vertical writing
  need the tables of its program for vertical writing, which are not read. Vertical text in
  an embedded TrueType font has not been tried.
- Ghostscript's text output, which the glyph comparison reads, is wrong in three places for
  composite fonts: it reports widths that are not there where a code stands for several UTF-16
  units, it gives CIDs above about 43,000 no width when the font is not embedded, and it adds
  word spacing after the two-byte code 0x0020. The first two are covered by unit tests only;
  the third is checked against what Ghostscript draws.
- Letter spacing made by moving single letters is recognised from five alike gaps on; shorter
  words spaced that way still come out as single letters, though `find` finds them.
- Pieces of a line drawn out of order are joined only when no more than 0.8 of the type's
  height apart, so columns set closer than that are read across.
- The reading order is found only where the page shows it: columns with a band of white an
  em wide between them and full lines of running text on one side at least. Columns of
  short lines, formulas or single long words, a table, labels beside their text and any
  part of a page with a band of white through it that is not taken for columns stay in
  the order they are drawn in, which is wrong where the file draws them out of order;
  there `find` does not find several words across a line break either. A table whose
  cells are paragraphs is read column by column. Columns with something across them in
  the middle of the page are read above it and then below it, always, which is wrong
  where the left column runs on under a figure. Labels in a wide figure that stand
  within two lines of the text are read in the column they stand in. Text at another
  angle than most of the page is not put in order, nor is a page of more than 20,000
  pieces.
- A wide figure with no line across the columns is not seen. A figure is known to lie
  across the columns by a line of it that does, which is nearly always its caption; a
  picture with a short caption set at the left, or with a caption under each half, has
  none, and the columns are read down past it, the left one to the foot of the page
  before the right one. Nothing but the gap it leaves in both columns shows it, and two
  figures side by side leave the same gap.
- A line that sticks out into a narrow gutter cuts the columns in two. Where a line is
  too long for its column and leaves less than an em of white before the next column
  (in a layout whose gutter is little more than an em, a line a hair too long does), it
  counts as lying across the columns, and closer than 0.8 of the type's height it is
  joined to the line beside it as one line. The page is then read above that line, both
  columns, then the line, then below it, where it should be read down each column.
- The reading order has only been tried on pages from the project's own writer, set like
  articles: no article from a publisher or from TeX is on the machine.
- None of the filters that only images use (DCT, CCITT, JBIG2, JPX), so JPEG pictures,
  which most photographs in files are, and most scans are left out; `dump` counts them
  by their filter. Of encrypted files only those with RC4 and an empty user
  password open: one that needs a user password is refused, since there is nowhere to type
  it, and so is one encrypted with AES, as programs write since PDF 1.6. The permissions
  of a locked file are not looked at. A locked file that has lost its end cannot be read.
- A stream that leaves out its end marker is marked as damaged though all of it is shown, and
  overwritten RunLength data is not noticed by the filter itself.
- Lines have PDF's default ends and limit for pointed corners only, and are never dashed
  (`J`, `M` and `d` are read and not followed); line settings in the extended graphics state
  (`gs`) are not read. Clipping paths are not applied, nor are patterns, shadings and
  transparency drawn. Shapes of two colours that meet along an edge inside a pixel show a
  faint seam, and so do shapes of one colour with something else painted between them.
- CMYK colours are turned into RGB by PDF's plain rule, not through a colour profile, so
  they are purer than in a viewer that manages colour: `1 0.7 0.1 0.5 k` is #000066 here
  and #00305F in Ghostscript as it comes.
- The tests have to run one after another: the comparisons of text with Ghostscript write
  the same file, and under `ctest -j8` two to four of them fail. The unit tests take about
  two minutes, 70 seconds of them in one test of filled curves. Under the sanitizer build
  they take many times as long: the whole run was stopped after ten minutes without an
  end, so the tests are run there by name, a group at a time. A window opened under that
  build ends with status 1 whatever it did: LeakSanitizer reports 1032 bytes that libdbus
  keeps, which SDL calls as it starts.
- Search is the `find` command of the script mode and nothing else: the window has no way
  to type a word, no highlights and no next hit. It takes capitals and small letters as
  the same but not accented and plain ones, finds the word inside longer words with no
  way to ask for whole words, takes a hyphen at the end of a line for a division and for
  part of the word alike (`wellknown` finds `well-` and `known`), does not find a word
  divided between two pages,
  and reads every page of the document for every search (about 1.3 seconds for 3000
  pages, wherever the word is).
- PNG files are packed with rows as they are, which suits text and flat colour and would
  suit a page of photographs badly, and a picture is compressed whole in memory: a very
  large one (the limit is 200 million pixels) takes a quarter of a minute and a few
  gigabytes.
- `save` with a list of pages names the files itself, with the page's number before the
  ending of the name; where the number goes and how many digits it has cannot be chosen.
  Two words after `save` are a file and a DPI when the second is a number, and pages and
  a file otherwise.
- minipdf does not draw the highlights it writes (`highlight`), nor any other annotation:
  they show in other viewers, and have been seen only in Ghostscript's drawing of the
  pages. The highlighter has one colour; what is marked is every place the pages have
  the text, also inside longer words; there is no note with a highlight and no command
  that takes one off. A highlight's height comes from the size of the type, not from the
  letters. A file whose cross-reference data had to be rebuilt or corrected cannot be
  added to, nor one locked against notes, nor a page that is no object of its own. A
  page's list of annotations is rewritten into the page, and it has only been tried on
  the project's own files.
- Pages taken out of a file (`extract`) are the pages and no more: the document's
  bookmarks, named destinations, page labels, form and structure stay behind, and a link
  to a page that was not taken leads nowhere. The new file is not packed and not locked,
  whatever the old one is, and the permissions of a locked file are not looked at. What
  a page names in its resources comes along whether it is used or not. A page with
  damaged content is copied as it is, with nothing said. Numbers, names and strings are
  written anew from their values, numbers with 14 significant digits at most. A page
  can be in the list once, and it has only been tried on the project's own files, with
  Ghostscript and minipdf reading the result.
- Of images only those in grey and in red, green and blue are drawn: none with a
  palette (`Indexed`), in CMYK or the other colour spaces, and no image masks. The masks
  of images (`/SMask`, `/Mask`) are not applied, so a picture that is cut out covers what
  is behind it, and colour profiles are not read. A picture shown larger than it is is
  not smoothed, also where the file asks for it, and the edge of a turned picture is
  stepped. A page that is one large picture takes about 80 ms to come up, and a picture
  of more than 64 MB of pixels is unpacked again for every tile. A damaged picture is
  grey where its rows are missing and says why only in `dump`. A packed inline image
  ends at the first `EI` that stands alone. Images have been compared with Ghostscript
  on the project's own page only.
- Form XObjects and text in Type 3 fonts are not drawn. Embedded CFF and
  Type 1 fonts are not read, and their text shows in the built-in font.
- Zoom is by the keyboard only, in fixed steps, about the middle of the window: no Ctrl
  and wheel about the mouse, no actual size, and nothing in the window says what the zoom
  is. A stepped zoom does not follow the window when it is resized. A resized window
  keeps what is at its top, so one made wider loses what was in its lower part off the
  bottom. Fit width takes its
  scale from the widest page of the document, so one wide page makes all the others
  small. Scrolling is by wheel and keys only (no scroll bar, no dragging). What comes
  into view before it was prepared is drawn on the main thread and holds up that frame,
  and each tile of a large page with many shapes makes all its lines, and the fills near
  the tile, into polygons again. Zoomed in, the pictures kept take two to three times the memory they take at the
  fitted width (40 MB for 16 in a window of 800 by 1000).
- The fonts a document has loaded, each with its unpacked program, and the objects it has
  read stay in memory until the file is closed. The page pictures, the parsed pages, the
  unpacked object streams and the glyph cache have limits, and the sample book of 3000
  pages stays at 35 MB from end to end; a long document with fonts of its own on many
  pages has not been tried.
- Embedded TrueType fonts are drawn as their outlines are, not fitted to the pixel grid, so
  small type is softer than in viewers that fit it: at 100 dots per inch the sample font reads
  well down to 8 points, and 5 and 4 point footnotes are grey smudges. A glyph starts at the
  nearest quarter of a pixel, so in small type the same letter looks sharper in one place
  and softer in another along a line; the exact coverage above does not change that.
  Setting small glyphs on whole pixels was tried and taken out again, since it trades the
  uneven letters for uneven gaps at 6 points. Hinting, a fitting of the glyphs to the grid,
  would make the letters alike and keep the gaps even, and is put off; `FEATURES.md` has it
  under the planned work on fonts.
  Outlined text in these fonts always has pointed corners and is never dashed (`j` is
  followed for lines along paths only, `M`, `J` and `d` not at all).
- The TrueType reader and the drawing have only seen fonts written by the project's own
  writer, and those fonts as Ghostscript embeds them in a PDF: there is no other font file
  on the machine. Ghostscript and FreeType agree with it on every outline of the sample
  font.
- Instructions in TrueType fonts are not run, code maps of formats 2, 8, 10, 13 and 14 are not
  read, and a damaged glyph is reported when it is asked for, not when the font is loaded.
