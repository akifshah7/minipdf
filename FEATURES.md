# Features

What works today (ticked), what is known to be wrong or missing in it, and everything planned
(unticked), roughly in the order it will be built. `CHANGELOG.md` has the history.

## Works now

**Opening files**
- [x] PDF files with a cross-reference table or, as newer ones have (PDF 1.5), a cross-reference
  stream, or both in one file; files updated in place (`/Prev` sections)
- [x] Files with other bytes before the `%PDF` header, up to 64 KB of them, such as a mail
  header or a web server's response headers saved with the download: they read exactly as
  the file without them does
- [x] Flate-compressed streams (inflate written here)
- [x] The older filters: LZW (with `/EarlyChange`), ASCII85, ASCIIHex and RunLength, by their full
  or short names, alone or several in a list, around page content, object streams and
  cross-reference streams alike
- [x] PNG and TIFF predictors after Flate and LZW, for samples of 1, 2, 4, 8 and 16 bits
- [x] Objects packed in object streams
- [x] Objects loaded on demand from a memory-mapped file
- [x] Page trees of any depth, with inherited `/Resources`, `/MediaBox`, `/CropBox` and `/Rotate`
- [x] `/CropBox`, `/Rotate` (0, 90, 180, 270) and `/UserUnit`
- [x] A page box whose corners are given the other way round (`/MediaBox [612 792 0 0]`),
  on the page, inherited or by reference, as media box or crop box and on a turned page: the
  page is the same as with the corners in the usual order
- [x] Stream lengths given directly or by reference. Where a length is wrong (too short, too
  long, or no number), the end of the data is found by its `endstream` and the stream is read
  whole; the word `endstream` in the text of a page is not taken for the end
- [x] Locked files with an empty user password, which is what most locked files have: RC4
  encryption by PDF's standard security handler, with a key of 40 bits (revision 2) or of 40
  to 128 bits (revision 3), is undone as the file is read, and no password is asked for.
  `info` says how the file is locked
- [x] Clear messages for what cannot be opened yet (see the limits below)

**Damaged files**
- [x] The cross-reference data is rebuilt by reading through the file when it is missing, cannot be
  read or unpacked, has no trailer, or does not lead to the pages; the catalog is found by its
  type when no trailer names it. Object streams are opened and the objects inside taken along
- [x] Offsets in the table that are off are corrected the first time an object is not where the
  table says
- [x] A file that was changed by adding to its end and whose `startxref` points nowhere: the
  objects are found by reading through the file and the newest copy of each is used, so a
  page that was changed shows as changed
- [x] A file whose line ends were changed on the way (LF to CR LF, as a transfer in text
  mode does), where its streams are not compressed: no offset and no stream length is right
  any more, and the pages read exactly as they did before
- [x] Files cut off before the end: the pages that are still there are shown, also when the list of
  pages itself is lost; a page cut off part way shows what is left of it
- [x] A page whose object or content is missing keeps its place and says why it is empty
- [x] A file that was changed by adding to its end and then cut off: an object whose newest
  copy is cut off, or lies in the damaged part of an object stream, is read from the copy
  before it, so a page whose new version is cut off is shown whole, as it was before the
  change. A strip under the page says that it is the earlier version, and so do `dump` and
  `info`
- [x] A page tree that loops (a kid that names its parent, itself, the top of the tree or the
  catalog) or lists a page twice: every page is shown once, in its place, and `info` says
  what was passed over. A catalog that names itself as its page tree gives the pages found
  by reading through the file
- [x] Damaged compressed data: a page shows what could be unpacked before the damage and is marked;
  a damaged object stream loses only the objects in its damaged part; a damaged cross-reference
  stream is replaced by reading through the file
- [x] The same for every filter: data that is cut short or has bytes that cannot be gives what
  came before, with a message naming the filter, the place and the reason; a page of which
  nothing unpacks says so instead of coming up empty

**Text**
- [x] All text operators: `Tf Td TD Tm T* Tj TJ ' " Tc Tw Tz TL Ts Tr`, with `q Q cm`. Character
  and word spacing, horizontal scaling, rise and `TJ` kerning put every glyph where Ghostscript
  puts it, to 0.01 pt
- [x] The eight render modes: filled, outlined with the stroke colour and line width, both,
  invisible, and each of these with the glyphs added to the clipping shape, which later text is
  then clipped to until `Q`
- [x] Fill colour from `g rg k` and `sc scn`, stroke colour from `G RG K` and `SC SCN` (grey, RGB,
  CMYK by number of components); line width from `w`. CMYK becomes RGB by PDF's rule, the
  black added to each of the three inks, so a colour with black in it is as dark as
  Ghostscript makes it by the same rule
- [x] Simple fonts (Type 1 and TrueType dictionaries): `/Widths`, `/FirstChar`, `/MissingWidth`,
  `/Encoding` by name or with `/Differences`; Standard, WinAnsi, MacRoman and MacExpert
  encodings, and Symbol's and ZapfDingbats' own
- [x] The 14 standard fonts by name alone, each with the widths of all its glyphs, taken from the
  fonts Ghostscript carries for them and looked up by glyph name
- [x] Glyph names to characters by the Adobe Glyph List (6216 names, `uniXXXX` and `uXXXXX`)
- [x] `/ToUnicode` maps of simple fonts (`bfchar`, `bfrange`, several characters for one code,
  characters beyond U+FFFF): they give the text, and the shape when the glyph name says nothing
- [x] Composite fonts (Type0 with a CIDFontType0 or CIDFontType2 below it): widths from `/DW`
  and both forms of `/W`, style from the CID font's descriptor. Every glyph is where
  Ghostscript puts it, to 0.01 pt
- [x] Their CMaps: `/Identity-H` and `/Identity-V`, and CMaps in the file with codes of one to
  four bytes mixed in one string (`codespacerange`, `cidrange`, `cidchar`, `notdefrange`,
  `notdefchar`), also built on another CMap in the file or on an Identity one (`usecmap`,
  `/UseCMap`)
- [x] Vertical writing (`/Identity-V`, `/WMode 1`): glyphs hung from the text position and
  stepped down the page by `/DW2` and both forms of `/W2`, or by the defaults; `Tc`, `TJ`, `Tz`
  and `Ts` as the standard has them for it; extracted column by column
- [x] Bytes in a string that are no code of the font's CMap, and codes it gives no CID, are
  passed over without shifting what follows, with a warning that counts them. A damaged CMap
  is read as far as it goes, with a warning; one with nothing left takes only its own font's
  text with it
- [x] `/ToUnicode` maps of composite fonts, with codes of one to four bytes: they are all that
  says what the characters are, so they give the text and the shape to draw. `fi` and `fl` are
  drawn as ligatures and read as letters
- [x] A composite font with no map, or a map that is damaged, cut short or lacks codes the page
  uses: the glyphs are placed, drawn as boxes and read as U+FFFD, and a warning names the font
  and the reason, in `dump` and in a strip under the page in the window
- [x] A built-in font of 510 characters in regular, bold, slanted and fixed-pitch forms, drawn at
  any size and angle: ASCII, every character of the WinAnsi, MacRoman and Standard encodings,
  the accented letters of central and eastern Europe, Greek, and the commoner mathematical signs
  and arrows of the Symbol font
- [x] Anti-aliasing by the area a shape covers of each pixel, for both fonts: exact along a row
  of pixels, and down it wherever the edges of the shape start and end, so a thin level bar
  has the ink of its thickness wherever it lies between two rows
- [x] Text extraction with spaces and line breaks put back; letter-spaced text comes out as
  words, whether it is spaced with `Tc` or by moving each letter
- [x] The text in the order it is read in, whatever order the file draws it in: text in two
  or more columns column by column (also where the file draws it line by line across the
  columns, the right column first, or in no order), with a title, an abstract and a page
  number across the columns in their places, and a running head before them; one column
  from the top down (also where the file draws it from the bottom up, or the foot first).
  Where a figure lies across the columns halfway down the page, both columns above it are
  read first, then its labels and caption, then both columns under it, in whatever order
  the file draws them; the short last line of a caption stays with the caption, and two
  or three lines above or under the figure are read as columns too.
  Columns are told from tables and labels by their lines being full, set flush or ragged,
  and in Chinese, Japanese and Korean; a list's numbers and a table's rows stay with what
  they stand next to
- [x] A line that the file draws in pieces out of order (letters or words from right to left,
  a word set into its line afterwards) reads in the order it stands in; text drawn twice
  to make it bold is read once

**Fonts in the file**
- [x] Text in an embedded TrueType font is drawn from the font's own outlines, anti-aliased, at
  the size the outlines have and the place the file gives: filled by the winding of the
  contours (holes stay open, overlapping contours fill once), with curves cut into straight
  pieces to within a twentieth of a pixel, at any size, angle and colour
- [x] The render modes for such text: outlined with a line of the given width along the
  outline, with pointed corners; filled and outlined; and as a clipping shape
