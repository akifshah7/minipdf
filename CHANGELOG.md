# Changelog

What changed, newest first. `FEATURES.md` has the full list of what works, what is known to be
wrong, and what is planned.

## Unreleased

The first working state, as of 2026-12-09: the viewer opens PDF files, plain, compressed or
damaged, shows their text in a built-in font, and turns pages. Nothing has been released, and
the only PDF files from elsewhere it has been tried on are two small ones from ImageMagick.

### Added

**Viewer**
- A window (SDL2) showing one page fitted to it, refitted on resize; next, previous, first and
  last page by keyboard and mouse wheel; neighbouring pages prepared while idle.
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
  whether spaced with `Tc` or by moving each letter.
- Script mode (`-e "..."`, `--script FILE`, `--no-window`): `open`, paging, `key`, `resize`,
  `save` (PNG or PPM), `screenshot`, `info`, `dump`, `text`, `glyphs`, `timing`.

**Reading files**
- A hand-written lexer and parser; objects loaded on demand from a memory-mapped file;
  cross-reference tables with `/Prev` sections; page trees of any depth with inherited
  `/Resources`, `/MediaBox`, `/CropBox`, `/Rotate`; `/UserUnit`.
- Compressed files: Flate streams with PNG and TIFF predictors, cross-reference streams and
  object streams. The inflate code is written here; one stream may unpack to at most 256 MB.
- The other stream filters: LZW (with `/EarlyChange`), ASCII85, ASCIIHex and RunLength, by
  their full or short names, alone or several in a list, with PNG and TIFF predictors after
  Flate and LZW. The TIFF predictor now also reads samples of 1, 2 and 4 bits.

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
- `mkpdf text` writes a page of everything text can do and `mkpdf glyphs` a chart of the
  built-in font; `pdfwriter` takes fonts of the caller's own making, with encodings, widths and
  ToUnicode maps.
- `mkpdf composite` writes a page set in composite fonts, and `broken nomap` and `broken
  badmap` the same page with the maps gone or one of them damaged; `pdfwriter` writes composite
  fonts.
- `mkpdf cmaps` writes a page of those CMaps and of vertical writing, `broken badcode` the same
  page with stray bytes in its strings, and `broken badcmap` with a damaged CMap.
- `tests/word_spacing_with_ghostscript.py` checks against Ghostscript's drawing that word
  spacing leaves two-byte codes alone, and `tests/vertical_with_ghostscript.py` that a glyph
  written down the page hangs from the text position as its metrics say.
- Where Ghostscript and Python are installed, `ctest` compares the place, advance and text of
  every glyph of the sample pages with Ghostscript's (`tests/compare_with_ghostscript.py`; they
  agree to 0.01 pt) and checks the font tables in the source against Ghostscript's fonts. On
  the page with stray bytes in its strings the two pass over the same 30 places and agree on
  all 1413 glyphs of the page.
- 163 unit tests and 101 end-to-end runs under `ctest`, among them 80,000 randomly damaged files
  that must neither crash nor hang; a sanitizer build (`-DMINIPDF_SANITIZE=ON`). The tests
  compare the Flate code with zlib where zlib is installed. That is the only use of zlib, and
  nothing in `minipdf` or `mkpdf` links it.
- The other filters and the predictors are checked against data that the project's writer did
  not make (`tests/filter_vectors.h`): ASCII85 from Python, LZW and RunLength in two PDF files
  written by ImageMagick, and every filter, both settings of `/EarlyChange` and every predictor
  at every sample size from Ghostscript. Where Ghostscript is installed, 12 of the end-to-end
  runs have it read the files `mkpdf --filters` writes. Nothing else uses Ghostscript.
- `DESIGN.md`, `FEATURES.md` and this file.

### Changed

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

### Known problems

- Hardly tried on PDF files from elsewhere: the machine it was built on has none but the two
  from ImageMagick.
- The metrics of the standard fonts are those of the URW fonts in Ghostscript, which are meant
  to equal Adobe's; they have not been compared with Adobe's own files.
- All text is drawn in the built-in font's one sans-serif design. ZapfDingbats, the rarer
  Symbol signs and characters outside the font's 510 are drawn as boxes; that includes every
  script but Latin and Greek, which composite fonts are mostly used for. Their text is still
  extracted.
- The predefined CMaps of Chinese, Japanese and Korean encodings are not there: text in a
  font that names one is left out. A composite font without a usable `/ToUnicode` map shows
  boxes and gives no text, since font programs are not read.
- A code that its CMap gives no CID shows nothing and takes no room, as in Ghostscript and
  MuPDF; the standard would have the font's "not defined" glyph there.
- Vertical text is upright glyphs in a column: the forms a font keeps for vertical writing
  need its program.
- Ghostscript's text output, which the glyph comparison reads, is wrong in three places for
  composite fonts: it reports widths that are not there where a code stands for several UTF-16
  units, it gives CIDs above about 43,000 no width when the font is not embedded, and it adds
  word spacing after the two-byte code 0x0020. The first two are covered by unit tests only;
  the third is checked against what Ghostscript draws.
- Letter spacing made by moving single letters is recognised from five alike gaps on; shorter
  words spaced that way still come out as single letters.
- No encrypted files and none of the filters that only images use (DCT, CCITT, JBIG2, JPX);
  these are refused with a message naming the cause.
- A stream that leaves out its end marker is marked as damaged though all of it is shown, and
  overwritten RunLength data is not noticed by the filter itself.
- Shapes, images, form XObjects, embedded fonts and text in Type 3 fonts are not drawn.
