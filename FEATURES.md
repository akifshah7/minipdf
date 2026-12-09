# Features

What works today (ticked), what is known to be wrong or missing in it, and everything planned
(unticked), roughly in the order it will be built. `CHANGELOG.md` has the history.

## Works now

**Opening files**
- [x] PDF files with a cross-reference table or, as newer ones have (PDF 1.5), a cross-reference
  stream, or both in one file; files updated in place (`/Prev` sections); files with bytes before
  the `%PDF` header
- [x] Flate-compressed streams (inflate written here)
- [x] The older filters: LZW (with `/EarlyChange`), ASCII85, ASCIIHex and RunLength, by their full
  or short names, alone or several in a list, around page content, object streams and
  cross-reference streams alike
- [x] PNG and TIFF predictors after Flate and LZW, for samples of 1, 2, 4, 8 and 16 bits
- [x] Objects packed in object streams
- [x] Objects loaded on demand from a memory-mapped file
- [x] Page trees of any depth, with inherited `/Resources`, `/MediaBox`, `/CropBox` and `/Rotate`
- [x] `/CropBox`, `/Rotate` (0, 90, 180, 270) and `/UserUnit`
- [x] Stream lengths given directly or by reference, with recovery when the length is wrong
- [x] Clear messages for what cannot be opened yet (see the limits below)

**Damaged files**
- [x] The cross-reference data is rebuilt by reading through the file when it is missing, cannot be
  read or unpacked, has no trailer, or does not lead to the pages; the catalog is found by its
  type when no trailer names it. Object streams are opened and the objects inside taken along
- [x] Offsets in the table that are off are corrected the first time an object is not where the
  table says
- [x] Files cut off before the end: the pages that are still there are shown, also when the list of
  pages itself is lost; a page cut off part way shows what is left of it
- [x] A page whose object or content is missing keeps its place and says why it is empty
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
  CMYK by number of components); line width from `w`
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
- [x] Text extraction in drawing order, with spaces and line breaks put back; letter-spaced text
  comes out as words, whether it is spaced with `Tc` or by moving each letter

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

**Viewer**
- [x] A window showing one page fitted to the window; the page is refitted when the window is
  resized
- [x] Next and previous page, first and last page, by keyboard and mouse wheel
- [x] Neighbouring pages are prepared while idle
- [x] A notice in the window when the file cannot be opened, and on the page when a page cannot be
  shown, saying why; a strip along the bottom when a page's content is damaged; the same in the
  window title. The strip also says when a composite font of the page cannot name its characters

**Script mode** (`minipdf -e "..."` or `--script FILE`, with or without a window)
- [x] `open`, `page`, `next`, `prev`, `first`, `last`, `key`, `resize`, `wait`, `quit`
- [x] `save` a page as PNG or PPM, as shown or at a given DPI; `screenshot` the window
- [x] `info`, `dump`, `text`, `glyphs`, `timing`: print what was read from the file and the page;
  `glyphs` lists every glyph with its place, advance, font, code and text
- [x] `font NAME`: what was read from the program a font of the page embeds (its tables, code
  maps and problems, and the glyph of each code); `outlines NAME [N]`: the outlines of its
  glyphs, or of glyph N, as lines of `M`, `L`, `Q` and `Z` in the units of the font
- [x] A file that cannot be opened, or a page that cannot be shown, ends the script with the reason
  on standard error and exit status 1

**Test tools**
- [x] `tools/pdfwriter`: a PDF writer for tests (pages, standard fonts, positioned and wrapped text,
  rotation, crop boxes, nested page trees, raw operators, raw objects), plain or with
  Flate-compressed content, object streams and a cross-reference stream; its own Flate
  compressor (`tools/deflate`: stored, fixed and dynamic blocks) and encoders for LZW, ASCII85,
  ASCIIHex, RunLength and the predictors (`tools/encoders`), for any stream in any combination
- [x] `mkpdf`: writes sample files (`hello`, `tour`, `book N`) and damaged ones (`broken KIND`:
  `shifted`, `truncated`, `notrailer`, `badpage`, `stub`, `badflate`, `badobjects`, `badxref`),
  each plain, with `--flate`, or with `--packed`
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

## Limits of what works now