- [x] Glyphs of a program are kept in the glyph cache like the built-in font's; glyphs of type
  above 256 pixels, and glyphs wider or taller than 1024 pixels, are drawn straight onto the
  page, clipped to it
- [x] A composite font with an embedded TrueType program is drawn by its CIDs whether or not
  it has a `/ToUnicode` map
- [x] A glyph the program cannot give is drawn by the built-in font, and `dump` counts those;
  a simple font whose program has no way from its codes to its glyphs is left to the built-in
  font as a whole
- [x] Embedded TrueType programs are read: `/FontFile2`,
  and `/FontFile3` of the kind OpenType when it has TrueType outlines; the first font of a
  collection. The tables `head`, `maxp`, `loca`, `glyf`, `hhea`, `hmtx`, `cmap` and `post`
- [x] Glyph outlines, read when asked for, as contours of straight pieces and quadratic curves
  in the units of the font: points on and off the outline in every way the format stores them
  (one byte, two bytes, repeated flags, both forms of `loca`), contours that start off the
  outline or have no point on it, and glyphs made of other glyphs that are moved, scaled,
  sheared, fitted point to point, and themselves made of parts
- [x] Code maps of formats 0, 4, 6 and 12; glyph names from `post` (formats 1 and 2); each
  glyph's advance and left side bearing
- [x] Which glyph each code of a font draws, by PDF's rules: glyph names through the program's
  Unicode or Macintosh code map or its glyph names for a font that names an encoding, the code
  itself through the symbol or Macintosh code map for a symbolic one, and the CID or the file's
  `/CIDToGIDMap` for a composite font; with fallbacks for files that flag their fonts wrongly
- [x] Damaged programs: a table that is cut short or missing is worked around where the glyphs
  can still be found, and the font says what is wrong; a glyph whose data cannot be read is
  refused by itself, with the reason; a program that is no font at all leaves its PDF font
  drawn as one that is not embedded, and `dump` says why

**Shapes**
- [x] Paths of lines and curves, built with `m l c v y h re` through the matrix that `cm` has
  set, and filled with `f` or `F` by the non-zero winding rule: a contour that runs the
  other way round inside another is a hole, contours that overlap the same way fill once,
  and a line that crosses itself fills what it winds around. A subpath left open is closed
  by the fill
- [x] Filled with `f*` by the even-odd rule: a contour inside another is a hole whichever way
  round it runs, one inside that is filled again, and where a line that crosses itself goes
  around twice (the middle of a five-pointed star) it is left open
- [x] Curves cut into straight pieces to within a twentieth of a pixel, at any zoom, and edges
  anti-aliased by the area covered, like glyphs: a bar a twentieth of a pixel wide has the
  ink of its width wherever it falls
- [x] Filled in the fill colour of the moment (`g rg k sc scn`), in paint order with the text:
  a shape painted later covers text and shapes painted before
- [x] Shapes of one colour that meet leave no pale line between them: bars side by side or
  one above the other, the triangles or strips an area is built from, a line along the
  edge of a fill. Where they follow one another in the paint order, they are painted as
  one shape, whatever part of a pixel each covers
- [x] Shapes and lines are clipped by text used as a clipping shape (render modes 4 to 7), as
  text is
- [x] Lines along paths: `S`, and `s`, which closes the path first, in the stroke colour (`G RG
  K SC SCN`) and at the line width `w` sets, to the fraction of a pixel; a width of 0 is one
  pixel wide at every zoom
- [x] The pen of a line is round in the units `cm` has set, so a line drawn through a matrix
  that stretches one way is wider across that way, as PDF has it
- [x] The three kinds of corner that `j` sets: drawn out to a point up to ten line widths
  long (down to 11.5 degrees) and cut off beyond, which is PDF's default (0, a miter join);
  round, an arc of the line's width around the corner (1); and cut off straight across (2,
  a bevel join). Under a matrix that stretches, a round corner is stretched like the pen.
  `q` and `Q` keep and restore the kind, and the outline that `B` and `b` draw has it too
- [x] Open ends cut off square, PDF's default. A closed path has a corner where it starts; a
  line that crosses itself is painted once
- [x] `B`, `b`, `B*` and `b*` fill the path, each by its rule, and draw the line over the fill
- [x] A shape or line of any size, also one that reaches millions of points beyond the page
  or is wider than it, covers the part of the page it should

**Images**
- [x] Images in grey and in red, green and blue: image XObjects (`Do`) in `DeviceGray` and
  `DeviceRGB`, with 1, 2, 4, 8 or 16 bits to a sample, drawn where the matrix puts them,
  at any size and angle, in paint order with the text and the shapes, and clipped by text
  used as a clipping shape
- [x] Their data unpacked from any of the filters that are read, alone or one inside
  another, with predictors, also in a locked file: Flate, LZW, ASCII85, ASCIIHex and
  RunLength
- [x] `/Decode` arrays, which say what the samples stand for: a picture the other way
  round, or one of its colours
- [x] `CalGray`, `CalRGB` and `ICCBased` with one or three components, drawn as plain grey
  and as plain red, green and blue
- [x] Inline images (`BI`, `ID`, `EI`), with the short names of their entries and filters
  and a colour space named in the page's resources
- [x] A picture shown smaller than it is has, in each pixel, the mean of the pixels of the
  image under it, so fine lines and small type in a scan stay there; one shown larger
  keeps its pixels sharp
- [x] A picture cut into strips or tiles, as many files have them, shows no line where
  they meet
- [x] Nothing of an image is unpacked until it is drawn, and the pixels kept are bounded
  (64 MB), so a document of large pictures costs their memory only around the window,
  and `find` and `text` do not read pictures at all
- [x] Damaged image data: the rows before the damage are drawn and the rest of the
  picture is grey; `dump` says which image, why, and how many rows it has
- [x] The images that are not drawn yet are counted in `dump` by what they are (`images
  packed with DCTDecode (JPEG)`, `images in the colour space Indexed`), and `dump` lists
  each image that is drawn with its place, size, colour space, bits and filters

**Viewer**
- [x] A window that scrolls continuously through the whole document: the pages one under the
  other with a small gap between them, none wider than the window. A document shorter than
  the window is centred in it
- [x] Fit width, which is how a file opens (and the W key): one scale for all pages, at which
  the widest page of the document fills the window across. In a wide window the pages are
  taller than the window and are scrolled down through; narrower pages are centred
- [x] Fit page (the F key): each page as large as fits in the window whole, as before.
  Changing between the two keeps the place in the document
- [x] Zoom in and out in steps of a fifth, by Ctrl with plus (or =, or the keypad's plus) and
  Ctrl with minus, from 0.1 to 64 pixels to the point; Ctrl+0, like W, goes back to the
  fitted width. Steps in and the same number out give exactly the size, and the picture,
  they started from
- [x] What is in the middle of the window stays there while zooming, as nearly as the ends of
  the document allow, and the page that is the current one stays the current one
- [x] Scrolling sideways where zooming in has made the pages wider than the window: by a
  wheel turned sideways or a touchpad, by the wheel with Shift held, by H and L, and by
  the Left and Right keys, which then no longer turn pages (N and P do)
- [x] Pages of any size at a bounded cost: a page is drawn and kept in tiles of 1024 pixels
  each way, only those in the window and just above and below it, so a page many windows
  high, or zoomed in to many windows wide, takes no more memory than a small one
- [x] Scrolling by the mouse wheel, also in the fractions of a notch a touchpad sends, and a
  few lines at a time by the Down and Up keys; it stops at the two ends of the document
- [x] A windowful at a time by PageDown, Space, PageUp and Backspace, with a few lines kept
  to read on from; in a window that a page fills, as the window opens, that is one whole
  page each time, and through a page taller than the window no row is passed over
- [x] Next and previous page (N and P, and Right and Left where there is nowhere to go
  sideways), first and last page, by keyboard: the top of the page is put at the top of
  the window
- [x] The title names the page that has most of itself in the window
- [x] The pages are refitted when the window is resized, and the place in the document is
  kept: the line at the top of the window stays at the top, at whatever size the pages
  then have, also through the many sizes of a window that is dragged, and dragging back
  leads to the very row it started from. The window opens as high as the first page and
  as wide as the widest
- [x] What is just below and just above the window is prepared while idle, so scrolling into
  it only copies pictures
- [x] A notice in the window when the file cannot be opened, and on the page when a page cannot be
  shown, saying why; a strip along the bottom, naming the page, while a page whose content is
  damaged is in the window; `(damaged)` in the window title when that page is the current one.
  The strip also says when a composite font of a page cannot name its characters, and when
  the page shown is the version before one that is cut off

**Script mode** (`minipdf -e "..."` or `--script FILE`, with or without a window)
- [x] `open`, `page`, `next`, `prev`, `first`, `last`, `scroll`, `zoom width`, `zoom page`,
  `zoom in`, `zoom out`, `key` (also with `Ctrl+` and `Shift+`, as in `key Ctrl+Plus`),
  `resize`, `wait`, `quit`
- [x] `save` a page as PNG or PPM, whole, at the size the window shows it or at a given DPI;
  `screenshot` the window. The PNG files are Flate-compressed, by a compressor written
  here: a Letter page of text at 100 dots per inch is 180 KB, a fifteenth of its pixels
- [x] `save PAGES FILE [DPI]`: a picture for each page of a range or a list (`save 10-14
  page.png 100`), one file a page, in one command. The page's number goes into the name
  before its ending, with as many digits as the document's last page has (`page-10.png`,
  or `page-010.png` in a document of 400 pages), so the files sort in the order of the
  pages; each name is printed with the page and the size of its picture. Each picture is
  the one that going to the page and saving it gives. The current page stays where it
  is, and it stops, with the pictures before written, at a page that cannot be shown
