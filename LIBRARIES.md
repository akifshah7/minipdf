# What is on this machine

Nothing can be downloaded, so this is the full list. These are options, not decisions.

- g++ 13 (C++17 and C++20), CMake 3.28, Ninja, Make, pkg-config, gdb
- SDL2 2.30 (the C library, `pkg-config sdl2`): windows, mouse and keyboard events, putting pixels on screen
- Xlib headers, if SDL2 is not wanted
- zlib is installed (`-lz`), but the Flate code in this project is written by hand
- No test library, no image library, no font library and no fonts to load: text on screen is drawn from a font kept in the code
- No Evince, poppler, mupdf, Ghostscript or other PDF program to compare against, and no PDF files

For trying the program without a real screen: `xvfb-run`, `xdotool` (mouse and keys), `xwd` and ImageMagick `convert` (screenshots).

The PDF parsing, the decompression, the font reading, the drawing of pages and everything else that is the point of the program is written by hand; there are no PDF files on the machine either, so test files are written by the project's own tools.
