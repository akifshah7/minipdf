# What is on this machine

Nothing can be downloaded, so this is the full list. These are options, not decisions.

- g++ 13 (C++17 and C++20), CMake 3.28, Ninja, Make, pkg-config, gdb
- SDL2 2.30 (the C library, `pkg-config sdl2`): windows, mouse and keyboard events, putting pixels on screen
- Xlib headers, if SDL2 is not wanted
- zlib is installed (`-lz`), but the Flate code in this project is written by hand
- No test library, no image library, no font library and no fonts to load: text on screen is drawn from a font kept in the code
- Ghostscript 10.02 (`gs`) is installed, with the URW fonts that stand in for the 14 standard PDF fonts. It is a test-only oracle: the tests and the scripts that make test data and tables may run it to compare against (its filters, its text positions and extraction, its font metrics), and nothing in `minipdf` or `mkpdf` may link or call it
- No Evince, poppler, mupdf or other PDF viewer to compare against, and no PDF files

For trying the program without a real screen: `xvfb-run`, `xdotool` (mouse and keys), `xwd` and ImageMagick `convert` (screenshots).

The PDF parsing, the decompression, the font reading, the drawing of pages and everything else that is the point of the program is written by hand; there are no PDF files on the machine either, so test files are written by the project's own tools.