- [x] `info`, `dump`, `text`, `glyphs`, `timing`: print what was read from the file and the page;
  `dump` lists every text run and every shape (the box its path lies in, its colour, the
  lines and curves of the path, whether it is filled by the even-odd rule, and for a line
  how wide it is on the page and whether its corners are round or cut off),
  `glyphs` every glyph with its place, advance, font,
  code and text
- [x] `text PAGES`: the text of one page, a range or a list of them (`text 12`, `text
  10-14`, `text 1-3,7`), one after the other in the order given, as going to each page and
  asking for its text prints them; the current page stays where it is. It stops, with the
  pages before printed, at a page that cannot be shown
- [x] `find WORD`: every place in the document whose text has the word, whichever case its
  letters are in: the page, where on it the hit starts (as `glyphs` gives the place of a
  glyph), how long it is along its line, the size of its type and its text; then how many
  hits there are. Several words in quotes are found also where a line break lies between
  them, and a word where the page divides it with a hyphen at the end of a line
  (`compres-`, `sion`). It says how much text it could not search, and fails after
  printing the hits when a page cannot be shown
- [x] `extract PAGES FILE`: some of the pages as a PDF file of their own: one page, a range
  or a list of them (`12`, `10-14`, `1-3,7`), in the order given. With `--no-window` this
  is the way to take pages out of a file from the command line. Each page is copied as
  the file has it, with every object it uses (content, fonts and their programs, pictures,
  annotations), each once, the streams still packed as they were, and with what it
  inherited from the page tree written into it, so it shows in the new file what it shows
  in the old one, also what minipdf does not draw yet. The new file is a plain open file
  with a cross-reference table whatever the old one is: packed, locked or found by reading
  through it. It keeps the title and author. The command prints what it wrote and what it
  left out, does not write over the file that is open, and fails, writing nothing, on a
  page whose object cannot be read
- [x] `highlight PAGES TEXT FILE`: every place where the pages given have the text, found
  as `find` finds it, marked with a highlighter and saved into the PDF, so that any other
  viewer shows and lists it: a standard highlight annotation for each place, with the
  picture of it that a viewer draws (the colour multiplied into the page, so the text
  under it stays as dark as it was). FILE is the open file, byte for byte, with the
  highlights added after its end as an update, so everything else in the file stays as
  it is, also what minipdf does not read (bookmarks, forms), and a packed file gets a
  cross-reference stream and a locked one stays locked. FILE may be the open file itself.
  A place that is highlighted already is not marked twice, and the commands of one script
  that write the same file leave it with all their highlights. It prints the places and
  what it wrote, and fails, writing nothing, when the text is not on the pages, a page
  cannot be shown, or the file is damaged or locked against notes
- [x] `font NAME`: what was read from the program a font of the page embeds (its tables, code
  maps and problems, and the glyph of each code); `outlines NAME [N]`: the outlines of its
  glyphs, or of glyph N, as lines of `M`, `L`, `Q` and `Z` in the units of the font
- [x] A file that cannot be opened, or a page that cannot be shown, ends the script with the reason
  on standard error and exit status 1
- [x] `--help` lists the options, the keys and every script command with what it takes
  and prints, and says what is not shown yet; `--version` prints the version (1.0.0),
  which is set in one place, the `project()` line of `CMakeLists.txt`

**Test tools**
- [x] `tools/pdfwriter`: a PDF writer for tests (pages, standard fonts, positioned and wrapped text,
  rotation, crop boxes, nested page trees, raw operators, raw objects), plain or with
  Flate-compressed content, object streams and a cross-reference stream; the project's own
  Flate compressor (`src/base/deflate`: stored, fixed and dynamic blocks, which the viewer
  packs its PNG files with as well) and encoders for LZW, ASCII85,
  ASCIIHex, RunLength and the predictors (`tools/encoders`), for any stream in any combination
- [x] `mkpdf`: writes sample files (`hello`, `tour`, `book N`) and damaged ones (`broken KIND`:
  `shifted`, `truncated`, `notrailer`, `badpage`, `stub`, `badflate`, `badobjects`, `badxref`),
  each plain, with `--flate`, or with `--packed`
- [x] `mkpdf --lock 40` and `--lock 128`: any sample file locked with RC4 and an empty user
  password, plain or with `--flate`, `--filters` or `--packed`; `--password WORD` gives it a
  user password, so that it does not open. `pdfwriter` locks files (`Layout::lock`: both
  revisions, keys of 40 to 128 bits, both passwords, the dictionary in the trailer or as an
  object). `tests/crypt_vectors.h` has files that Ghostscript locked, and `ctest` has
  Ghostscript read the files `mkpdf` locks and lock files for minipdf to read
- [x] `mkpdf text`: one page that uses every text operator, the eight render modes, all 14
  standard fonts, four encodings and two ToUnicode maps; `mkpdf glyphs`: a chart of the built-in
  font. `pdfwriter` takes fonts of the caller's own making, with encodings, widths and maps
- [x] `mkpdf composite`: one page set in twelve composite fonts with CIDs numbered three ways,
  `/W` in both forms, maps as `bfchar`, `bfrange` and `bfrange` with arrays, ligatures,
  characters beyond U+FFFF, scripts the built-in font lacks, and running text justified with
  `TJ`; `broken nomap` and `broken badmap` take the maps away or damage one. `pdfwriter` writes
  composite fonts (`CompositeFont`)
- [x] `scripts/make_font_tables.py`: the font tables from Ghostscript, and `--check` to compare
- [x] `mkpdf cmaps`: one page with CMaps of one-, two- and four-byte codes, CMaps built on
  others, eight kinds of vertical column and a block of columns from right to left; `broken
  badcode` puts stray bytes into its strings and `broken badcmap` damages a CMap
- [x] `tests/compare_with_ghostscript.py`: every glyph's place, advance and text against
  Ghostscript's; `tests/word_spacing_with_ghostscript.py` and
  `tests/vertical_with_ghostscript.py`: word spacing in composite fonts, and where vertical
  glyphs are put, against what Ghostscript draws
- [x] `mkpdf --filters LIST`: the pages' content packed with any list of filters, such as `lzw`,
  `flate:png` or `a85,hex,lzw:tiff`; and three kinds of damage to such content (`broken
  shortdata`, `baddata`, `nodata`: cut short, overwritten part way, overwritten altogether)
- [x] `tools/ttfwriter`: a TrueType font writer for tests, from glyphs given point by point:
  both forms of `loca`, points written short or in full, parts with every kind of transform,
  code maps of formats 0, 4, 6 and 12, `post` with and without names; and `tools/samplefont`,
  a font of capitals, digits, small and accented letters made to use all of that. `pdfwriter`
  embeds font programs (`addFontFile`) and other objects a font refers to
- [x] `mkpdf truetype`: one page set in six embedded TrueType fonts, each matched to its glyphs
  by another rule; `mkpdf font`: the sample font as a `.ttf` file; `broken badfont`: the page
  with the glyph data of its first font overwritten half way
- [x] `tests/truetype_with_ghostscript.py`: every outline of the sample font against
  Ghostscript's own TrueType reader and against FreeType inside Ghostscript, and the outlines
  minipdf finds for the characters of a PDF that Ghostscript writes with the font in it
- [x] `mkpdf sizes`: one page in one embedded font from a 72 point heading down to 4 point
  footnotes, with raised footnote marks and one line that steps through every size
- [x] `tests/truetype_drawing_with_ghostscript.py`: the picture of every glyph of the sample
  font against Ghostscript filling the same outline, and of the lines of the sample page and
  of the page of sizes against Ghostscript's text; `tests/test_glyphdraw.cpp`: the drawing
  against what the outlines enclose, worked out point by point, at five sizes from 40 pixels
  to the em down to 5.6

- [x] `mkpdf shapes`: one page of filled paths: every path operator, holes and overlaps by the
  winding number, colours and paint order with text, shapes through `cm` and clipped by
  text, and bars, wedges and discs down to a twentieth of a point
- [x] `mkpdf evenodd`: one small page of the two fill rules: a star and rings of two and
  three circles, each filled once with `f` and once with `f*`
