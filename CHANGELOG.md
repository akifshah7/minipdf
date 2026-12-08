# Changelog

What changed, newest first. `FEATURES.md` has the full list of what works, what is known to be
wrong, and what is planned.

## Unreleased

The first working state, as of 2026-12-08: the viewer opens PDF files, plain, compressed or
damaged, shows their text in a built-in font, and turns pages. Nothing has been released or
tried on a PDF file from elsewhere yet.

### Added

**Viewer**
- A window (SDL2) showing one page fitted to it, refitted on resize; next, previous, first and
  last page by keyboard and mouse wheel; neighbouring pages prepared while idle.
- Text drawn at the positions, sizes, angles and colours the file gives, in a built-in font
  with regular, bold, slanted and fixed-pitch forms. All text operators, simple fonts with
  `/Widths` and `/Encoding`, and width tables for Helvetica, Times and Courier.
- Text extraction with spaces and line breaks put back.
- Script mode (`-e "..."`, `--script FILE`, `--no-window`): `open`, paging, `key`, `resize`,
  `save` (PNG or PPM), `screenshot`, `info`, `dump`, `text`, `timing`.

**Reading files**
- A hand-written lexer and parser; objects loaded on demand from a memory-mapped file;
  cross-reference tables with `/Prev` sections; page trees of any depth with inherited
  `/Resources`, `/MediaBox`, `/CropBox`, `/Rotate`; `/UserUnit`.
- Compressed files: Flate streams with PNG and TIFF predictors, cross-reference streams and
  object streams. The inflate code is written here; one stream may unpack to at most 256 MB.

**Damaged files**
- The cross-reference data is rebuilt by reading through the file, inside object streams too,
  when it is missing, unreadable or does not lead to the pages. Offsets that are off are
  corrected when an object is not where the table says.
- Files cut off before the end show the pages that are left. A page whose object is missing
  keeps its place. Damaged compressed content is shown as far as it unpacks, and the page is
  marked.
- A file that cannot be opened and a page that cannot be shown say why in the window. In script
  mode the reason goes to standard error and the exit status is 1.

**Test tools**
- `tools/pdfwriter`, a PDF writer for tests, with its own Flate compressor; `mkpdf` writes the
  sample files `hello`, `tour` and `book N`, plain, with `--flate` or with `--packed`, and
  eight kinds of damaged file (`broken KIND`).
- 115 unit tests and 25 end-to-end runs under `ctest`, among them 36,000 randomly damaged files
  that must neither crash nor hang; a sanitizer build (`-DMINIPDF_SANITIZE=ON`). The tests
  compare the Flate code with zlib where zlib is installed. That is the only use of zlib, and
  nothing in `minipdf` or `mkpdf` links it.
- `DESIGN.md`, `FEATURES.md` and this file.

### Known problems

- Not tried on a PDF file from elsewhere: the machine it was built on has none.
- The width tables for the standard fonts were typed in from memory and are unchecked.
- Accented letters and other characters outside the built-in font are drawn as boxes.
- Letter-spaced text is extracted with a space between every letter.
- No LZW, ASCII85, ASCIIHex or RunLength filters, and no encrypted files; these are refused
  with a message naming the cause.
- Shapes, images, form XObjects, embedded fonts and text in Type 0 and Type 3 fonts are not
  drawn.
