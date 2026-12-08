# Features

What works today (ticked), what is known to be wrong or missing in it, and everything planned
(unticked), roughly in the order it will be built. `CHANGELOG.md` has the history.

## Works now

**Opening files**
- [x] PDF files with a cross-reference table or, as newer ones have (PDF 1.5), a cross-reference
  stream, or both in one file; files updated in place (`/Prev` sections); files with bytes before
  the `%PDF` header
- [x] Flate-compressed streams (inflate written here), with PNG and TIFF predictors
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

**Text**
- [x] All text operators: `Tf Td TD Tm T* Tj TJ ' " Tc Tw Tz TL Ts Tr`, with `q Q cm`
- [x] Fill colour from `g rg k` and `sc scn` (grey, RGB, CMYK by number of components)
- [x] Simple fonts (Type 1 and TrueType dictionaries): `/Widths`, `/FirstChar`, `/MissingWidth`,
  `/Encoding` by name or with `/Differences`; Standard, WinAnsi and MacRoman encodings
- [x] Width tables for Helvetica, Times and Courier in their weights and slants
- [x] A built-in font with all printable ASCII plus dashes, bullet, ellipsis, degree, fi and fl, in
  regular, bold, slanted and fixed-pitch forms, drawn at any size and angle
- [x] Text extraction in drawing order, with spaces and line breaks put back

**Viewer**
- [x] A window showing one page fitted to the window; the page is refitted when the window is
  resized
- [x] Next and previous page, first and last page, by keyboard and mouse wheel
- [x] Neighbouring pages are prepared while idle
- [x] A notice in the window when the file cannot be opened, and on the page when a page cannot be
  shown, saying why; a strip along the bottom when a page's content is damaged; the same in the
  window title

**Script mode** (`minipdf -e "..."` or `--script FILE`, with or without a window)
- [x] `open`, `page`, `next`, `prev`, `first`, `last`, `key`, `resize`, `wait`, `quit`
- [x] `save` a page as PNG or PPM, as shown or at a given DPI; `screenshot` the window
- [x] `info`, `dump`, `text`, `timing`: print what was read from the file and the page
- [x] A file that cannot be opened, or a page that cannot be shown, ends the script with the reason
  on standard error and exit status 1

**Test tools**
- [x] `tools/pdfwriter`: a PDF writer for tests (pages, standard fonts, positioned and wrapped text,
  rotation, crop boxes, nested page trees, raw operators, raw objects), plain or with
  Flate-compressed content, object streams and a cross-reference stream; its own Flate
  compressor (`tools/deflate`: stored, fixed and dynamic blocks)
- [x] `mkpdf`: writes sample files (`hello`, `tour`, `book N`) and damaged ones (`broken KIND`:
  `shifted`, `truncated`, `notrailer`, `badpage`, `stub`, `badflate`, `badobjects`, `badxref`),
  each plain, with `--flate`, or with `--packed`

## Limits of what works now

- **Untried on real files.** Compressed files open now, but there are no PDF files on this
  machine, so everything has been tested on files from `mkpdf` and on data packed by zlib. Real
  files will mostly open and show their text in the built-in font; what follows is what they
  will miss.
- **No LZW or ASCII85 yet.** Flate is the only filter. A stream packed with LZW, ASCII85,
  ASCIIHex or RunLength is refused with a message naming the filter, and so is an encrypted
  file. A page whose content is packed that way cannot be shown.
- All text is drawn with the built-in font, whatever font the file names or embeds.
- **Accented letters come out as boxes**, in the window and in saved pictures, and so does every
  other character outside the built-in font: symbols, Greek, anything beyond ASCII apart from
  dashes, quotation marks (drawn straight), bullet, ellipsis, degree, fi and fl. `text` still
  prints the right characters.
- **Letter-spaced text is extracted with a space between every letter.** `text` puts a space
  wherever the gap between two letters is more than 0.2 of the font size, without looking at how
  the rest of the line is spaced. A heading set with `3 Tc` at 12 points, or spaced out letter
  by letter in a `TJ`, comes out as `S p a c e d h e a d i n g`, with the real word gaps lost.
  Search will be built on the same text, so it would miss such headings.
- Text is extracted in the order the file draws it, which need not be reading order (columns,
  tables).
- Text in composite (Type 0) and Type 3 fonts is left out.
- Shapes, images and form XObjects are not drawn; `dump` counts them. A page with nothing else on
  it comes up empty, with no notice in the window.
- A damaged file whose streams hold a whole PDF file of their own (an attachment) and give their
  length by reference can have the attachment's objects taken for its own during repair.
- **The standard-font width tables were typed in from memory** of the Adobe metrics for
  Helvetica, Times and Courier and have not been checked against anything: there are no font
  metric files on this machine. They decide where text goes when a file leaves out `/Widths`,
  as files using the standard 14 fonts may, so a wrong number shifts the letters after it on
  that line (see DESIGN.md).

## Planned

### 1. Reading real files
- [ ] ASCIIHex, ASCII85, RunLength and LZW filters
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
- [ ] TrueType outlines (glyf, loca, cmap, hmtx), including symbolic fonts
- [ ] CFF and Type 1 font programs (charstring interpreter)
- [ ] Composite fonts: Type 0 with CID fonts, CMaps, Identity-H/V, `/W` widths, vertical writing
- [ ] `ToUnicode` CMaps for extraction and search
- [ ] Type 3 fonts
- [ ] Built-in font: accented Latin letters, common symbols, Greek; the Symbol and ZapfDingbats
  encodings; a serif form for Times
- [ ] Standard-font metrics checked against the Adobe AFM files; kerning is not needed
- [ ] Text extraction that judges gaps against the spacing of the line, so letter-spaced text
  comes out as words
- [ ] Text render modes: stroked text, text as clipping path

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
- [ ] `pdfwriter`: shapes, images, embedded fonts, encryption, the other filters, to test each
  feature above as it is built
- [ ] Compressed PNG output (the pictures are stored uncompressed today)
- [ ] Reference pictures for rendering tests, compared with a tolerance