- [x] `mkpdf lines`: one page of lines: widths from 0 to 8 points, open and closed paths,
  corners from 60 degrees down to 8, outlines over fills, curves, colours, lines through
  `cm`, and lines thinner than a pixel
- [x] `mkpdf columns`: ten pages of an article set in columns. The first five are one page
  drawn in five orders (as it is read, line by line across the columns, from the bottom
  up, the right column first, in no order), whose text has to come out the same; the
  next three are set ragged, in three columns, and with a last column of three lines; the
  last two have a figure across both columns halfway down, drawn across the columns and
  with each column whole, and have to come out the same too.
  `pdfwriter` sets a page as lines with their places before it draws them (`Line`,
  `setArticle`, `inDrawOrder`), so that a test can draw a page in any order;
  `tests/test_reading.cpp` does, and also keeps lists, tables and blocks that are no
  columns as they are drawn
- [x] `mkpdf joins`: one small page of the three kinds of corner: open and closed paths, a
  rectangle with `B`, wide and thin lines, a corner too sharp for a point, a curve and a
  line through `cm`, each drawn with `0 j`, `1 j` and `2 j`
- [x] `mkpdf images`: one page of pictures in grey and in colour: 1 to 16 bits, at their
  size, smaller, larger and turned, packed with each filter, cut into strips, written
  into the content, clipped by text and with text over them, and turned round by
  `/Decode`. `pdfwriter` writes image XObjects (`Picture`, `Writer::addImage`,
  `Page::image`) with any filters and entries
- [x] `tests/images_with_ghostscript.py`: the images of that page against Ghostscript's
  picture of it, pixel by pixel where they are shown at their size or larger and by
  their mean where smaller; `tests/test_images.cpp`: the samples as numbers, the drawing
  as pixels, every kind of image that is not drawn, damaged data, inline images, the
  cache, and 3000 files damaged at random
- [x] `tests/shapes_with_ghostscript.py`: the shapes and lines of those four pages against
  Ghostscript's pictures of them, at two sizes: where each is, how much ink it has, and its
  pixels (all but the three shapes with text across them or clipped by text, and the lines
  of width 0); `tests/test_shapes.cpp` and `tests/test_lines.cpp`: the paths as numbers, and
  the drawing against areas worked out by hand, against the winding of the path, and
  against the distance from the path that a pen of the line's width reaches, point by point;
  and each kind of corner against what the sides of a triangle and a five-sided shape say
  the line around them covers, through four matrices

## Limits of what works now

- **Nearly untried on real files.** There are no PDF files on this machine, so everything has
  been tested on files from `mkpdf` and on data packed by zlib, Python, ImageMagick and
  Ghostscript, with Ghostscript reading the same files to compare. The only files from another
  program that have been opened are two that ImageMagick wrote, of one image each, a page
  of text that Ghostscript writes with the sample font embedded, and a few pages that
  Ghostscript writes and locks. Real files will mostly open
  and show their text, in their own TrueType fonts where they embed those and in the built-in
  font otherwise; what follows is what they will miss.
- **JPEG pictures are not drawn**, which is what most photographs in a file are, and
  neither are JPEG 2000, fax (CCITT) and JBIG2 ones, which is what most scans are: the
  filters DCT, JPX, CCITT and JBIG2 are not read. Such an image is left out, with nothing
  on the page to say so; `dump` counts it by its filter.
- **Only grey and red, green and blue.** Images in an `Indexed` colour space (a palette,
  which screenshots and drawings often have), in `DeviceCMYK`, `Lab`, `Separation` and
  `DeviceN` are left out and counted the same way. So are image masks (`/ImageMask`),
  which paint a colour through a bitmap, as some files draw their type or line art.
- **Masks of images are not applied.** An image with `/SMask` or `/Mask`, which say where
  it lets the page show through, is drawn whole, as a box: a logo with a soft edge or a
  cut-out picture covers what is behind it. `dump` counts those.
- **Profiles are not read.** A picture in `ICCBased`, `CalGray` or `CalRGB` has the colours
  its numbers would have as plain grey or red, green and blue.
- **Enlarged pictures are not smoothed, and their edges never are.** A picture shown
  larger than it is has its pixels as squares, also where the file asks for smoothing
  (`/Interpolate`); a low-resolution photograph looks coarser than in a viewer that
  smooths. A picture that is turned has a stepped edge. Shown smaller, a turned picture
  is a little softer than an upright one.
- **A large picture takes a moment.** Unpacking a picture and painting it is done on the
  main thread like the rest: a page that is one picture of 1700 by 2200 pixels takes
  about 80 ms to come up in a window of ordinary size, where a page of text takes 16.
  A picture of more than 64 MB of pixels is not kept and is unpacked again for every
  tile of its page; one of more than 256 MB is not drawn.
- **A damaged picture says so only in `dump`.** In the window its missing rows are grey,
  with no strip that says why. Rows near the damage can be wrong, since damaged bytes
  may unpack to something before they are found out.
- **An inline image that is packed ends at the first `EI` by itself**, which the packed
  bytes of a picture can hold by chance; the rest of the page is then misread. Where
  the data is not packed its length is known, and this cannot happen.
- **Images have been compared with Ghostscript on the project's own page only**, and the
  only images from another program that have been drawn are the two from ImageMagick.
- **Locked files open only with RC4 and an empty user password.** A file that needs a user
  password is refused, since there is nowhere to type one. So is a file encrypted with AES
  (`/V 4` and `/V 5`), which is what programs write since PDF 1.6, and one locked by another
  security handler than the standard one. Each says which it is. The owner password is not
  tried, so a file whose owner password is empty and whose user password is not stays shut.
- **The permissions of a locked file are not looked at.** `text` prints the text of a file
  that forbids copying.
- **A locked file that has lost its end cannot be read**, since part of its key is in the
  trailer. It says so where its encryption dictionary is still there; where that is lost too,
  the file opens and each page says that its content cannot be read.
- **Locked files have been read from two programs only**: the project's writer and
  Ghostscript 10.02, which leaves its XMP metadata unencrypted. Strings encrypted in
  places that only other programs use (outlines, annotations, form fields) are decrypted
  with their objects but have no reader yet.
- **A header more than 64 KB into the file is not found.** Such a file is refused as not a
  PDF file, however sound the rest of it is.
- **A stream without its end marker is called damaged.** ASCIIHex, ASCII85, RunLength and LZW
  data that stops without its end marker, or goes on after it, is used in full but the page is
  marked as damaged, since a cut leaves no other sign. Other viewers accept such data silently;
  how often sound files leave the marker out is not known here.
- **Overwritten RunLength data is not noticed by the filter.** Any bytes are valid run-length
  data, so a page packed that way and overwritten shows what the bytes happen to say, with the
  unknown operators listed by `dump`; only a wrong end is reported.
- **Only embedded TrueType fonts are drawn as themselves.** All other text is drawn with the
  built-in font: fonts the file does not embed, and embedded CFF and Type 1 programs, which
  are not read at all and which many files use. The
  built-in font has one design: Times and every other serif font come out sans serif, at the
  right widths.
- **The TrueType reader and the drawing have seen no font from elsewhere.** There is no font
  file on this machine, so they have had only fonts from the project's own writer, and those
  fonts as Ghostscript writes them into a PDF. Ghostscript's two readers agree with the
  reader on every outline of the sample font, and Ghostscript's picture of each glyph agrees
  with minipdf's, which is what says both are right; but a font from a real foundry or a real
  subsetter has not been tried, and neither has a large one. The sample font is bars and
  rings: the fine curves and thin strokes of a text face have not been drawn.
- **Glyphs are not fitted to the pixel grid.** They are drawn where their outlines are, with
  grey edges, and the instructions a font carries for fitting are not run. Small type is
  therefore softer than in a viewer that fits it, and a stem may be two grey columns where
  fitting would give one black one. Nothing is done about the lighter look of small type
  either (no gamma or weight correction). On the page of `mkpdf sizes` at 100 dots per inch,
  where a bar of the sample font is an eighth of a pixel thick for each point of size, text
  reads well down to 8 points and with effort at 7 and 6; at 5 and 4 points it is grey
  smudges (no pixel of the 4 point line is darker than 83% black).
- **The same letter looks different along a line of small type.** A glyph starts at the
  nearest quarter of a pixel to its place, so a letter has four pictures across: in the 8
  point line of that page the stem of a small letter, three quarters of a pixel wide, is one
  column of pixels at 75% black in two of them and two columns at 50% and 25% in the other
  two. The spacing is even in return. The weight is the same in all four; it is where the
  ink falls that differs, and exact coverage does not change that. Setting small glyphs on
  whole pixels was tried and not kept: at 8 points, where the letters of that line stand a
  whole 5 pixels apart, every letter then looks the same, but at 6 points, 3.75 pixels
  apart, the gaps come out uneven (4, 4, 4 and 3 pixels), and a letter whose stem falls
  across two columns is soft every time. Fitting the glyphs to the grid is the cure, and
  is planned.