- **Nearly untried on real files.** There are no PDF files on this machine, so everything has
  been tested on files from `mkpdf` and on data packed by zlib, Python, ImageMagick and
  Ghostscript, with Ghostscript reading the same files to compare. The only files from another
  program that have been opened are two that ImageMagick wrote, of one image each, and a page
  of text that Ghostscript writes with the sample font embedded. Real files will mostly open
  and show their text, in their own TrueType fonts where they embed those and in the built-in
  font otherwise; what follows is what they will miss.
- **Encrypted files and the image filters are refused.** DCT (JPEG), CCITT, JBIG2 and JPX
  streams are refused with a message naming the filter, and so is an encrypted file. Those four
  only pack images, which are not drawn yet either.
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
  of ten line widths) and never dashed: the operators `j`, `M`, `J` and `d` are not read.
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
- Only text is clipped by text used as a clipping shape, since nothing else is drawn yet, and
  a page keeps at most 64 such shapes.
- **Letter spacing made by moving letters is a judgement.** `Tc` spacing is exact. Letters moved
  one by one are taken as letter-spaced when at least five gaps in a row are alike; a shorter
  word spaced that way still comes out as single letters, and a row of single letters set
  evenly and less than an em apart (a line of variables, say) would be joined into a word.
- Text is extracted in the order the file draws it, which need not be reading order (columns,
  tables). Text hidden by a clip, or drawn invisibly, is extracted like any other.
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
- Shapes, images and form XObjects are not drawn; `dump` counts them. A page with nothing else on
  it comes up empty, with no notice in the window.
- A damaged file whose streams hold a whole PDF file of their own (an attachment) and give their
  length by reference can have the attachment's objects taken for its own during repair.

## Planned

### 1. Reading real files
- [ ] Form XObjects (`Do`), so text and shapes inside them appear
- [ ] Encrypted files: the standard security handler (RC4 and AES), empty and user passwords

### 2. Shapes
- [ ] Paths: `m l c v y h re`, filling with both fill rules, stroking with widths, joins, caps,
  miter limit and dashes
- [ ] Clipping paths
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
- [ ] Image XObjects and inline images: 1 to 16 bits per component, all colour spaces above, decode
  arrays, image masks, colour-key masks, soft masks
- [ ] DCT (JPEG) decoding written by hand: baseline and progressive
- [ ] CCITT Group 3 and 4 fax decoding
- [ ] JBIG2 and JPEG 2000 decoding
- [ ] Image scaling that stays sharp when zoomed in and smooth when zoomed out; an image cache

### 5. Viewer
- [ ] Zoom in and out, fit width, fit page, actual size; zoom about the mouse position
- [ ] Scrolling within a page and continuous scrolling through the document; drag to pan
- [ ] Go to a page by number; back and forward through visited positions
- [ ] Search: find as you type, next and previous match, highlights, whole-document search in the
  background
- [ ] Text selection and copy; text extraction in reading order (columns, tables)
- [ ] Outline (bookmarks) panel; page labels
- [ ] Links: jump within the document, show external targets
- [ ] Rotate the view; two-page and facing layouts; full screen and presentation mode
- [ ] Thumbnails
- [ ] Open by drag and drop and from a file prompt; reload when the file changes; remember the last
  page and zoom per file
- [ ] A status line with page number and zoom; keyboard help
- [ ] Sharp output on high-density screens
- [ ] Annotations: show existing highlights, notes and form field appearances
- [ ] Optional content (layers)

### 6. Speed
- [ ] Drawing on worker threads, with the visible page first; cancel work that is no longer needed
- [ ] Tiled page pictures for large zoom levels; a memory budget for all caches
- [ ] Lazy page tree for documents with very many pages
- [x] Large files to time against (`mkpdf book N`) and a `timing` command that prints how long
  the file took to open and the page took to read and draw
- [ ] A benchmark run that fails when opening or paging gets slower
- [ ] Subpixel (LCD) text as an option

### 7. Test tools
- [ ] `pdfwriter`: shapes, images, encryption, to test each feature above as it is built
- [ ] A TrueType font from another program to read: none is on this machine
- [ ] Compressed PNG output (the pictures are stored uncompressed today)
- [ ] Reference pictures for rendering tests, compared with a tolerance