- **Outlined text in a font program** is always drawn with pointed corners (to the usual limit
  of ten line widths) and never dashed: `j` is followed for lines along paths only, and `M`,
  `J` and `d` not at all. Outlined text in the built-in font has the round corners of its
  pen whatever `j` says.
- **A font dictionary written straight into a page's resources** is loaded again for each
  page, and the glyphs of its program are then rasterized again for each page too.
- **What the TrueType reader leaves out.** Instructions for fitting glyphs to pixels are not
  run. Code maps of formats 2, 8, 10, 13 and 14 are not read (2 is in older fonts for Chinese,
  Japanese and Korean; in a composite font no code map is needed). Vertical metrics, kerning
  and the other tables are not read, and the checksums of the tables are not checked. Of a
  font collection only the first font is read.
- **A damaged glyph shows only when it is used.** Glyphs are read on demand, so `dump` calls a
  program read whose glyph data is damaged further in; it counts the glyphs of the page that
  cannot be read, which the built-in font draws, and `outlines` says which they are and why.
  Glyph data that is overwritten but still reads as a glyph is drawn as the wrong shape
  without complaint.
- **The program's widths are not compared with the file's.** A PDF gives the widths of its
  fonts itself; where they differ from the advances in the program, nothing says so, and the
  glyphs are drawn at their own size and spaced as the file says.
- **ZapfDingbats is drawn as boxes.** Its widths, codes and characters are right, so the text
  takes its room and `text` prints the dingbats, but the built-in font has no shapes for them.
  The same goes for the rarer signs of the Symbol font (brackets in pieces, card suits, double
  arrows) and for every character outside the built-in font's 510: Cyrillic, Chinese and so on.
  `dump` counts them. (In an embedded TrueType font all of these are drawn, from the font.)
- **The widths are the URW fonts', not Adobe's.** The metrics of the 14 standard fonts come from
  the fonts Ghostscript uses in their place, which are meant to match Adobe's. Adobe's own
  metric files are not on this machine, so the two have not been compared.
- A page keeps at most 64 shapes made of text to clip to; what is drawn after more than that
  is not clipped.
- **Letter spacing made by moving letters is a judgement.** `Tc` spacing is exact. Letters moved
  one by one are taken as letter-spaced when at least five gaps in a row are alike; a shorter
  word spaced that way still comes out as single letters (`find` finds it all the same), and
  a row of single letters set evenly and less than an em apart (a line of variables, say)
  would be joined into a word.
- **Putting a line together from pieces is a judgement too.** Pieces drawn out of order are
  joined when they lie on one baseline no more than 0.8 of the type's height apart: two
  columns set closer than that would be read across, line by line. A raised or lowered
  figure drawn after its line is a line of its own. Where different text lies over text (a
  word struck through with other letters), nothing is joined.
- **The reading order is a judgement, and it gives up rather than guess.** Columns are seen
  only where a band of white an em wide runs between them and one side at least is running
  text: at least three lines that end flush at the right edge and a third of the side's
  lines, or, set ragged, five full lines and half of them. Columns of short lines,
  formulas or single long words give no such sign, and neither do columns closer together
  than an em. Such a page, and any part of a page with a band of white through it that
  was not taken for columns, stays in the order it is drawn in: right for most files, and
  wrong where the file draws that part out of order.
- **What the reading order gets wrong.** A table is read by rows only when it is drawn by
  rows; one whose cells are paragraphs is read column by column. Columns with something
  across them in the middle of the page are always read above it, both columns, and then
  below it: right for a wide figure whose text is set that way and for text that starts
  anew under a heading, wrong for a page whose left column runs on under the figure.
  Labels in the picture that stand within two lines of the text, or that start where its
  lines start, are read in the column they stand in. The pieces of a running head that
  stands close to the columns are read as the first lines of the columns under them. A
  list whose numbers stand out in front, drawn out of order, is not put right. Text at
  another angle than most of the page stays where it was drawn, and a page that is half
  upright and half sideways has only the larger half put in order. A page of more than
  20,000 pieces of text is left as it is drawn.
- **A wide figure with no line across the columns is not seen.** A figure is known to lie
  across the columns only by a line of it that does, which is nearly always its caption.
  One with nothing across them (a picture with a short caption set at the left, or with a
  caption under each half) is not seen, and the columns are read down past it: the left
  column to the foot of the page, then the right one, where the rest of such pages is
  read above the figure first. All that shows it is the gap it leaves in both columns,
  and two figures side by side leave the same gap.
- **A line that sticks out into a narrow gutter cuts the columns in two.** A line too long
  for its column that leaves less than an em of white before the next column counts as
  lying across both, and closer than 0.8 of the type's height it is joined to the line
  beside it as one line. What is above it is then read first, both columns, then that
  line, then what is below, where the page should be read down each column. In a layout
  whose gutter is little more than an em, a line a hair too long is enough.
- **Only made-up pages have been tried.** The reading order has been worked out on pages
  from `mkpdf` and the tests, set like articles; no article from a publisher or from TeX
  is on this machine. Their columns should be found, since they are set flush and a band
  of white runs between them, but what their figures, formulas, footnotes and marginal
  line numbers do to it has not been seen.
- **Search is one command of the script mode.** The window has no search yet: nothing to
  type a word into, no highlights, no next and previous hit. `find` reads every page of
  the document each time it is run, wherever the word is (about 1.3 seconds for the 3000
  pages of the sample book, 0.45 for 1000)
  and prints where a hit starts and how long it is along its line, not yet a box around
  it.
- **What search takes for the same letter.** Capitals and small letters of Latin, Greek and
  Cyrillic, from a table written here, one character for one: `ß` does not find `SS`, an
  accented letter does not find the plain one, and the case of other scripts is left as
  it is. The word is found inside longer words too, and there is no way yet to ask for
  whole words or for the exact case.
- **Search follows the extracted text.** A word is found however its line is drawn: letter
  by letter, in pieces out of order, or with its letters apart. Several words are found
  across a line break, and from the foot of one column to the head of the next, wherever
  the reading order is found; where it is not (see above), only where the page draws the
  second line straight after the first. Text in a font that does not say what its
  characters are cannot be found; `find` says how many characters that is.
- **A hyphen at the end of a line is taken both ways.** A word divided there is found by
  the word, and one written with a hyphen by its spelling (`well-known` where the line
  ends after `well-`). Nothing on the page tells the two apart, so `wellknown` finds
  that place as well, and `compres-sion` the divided word. A word divided between two
  pages is not found, since each page is searched by itself, and neither is one that
  the page divides without a hyphen. `text` prints a divided word as the page has it,
  in its two halves. The hit's text in `find` is the page's too: `compres- sion`.
- Text hidden by a clip, or drawn invisibly, is extracted like any other.
- **Pages taken out of a file are the pages and no more.** `extract` copies what the pages
  themselves refer to. What the document keeps about them elsewhere stays behind: the
  bookmarks, the named destinations, the page labels, the form that fields on the pages
  belong to, the structure for reading aloud, the document's metadata stream and its
  attached files. A link to a page that was not taken is left empty and leads nowhere
  (the command counts those), and so does a link by name.
- **The new file is not packed and not locked.** Its objects are written out plain, with a
  table, so pages from a file that kept its objects in object streams take more room than
  they did there; streams keep the packing they had. Pages from a locked file come out
  open, without its restrictions: the permissions are not looked at here either.
- **What a page names comes along, used or not.** The content of a page is not read for
  copying it, so a font or a picture in its resources is copied also when nothing on the
  page uses it. A file that gives every page the resources of the whole document gives
  every page taken from it all of them.
- **Damaged pages are copied as they are.** A page whose content is damaged is in the new
  file what it is in the old one, damage and all, and nothing says so when it is copied;
  the viewer says it of the copy as it does of the source. Only an object that is missing
  and a stream that the end of the file cuts off are counted. A page whose own object
  cannot be read cannot be copied at all, and then none of the pages asked for is.
- **Values are written anew.** The numbers, names and strings of the objects are written
  from what was read, not copied byte for byte: a number such as `.50` comes out as `0.5`,
  one with more than 14 significant digits is rounded to 14, and a string with bytes that
  are not printable is written in hexadecimal. They read as the same values. Stream data
  is copied byte for byte.
- **Highlights are written, not shown.** minipdf does not draw annotations yet, so the
  highlights `highlight` adds do not show in its own window or in the pictures `save`
  writes, only in other viewers; they have been seen in Ghostscript, the one other
  program on this machine that draws PDF, and in no viewer with a window.
- **One colour, whole hits, no way back.** The highlighter is yellow and cannot be
  chosen. What is marked is what `find` finds: the text anywhere, also inside a longer
  word, on every place of the pages given, with no way to pick one place among several
  or to give a place by its coordinates. There is no note to go with a highlight and no
  command that takes one off again; the file before the highlight is the new file cut off
  at its old length. Only an exact repeat is noticed: `page` after `page 12` is marked
  over it, and where two highlights overlap the colour lies twice.
- **How high a highlight is comes from the size of the type,** not from the shapes of the
  letters: from 0.22 of the size under the baseline to 0.78 above it, which is the line
  when lines are set solid. A tall accent or a deep tail can stand out of it, and lines
  set closer than their size get highlights that overlap.
- **Some files cannot be added to.** A file whose cross-reference data had to be rebuilt
  or corrected is refused, since an update names that data as what came before
  (`extract 1-N` of all its pages gives a sound file to mark, without its bookmarks). So
  is a file locked with the permission to add notes switched off, and a page that is
  written into the page tree and is no object of its own. A file locked in a way minipdf
  cannot open (AES) cannot be marked either.
- **A page's list of annotations is rewritten into the page.** Where the list was an
  object of its own, the page gets a copy with the highlights at its end and the old
  object stays in the file unused. The page's dictionary is written anew from its values
  like the objects of `extract`. The file's header still states the PDF version it
  stated, also below 1.4, the first with the blend mode the highlighter uses; viewers
  do not go by that.
- **Pictures of several pages are named by the command.** `save` with a list of pages
  puts the number where it does (before the ending of the name, after a hyphen); there
  is no way to say where else it should go, or how many digits it should have. A file
  that is already there under such a name is written over, as `save` always did.
- **PNG files are packed for pages, and slowly for large ones.** Every row is stored as
  it is, which is best for text and flat colour and poor for a page that is mostly a
  photograph or a blend (images are not drawn yet). A picture is compressed whole, in
  memory, at about 35 MB of pixels a second: 85 ms for a Letter page at 100 dots per
  inch, half a second at 300, and a picture at the limit of 200 million pixels takes a
  quarter of a minute and a few gigabytes. PPM files are still the pixels as they are.
- **Two words after `save` are read by the second.** `save A B` is a file and a DPI when
  B is a number, as it always was, and pages and a file otherwise; a picture of several
  pages cannot go to a file whose whole name is a number without a DPI after it.
- **One file, each page once.** A list cannot name a page twice, there is no way to say
  "to the last page" but its number, and pages of two files cannot be put into one.
- **Taken from the project's own files only.** `extract` has been tried on files from
  `mkpdf` and the tests, with Ghostscript reading what it writes. No file from another
  program has had pages taken from it, and no other viewer has read the result.
- **The predefined CMaps are not there.** Text in a font that names one of the CMaps for
  Chinese, Japanese or Korean encodings (`UniJIS-UCS2-H`, `90ms-RKSJ-H` and so on) is left
  out, and `dump` says so; such fonts are common in files from East Asia that do not embed
  their fonts. A CMap in the file that builds on one of them is read only for what it adds.
- **A code with no CID is not shown.** The standard would show the font's "not defined" glyph
  and move on by its width; minipdf, like Ghostscript and MuPDF, shows nothing and stays where
  it is. A page whose only text is such codes is reported as a page that cannot be shown.
- **Vertical text is upright glyphs in a column, and no more.** Glyphs that a real font turns
  or replaces for vertical writing (brackets, long vowel marks, Latin letters set sideways)
  need the font program's tables for vertical writing, which are not read. Where the font is
  not an embedded TrueType one, such text is a column of boxes, since the built-in font has
  no Chinese, Japanese or Korean.
- **A composite font without a usable `/ToUnicode` map has no text.** With an embedded
  TrueType program its glyphs are drawn, and `dump` warns that the text cannot be read or
  searched: the program's code maps are not asked what its glyphs are. Without such a program
  the glyphs show as boxes in the right places and the page is marked. A map given as the
  name `/Identity-H` in place of a stream, which some programs write, counts as unreadable.
- Every script outside the built-in font (Cyrillic, Chinese, Japanese, Korean, Arabic, ...)
  is drawn as boxes unless its font is an embedded TrueType one, though its text is extracted
  correctly from the map. A code that stands
  for several characters other than `fi` or `fl` (`ffi`, an accent written apart) is drawn as
  its first character in the room of all of them.
- Text in Type 3 fonts is left out.
- A TrueType font that names no encoding is taken to be in WinAnsi for its text; the code
  maps of an embedded program are read to find its glyphs, but not yet asked what characters
  its codes are. A subset whose codes were handed out in the order of use is drawn right, from
  its program, but without a `/ToUnicode` map its text comes out as the wrong letters (the
  second font of `mkpdf truetype` has such a map, and reads right).
  MacExpert glyphs (small capitals, old-style figures) have no characters to extract as.
- **Lines have one kind of end, one limit for pointed corners, and no dashes.** Round and
  square ends (`J`), another limit for pointed corners than ten line widths (`M`) and dashes
  (`d`) are read and not followed: such a line is drawn with its ends cut off where the path
  ends, its pointed corners cut off beyond ten widths, and solid, so a dotted rule comes out
  as a solid one. `dump` counts those lines under `not drawn`. A path of one point, which
  round ends would make a dot, shows nothing.
- **A round corner between very short pieces** is the slice of a disc on the outside of the
  bend, not the whole disc PDF's text describes. Where the pieces of a path are shorter
  than half the line width, the two differ on the inside of the bend and behind an end
  that is cut off. Ghostscript draws the slice as well.
- **Clipping paths are ignored** (`W`, `W*`), so a shape or line meant to be clipped shows
  whole. `dump` counts them.
- **The extended graphics state is not read** (`gs`): a line width, a dash pattern or a
  kind of corner set there (`/LJ`) is not seen, and such a line is drawn with what the
  content last set.
- **Thin lines are faint, not widened.** A line thinner than a pixel is painted as dark as
  its share of the pixels it crosses, so a 0.1 point rule at screen size is a pale grey
  line; some viewers draw every line at least a pixel wide. Only a width of 0 is taken to
  mean one pixel.
- **Colours of shapes are as plain as those of text.** Grey, RGB and CMYK by the number of
  components; colour spaces are not read, so a colour of an Indexed, Separation or Lab space
  comes out wrong. A shape filled with a pattern, or a line drawn with one, is left out and
  counted by `dump` (text in a pattern is still drawn in the colour before it); shadings
  (`sh`) are counted too. Nothing is transparent.
- **CMYK colours go by PDF's plain rule, not through a colour profile.** `k` and `K` turn
  CMYK into RGB as 1 - min(1, c + k) for each of the three, which is what the standard
  gives for a screen and what Ghostscript does when told to (`-dUseFastColor`). A viewer
  that manages colour takes CMYK through the profile of a printing press, and its
  colours are less pure: the dark blue of the sample pages, `1 0.7 0.1 0.5 k`, is
  #000066 here and #00305F in Ghostscript as it comes. No profile is read, of the file's
  or any other.
- **A faint seam where shapes of two colours meet.** Shapes that share an edge which falls
  inside a row or column of pixels each cover part of those pixels, and the paper shows
  through a little between them. Shapes of one colour are painted as one and have no
  such seam, but only where they follow one another in the paint order under one clip:
  two bars of one colour with a bar of another colour, or text, painted between them
  still have it, and so does a file that builds an area out of strips or tiles in
  changing colours (a blend drawn as many strips), at most zooms.
- **A curve has at most 128 straight pieces**, which keeps a quarter circle round up to about
  3000 pixels across; beyond that its corners begin to show.
- **Shapes and lines have only been compared with Ghostscript on the project's own four
  pages.** No file from another program with shapes in it has been drawn.
- Form XObjects are not drawn, and neither are the images listed above; `dump` counts
  them. A page with nothing else on it comes up empty, with no notice in the window.
- **Zoom is by the keyboard, in fixed steps, about the middle of the window.** There is no
  zooming with Ctrl and the wheel about the mouse, no actual size, no scale to type in,
  and nothing in the window says what the zoom is. Plain plus and minus do nothing, and a
  script has no command to scroll sideways but `key L` and `key H`.
- **The middle of the window is a guess at what is being read.** A line near the top of
  the window moves up and out of it when zooming in. And where the middle cannot be kept
  (zooming out at the first or last page, or wider than the document is) the window
  stops at the document's edge; the steps back in still return to where they began, but
  only if the window was not scrolled in between.
- **A resized window keeps its top, not its middle or its foot.** What is in the top row
  stays there. A window made narrower, with the pages fitted to it, keeps every line that
  was in it, moved up towards the top; one made wider, where the pages grow, loses what
  was in its lower part off the bottom, and a line that was being read there has to be
  scrolled back to. The current page is not worked out again after a resize: in a window
  made much lower it can be a page that is no longer in it, until the window is scrolled.
- **A stepped zoom does not follow the window.** After Ctrl+Plus and Ctrl+Minus the pages
  have the size of the fitted width again but are no longer fitted: resizing the window
  leaves them as they are until W or Ctrl+0.
- **Zoomed in, the viewer keeps more.** Tiles are kept for the window's width and a tile or
  two more: 40 MB of pictures for a window of 800 by 1000 where the fitted width has 16
  (the whole process 63 MB for 35), and 61 MB for 38 at 1920 by 1080. Nothing is prepared
  to the sides, so a move sideways draws the tiles it uncovers when it gets there.
- **Fonts and objects are kept until the file is closed.** The page pictures, the parsed
  pages, the unpacked object streams, the glyph cache and the pixels of images each have
  a limit; the fonts a
  document has loaded, each with its unpacked program, and the objects it has read have
  none. The sample book of 3000 pages stays at 35 MB scrolled from end to end, so it does
  not show what a long document with fonts of its own on many pages would cost.
- **Very large type differs by a hair between a tile and the whole page.** Type over 256
  pixels to the em is drawn directly, and from a tile's corner the same glyph comes out
  one level of 255 different in about one pixel in a million. `save` draws the page
  whole, so a saved picture can differ from the window by that much.
- **One wide page makes all the others small.** Fit width takes its scale from the widest
  page of the whole document, so that no page needs scrolling sideways: in a file of
  upright pages with one fold-out among them, the upright pages do not fill the window
  across. Fit page fits each page by itself, so there the pages of such a file are shown at
  different scales.
- **The zoom is not remembered** from one run to the next, and the title does not say which
  it is.
- **A tile of a page with many shapes costs much of the whole page's paths.** Each of the
  tiles a large page is drawn in walks the page's whole display list. A filled shape
  that reaches no pixel of the tile is passed over by the box around its points, but
  every line is made into its pieces to see how far it reaches, and shapes of one colour
  that touch one another are swept together as far as they go, also beyond the tile;
  only filling them is limited to the tile. A page of thousands of paths (a map, a plot)
  at a large size is therefore slow to come into view tile by tile, and the further it
  is zoomed in the more tiles it has. None of the sample pages is such a page.
- **Shapes of one colour that touch are swept together, which can cost more.** Hundreds
  of them in one row of pixels are one sweep with all their edges in it. Of the pages
  made to try it, three take less time than before (2000 strips that meet 3 ms for 11,
  10,000 squares that meet 16 ms for 19, 600 thin lines across each other 75 ms for
  106) and one a tenth more (3300 small rings set like text in outlines, 16 ms for 15);
  4900 squares that do not meet take what they did. No page from elsewhere has been
  tried.
- **Scrolling is by wheel and keys only.** There is no scroll bar, no dragging the page with
  the mouse, and nothing but the page number in the title says where in the document the
  window is. A key or a notch moves the window at once, in one step; nothing glides.
- **A page that comes into view unprepared holds up its frame.** Pages are drawn on the main
  thread, a tile of up to 1024 pixels each way at a time, the first time a pixel of the
  tile is in the window. The tiles below and above the window are drawn ahead when idle;
  after a jump, or when scrolling faster than tiles can be drawn, the frame waits: in a window of
  800 by 1000, 2 to 3 ms for a page of the sample book once its glyphs are in the cache
  and 16 ms before, and 62 ms for the dense page of `mkpdf text` the first time. Larger
  type takes longer to draw the first time: in a window 1920 wide the first view of that
  dense page takes about 130 ms.
- **One strip for several pages.** When more than one page in the window is damaged, the
  strip speaks of the current one, or else of the first, and the others are marked only
  when they get there.
- **No real screen, mouse or touchpad has been used with the window.** Keys and the wheel
  were tried under `xvfb-run` with `xdotool`, and the tests feed events to the window on
  SDL's driver without a display. How the wheel step feels in the hand, and what a touchpad
  really sends, is not known here.
- **A file that is cut off still lists the pages it lost.** Where the list of pages is in
  the part that arrived, each page after the cut has its place and says that its object is
  missing: half of the sample book of 20 pages opens with 17, ten that read exactly as in
  the whole book and seven that cannot be shown (the last four are counted as one, since
  their node of the tree is lost). A page whose content arrived in part but whose page
  object lies after the cut is one of those: the part that arrived is not shown.
- **A file cut off before its object streams does not open.** Where the pages' objects are
  packed in object streams near the end of the file, as `mkpdf --packed` writes them, a cut
  halfway leaves page content and no pages, and the file is refused (`no pages were found
  in the file`).
- **Changed line ends are only got over where nothing is compressed.** In a file with
  compressed streams, or any other binary data, a transfer in text mode has changed bytes
  of the data itself, which cannot be told from the others afterwards. Such a file opens,
  and each page shows what unpacks before the first changed byte or says that its content
  cannot be unpacked.
- **An update that `startxref` does not lead to is not seen at all.** Where the
  `startxref` at the end names the cross-reference section of the file as it was before an
  update, the file opens as it was before, with no warning: nothing looks for a newer
  section after the one named. The same happens to an update that is cut off when fewer
  than about two thousand bytes of it follow the end of the file as it was before, since
  the old `startxref` is then still found. The pages are the old ones, which is what a
  cut-off update goes back to anyway, but nothing says that an update was lost, and the
  objects of it that are whole are not used.
- **Half of a changed page is never shown.** Where a page was changed and its new version is
  cut off, the earlier version is shown whole and what arrived of the new one is not. Only
  a page goes back together with what it refers to, and only with its content: another
  object whose newest copy is whole but refers to one that is cut off (a font and its
  program) is used as it is.
- **Another object listed among the pages is shown as an empty page.** Where the page tree
  names an object of the file that is no page (a font, the document information), a page
  with nothing on it stands in that place, and nothing says it is not a page. Only the
  catalog and the nodes of the tree itself are known not to be pages.
- A damaged file whose streams hold a whole PDF file of their own (an attachment) and give their
  length by reference can have the attachment's objects taken for its own during repair.
- A stream whose `/Length` is wrong is cut short where its own data says `endstream` and then
  `endobj` or the header of an object (a PDF file kept inside it unpacked, or a page that
  prints PDF source), and at the first `endstream` in it when none of the first 64 is followed
  by the end of an object.

## Planned

### 1. Reading real files
- [ ] Form XObjects (`Do`), so text and shapes inside them appear
- [x] Locked files with an empty user password: RC4, revisions 2 and 3 of the standard
  security handler
- [ ] Encrypted files with AES (revisions 4 to 6 of the standard security handler), and a
  way to type a user password
- [x] Files as they arrive damaged: bytes before the header, wrong stream lengths, a page
  tree that loops, changed line ends, page boxes with their corners the other way round
- [x] A file that was changed at its end and then cut off: every object from its newest
  copy that is whole, and a changed page from its version before
- [ ] A cross-reference section that lies after the one `startxref` names (an update whose
  own `startxref` is lost, stale or cut off): found and used, or at least reported; today
  the file opens silently as it was before the update
- [ ] An object among the kids of the page tree that is no page (a font, the document
  information): passed over with a warning, where it is an empty page today

### 2. Shapes
- [x] Paths: `m l c v y h re`, filled by the non-zero rule (`f`, `F`, and the fill of `B`, `b`)
- [x] Filling by the even-odd rule (`f*`, and the fill of `B*`, `b*`)
- [x] Lines along paths (`S s`, and the outline of `B b B* b*`) at any width, with the
  default corners and ends
- [x] Line joins (`j`): miter, round and bevel
- [x] Shapes of one colour that meet, painted as one where they follow one another in the
  paint order, so that no pale line shows between them
- [ ] The seams that are left: between shapes of two colours that meet inside a pixel (an
  area built of strips in changing colours), and between shapes of one colour with
  something else painted between them
- [ ] Line caps, the miter limit and dashes (`J M d`) for lines along paths
- [ ] Clipping paths (`W`, `W*`)
- [x] CMYK colours with black in them (`k`, `K`) by PDF's rule, the black added to each
  of the three inks
- [ ] CMYK through a colour profile, as a viewer that manages colour shows it; today the
  colours are purer than there
- [ ] Colour spaces: DeviceGray/RGB/CMYK, CalGray/CalRGB/Lab, ICCBased (by component count),
  Indexed, Separation and DeviceN (through their tint transforms)
- [ ] Extended graphics state (`gs`): line settings, font, constant alpha
- [ ] Shadings (axial, radial, function-based), tiling patterns
- [ ] Transparency: blend modes, soft masks, transparency groups

### 3. Fonts
- [ ] Hinting: small TrueType glyphs fitted to the pixel grid by a fitting of the viewer's
  own, with stems and level bars moved onto whole pixels, so that a letter looks the same
  wherever it stands in a line, small type is sharper, and the spacing stays even. Put off
  for now; it is the larger of the two ways tried or weighed for the uneven small type
- [ ] Running the instructions a TrueType font carries for fitting, where it has them: a
  second way to the same end, and a larger one still
- [ ] Darker small type (gamma or weight correction), for sizes where no stem fills a pixel
- [ ] The characters of a symbolic TrueType font without a `/ToUnicode` map, from the code maps
  of its program
- [ ] CFF and Type 1 font programs (charstring interpreter)
- [ ] The predefined CMaps (the Adobe-Japan1, GB1, CNS1 and Korea1 code tables), which have to
  come from somewhere: they are not on this machine
- [ ] The characters of a composite font without a `/ToUnicode` map, from its font program or
  from its `/CIDSystemInfo` ordering (Adobe-Japan1 and the like)
- [ ] Type 3 fonts
- [ ] Vertical forms: the `-V` predefined CMaps, which pick a font's glyphs for vertical
  writing, and those glyphs' shapes from its program; turned brackets, long vowel marks and
  sideways Latin letters where the font is not embedded
- [ ] Shapes for Chinese, Japanese and Korean, Cyrillic and the other scripts drawn as boxes
  today: from the font program where the file embeds one. Where it does not, a font for them
  has to come from somewhere, and there is none on this machine
- [ ] Built-in font: shapes for the ZapfDingbats characters and the rest of Symbol, which are
  drawn as boxes today
- [ ] Built-in font: a serif form for Times
- [ ] Standard-font metrics compared with the Adobe AFM files themselves; kerning is not needed
- [ ] Line joins, caps, the miter limit and dashes (`j J M d`) for outlined text

### 4. Images
- [x] Image XObjects and inline images in grey and in red, green and blue: 1 to 16 bits
  per component, decode arrays, every filter that is read
- [ ] DCT (JPEG) decoding written by hand: baseline and progressive. Until then the
  photographs of most files are left out
- [ ] Images in the other colour spaces: `Indexed` first, which is a table to look up,
  then `DeviceCMYK` and the rest with the colour spaces above
- [ ] Image masks, colour-key masks and soft masks
- [ ] CCITT Group 3 and 4 fax decoding
- [ ] JBIG2 and JPEG 2000 decoding
- [x] Image scaling that stays sharp when zoomed in and smooth when zoomed out; an image cache
- [ ] Smoothing of enlarged pictures where the file asks for it (`/Interpolate`), and
  smoothed edges for pictures that are turned
- [ ] A mark on the page where an image is left out, and a strip for a damaged one, so
  that neither has to be looked for in `dump`
- [ ] Large pictures unpacked on a worker thread, and kept smaller than they are where
  they are shown smaller

### 5. Viewer
- [x] Continuous scrolling through the document, by wheel and keys
- [x] Fit width, with one scale for all pages of a document, and fit page
- [x] Zoom in and out in steps by the keyboard, about the middle of the window; scrolling
  sideways where pages are wider than the window
- [ ] Zoom by Ctrl and the wheel, about the mouse position where the keys zoom about the
  middle of the window
- [ ] A zoom indicator: the scale shown in the window, in the title until there is a status
  line, and whether it is the fitted width, the fitted page or a step from them
- [ ] Fitting again after stepping: steps that lead back to the size of the fitted width
  make it the fitted width again, so that it follows the window when it is resized; today
  only W or Ctrl+0 does that
- [x] A resized window keeps the line at its top where it is, also through the many sizes
  of a window that is dragged
- [ ] The current page worked out again after a resize: in a window made much lower it
  can be a page that is no longer in it, until the window is scrolled
- [ ] Actual size and a scale typed in; the zoom remembered
- [ ] Drag to pan; a scroll bar
- [ ] Go to a page by number; back and forward through visited positions
- [x] Search from a script: `find WORD` prints every hit in the document with its page and
  place
- [ ] Search in the window: find as you type, next and previous match, highlights,
  whole-document search in the background
- [x] Search finds a word that is divided with a hyphen at the end of a line
- [ ] Search for whole words and with the case kept; letters found whatever their accents;
  a word divided between two pages
- [x] Text extraction in reading order: columns, and lines drawn out of order
- [x] A figure across the columns in the middle of the page: both columns above it, the
  figure, both columns under it
- [ ] A wide figure with no line across the columns (a picture with a short caption set at
  the left, or a caption under each half): seen by the gap it leaves in both columns, and
  told from two figures side by side, which leave the same gap
- [ ] Narrow gutters: a line that sticks out of its column and leaves less than an em
  before the next one is read as a line of its column, not as lying across both, and is
  not joined to the line beside it; today it cuts the columns in two
- [x] Pages taken out of a file into a PDF file of their own, from a script (`extract`)
- [x] The text of several pages, and a picture of each, from one command (`text PAGES`,
  `save PAGES FILE`)
- [x] Text highlighted from a script and saved into the file as an annotation that other
  viewers show (`highlight`)
- [ ] Highlights shown by minipdf itself, in the window and in the pictures `save`
  writes: today the ones `highlight` writes show only in other viewers, and so do the
  ones other programs wrote
- [ ] Highlights of another colour, of whole words only or of one place among several;
  a note with a highlight; underline and strike-out; taking a highlight off again;
  highlighting in the window, by selecting the text
- [ ] A highlight as high as its font's own ascent and descent, where the font gives
  them; today it goes by the size of the type alone
- [ ] Highlights added to a file whose cross-reference data had to be rebuilt or
  corrected, by writing a whole new cross-reference section with them; today such a
  file is refused
- [ ] Single quotes in a script, for a phrase inside a shell's double quotes: only
  double quotes keep several words together today
- [ ] What a document keeps about its pages elsewhere, carried into such a file for the
  pages taken: bookmarks, named destinations, page labels and the form its fields belong
  to; a range that runs to the last page
- [ ] Text selection and copy; tables read by rows however they are drawn; reading order for
  text at more than one angle
- [ ] Outline (bookmarks) panel; page labels
- [ ] Links: jump within the document, show external targets
- [ ] Rotate the view; two-page and facing layouts; full screen and presentation mode
- [ ] Thumbnails
- [ ] Open by drag and drop and from a file prompt; reload when the file changes; remember the last
  page and zoom per file
- [ ] A status line with the page number and the zoom indicator; keyboard help
- [ ] Sharp output on high-density screens
- [ ] The other annotations shown: notes, the appearances of form fields and whatever
  else has an appearance stream (highlights have a line of their own above)
- [ ] Optional content (layers)

### 6. Speed
- [ ] Drawing on worker threads, with the visible page first; cancel work that is no longer needed
- [x] Page pictures in tiles, so that a page larger than the window, down or across, is
  drawn and kept only where the window is
- [ ] A page of many shapes in tiles: the pieces of its lines, and which of its shapes
  touch, worked out once for the page and not again for every tile
- [ ] A bound on the fonts a document keeps: every font of the pages visited stays loaded,
  with its unpacked program, until the file is closed, and so does every object read
- [ ] A memory budget for all caches
- [ ] Lazy page tree for documents with very many pages
- [x] Large files to time against (`mkpdf book N`) and a `timing` command that prints how long
  the file took to open and the page took to read and draw
- [ ] A benchmark run that fails when opening, paging or searching gets slower
- [ ] The first page sooner: of the 130 ms from the start of the program to the first
  page of a book in the window, 120 are SDL starting and the window opening, which a
  file of one page takes as well; what of that can be put off or left out is not known
- [ ] Search of a long document on worker threads, or its text kept between searches:
  `find` reads and puts together every page each time, on one thread
- [ ] Subpixel (LCD) text as an option

### 7. Test tools
- [ ] `pdfwriter`: shapes, AES encryption, to test each feature above as it is built
  (images it writes)
- [ ] `mkpdf broken` kinds for the damage that only unit tests make today: bytes before the
  header, wrong stream lengths, a page tree that loops, changed line ends, and an update
  that is cut off or has a stale `startxref`
- [ ] A TrueType font from another program to read: none is on this machine
- [ ] A PDF viewer with a window to open what minipdf writes (highlights, pages taken out
  of a file): only Ghostscript, which draws to a file, is on this machine
- [x] Compressed PNG output
- [ ] PNG output that needs less memory for a large picture (compressed row by row as
  it is drawn), and row filters where a page is mostly pictures
- [ ] Reference pictures for rendering tests, compared with a tolerance
- [ ] Tests that can run side by side: the comparisons of text with Ghostscript all write
  `ghostscript-glyphs.xml` in the build folder, so run together they can read each other's
  (under `ctest -j8` two to four of them fail, under `-j4` they have passed); the suite has
  to be run one test after another
- [ ] A quicker unit test run: it takes about two minutes, 70 seconds of them in
  `shapes_curves_agree_with_the_outline_point_by_point`, which tries 144 points in every
  pixel of 42 pictures where only the pixels along an edge need more than one. Under the
  sanitizer build (`build/asan`) the whole run was stopped after ten minutes without an
  end, so only groups of tests picked by name are run there today
- [ ] A sanitizer run of the window that can pass: LeakSanitizer reports 1032 bytes
  that libdbus keeps, which SDL calls as it starts, so every run that opens a window
  under `build/asan` ends with status 1 though nothing of minipdf's own is reported. A
  list of leaks to pass over, for that one, would let such runs be tests
- [ ] Pictures from real files to draw: manuals and scans from elsewhere, of which there
  are none on this machine; only the page of `mkpdf images` and two images from
  ImageMagick have been drawn
