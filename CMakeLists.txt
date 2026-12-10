cmake_minimum_required(VERSION 3.20)
project(minipdf VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# -pipe keeps the compiler from writing temporary files outside the build folder.
add_compile_options(-Wall -Wextra -pipe)

# For checking memory errors: cmake -S . -B build/asan -G Ninja -DMINIPDF_SANITIZE=ON
option(MINIPDF_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(MINIPDF_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)

# Everything except the window: parsing, fonts, drawing, viewer state.
add_library(minipdf_core STATIC
  src/base/deflate.cpp
  src/base/file.cpp
  src/base/inflate.cpp
  src/base/md5.cpp
  src/base/rc4.cpp
  src/font/builtin.cpp
  src/font/glyphnames.cpp
  src/font/metrics.cpp
  src/font/truetype.cpp
  src/pdf/cmap.cpp
  src/pdf/content.cpp
  src/pdf/crypt.cpp
  src/pdf/document.cpp
  src/pdf/encoding.cpp
  src/pdf/extract.cpp
  src/pdf/filters.cpp
  src/pdf/font.cpp
  src/pdf/highlight.cpp
  src/pdf/image.cpp
  src/pdf/lexer.cpp
  src/pdf/object.cpp
  src/pdf/parser.cpp
  src/pdf/repair.cpp
  src/pdf/search.cpp
  src/pdf/text.cpp
  src/pdf/write.cpp
  src/render/flatten.cpp
  src/render/glyphcache.cpp
  src/render/imagecache.cpp
  src/render/pixmap.cpp
  src/render/raster.cpp
  src/render/renderer.cpp
  src/render/stroke.cpp
  src/view/viewer.cpp
)
target_include_directories(minipdf_core PUBLIC src)

# The window and the script mode, kept apart from main() so tests can use them.
add_library(minipdf_app STATIC
  src/app/report.cpp
  src/app/script.cpp
  src/app/window.cpp
)
target_link_libraries(minipdf_app PUBLIC minipdf_core PkgConfig::SDL2)

add_executable(minipdf src/app/main.cpp)
target_link_libraries(minipdf PRIVATE minipdf_app)
# What --version and --help say: the version of the project() line above.
target_compile_definitions(minipdf PRIVATE MINIPDF_VERSION="${PROJECT_VERSION}")

# Test tools: a PDF writer and a program that writes sample files with it.
add_library(pdfwriter STATIC tools/pdfwriter.cpp tools/encoders.cpp tools/ttfwriter.cpp
  tools/samplefont.cpp)
target_include_directories(pdfwriter PUBLIC tools)
target_link_libraries(pdfwriter PUBLIC minipdf_core)

add_executable(mkpdf tools/mkpdf.cpp)
target_link_libraries(mkpdf PRIVATE pdfwriter)

enable_testing()
add_executable(minipdf_tests
  tests/main.cpp
  tests/test_lexer.cpp
  tests/test_document.cpp
  tests/test_content.cpp
  tests/test_render.cpp
  tests/test_viewer.cpp
  tests/test_robust.cpp
  tests/test_repair.cpp
  tests/test_flate.cpp
  tests/test_filters.cpp
  tests/test_text.cpp
  tests/test_composite.cpp
  tests/test_packed.cpp
  tests/test_truetype.cpp
  tests/test_glyphdraw.cpp
  tests/test_images.cpp
  tests/test_shapes.cpp
  tests/test_lines.cpp
  tests/test_search.cpp
  tests/test_reading.cpp
  tests/test_crypt.cpp
  tests/test_extract.cpp
  tests/test_highlight.cpp
)
target_link_libraries(minipdf_tests PRIVATE minipdf_app pdfwriter)
# The Flate code is all written here. Where zlib is installed, the tests also
# check it against zlib in both directions; nothing else uses zlib.
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
  target_link_libraries(minipdf_tests PRIVATE ZLIB::ZLIB)
  target_compile_definitions(minipdf_tests PRIVATE MINIPDF_TESTS_HAVE_ZLIB)
endif()
message(STATUS "Tests check Flate against zlib: ${ZLIB_FOUND}")
add_test(NAME unit COMMAND minipdf_tests)

# The program says which version it is, with --version and at the top of --help.
add_test(NAME version COMMAND minipdf --version)
set_tests_properties(version PROPERTIES PASS_REGULAR_EXPRESSION "^minipdf ${PROJECT_VERSION}\n$")
add_test(NAME help COMMAND minipdf --help)
set_tests_properties(help PROPERTIES PASS_REGULAR_EXPRESSION "^minipdf ${PROJECT_VERSION} - a PDF viewer\n")

# The real programs end to end: write a sample file, then read it in script
# mode without a window.
add_test(NAME sample_write COMMAND mkpdf tour ${CMAKE_BINARY_DIR}/sample-tour.pdf)
add_test(NAME sample_read COMMAND minipdf --no-window -e
  "open ${CMAKE_BINARY_DIR}/sample-tour.pdf; info; dump; save ${CMAKE_BINARY_DIR}/sample-tour-page1.png")
# The same file written the way newer programs write PDF: compressed content,
# and the objects and cross-reference data in compressed streams.
add_test(NAME packed_write COMMAND mkpdf --packed tour ${CMAKE_BINARY_DIR}/sample-tour-packed.pdf)
add_test(NAME packed_read COMMAND minipdf --no-window -e
  "open ${CMAKE_BINARY_DIR}/sample-tour-packed.pdf; info; dump; last; text")
set_tests_properties(packed_write PROPERTIES FIXTURES_SETUP packed)
set_tests_properties(packed_read PROPERTIES FIXTURES_REQUIRED packed
  PASS_REGULAR_EXPRESSION "15 of them packed in object streams.*warnings  none.*text       38 runs, 976 glyphs.*page 4")

# Damaged files, as mkpdf makes them: the ones that can be repaired read like
# the sound file, and a page or file that cannot be shown ends the script with
# the reason and exit status 1.
foreach(kind shifted notrailer truncated badpage stub badflate badobjects badxref)
  add_test(NAME broken_write_${kind} COMMAND mkpdf broken ${kind} ${CMAKE_BINARY_DIR}/broken-${kind}.pdf)
  set_tests_properties(broken_write_${kind} PROPERTIES FIXTURES_SETUP broken_${kind})
endforeach()
# The first two again as packed files, where repair has to look inside the
# object streams, and a damaged cross-reference stream.
foreach(kind shifted notrailer)
  add_test(NAME broken_write_packed_${kind} COMMAND mkpdf --packed broken ${kind} ${CMAKE_BINARY_DIR}/broken-packed-${kind}.pdf)
  set_tests_properties(broken_write_packed_${kind} PROPERTIES FIXTURES_SETUP broken_packed_${kind})
  add_test(NAME broken_read_packed_${kind} COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-packed-${kind}.pdf -e "dump; last; text")
  set_tests_properties(broken_read_packed_${kind} PROPERTIES FIXTURES_REQUIRED broken_packed_${kind}
    PASS_REGULAR_EXPRESSION "text       38 runs, 976 glyphs.*page 4")
endforeach()
add_test(NAME broken_read_badxref COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-badxref.pdf -e "info; dump; last; text")
set_tests_properties(broken_read_badxref PROPERTIES FIXTURES_REQUIRED broken_badxref
  PASS_REGULAR_EXPRESSION "the cross-reference stream cannot be unpacked.*text       38 runs, 976 glyphs.*page 4")
add_test(NAME broken_read_badflate COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-badflate.pdf -e "page 2; dump")
set_tests_properties(broken_read_badflate PROPERTIES FIXTURES_REQUIRED broken_badflate
  PASS_REGULAR_EXPRESSION "text       14 runs, 190 glyphs.*the page is damaged: its compressed data is damaged 306 bytes in")
foreach(kind shifted notrailer)
  add_test(NAME broken_read_${kind} COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-${kind}.pdf -e "dump; last; text")
  set_tests_properties(broken_read_${kind} PROPERTIES FIXTURES_REQUIRED broken_${kind}
    PASS_REGULAR_EXPRESSION "text       38 runs, 976 glyphs.*page 4")
endforeach()
add_test(NAME broken_read_truncated COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-truncated.pdf -e "page 3; dump")
set_tests_properties(broken_read_truncated PROPERTIES FIXTURES_REQUIRED broken_truncated
  PASS_REGULAR_EXPRESSION "the page is damaged: its content is cut off where the file ends")
# Exit status 1 exactly (a crash would also be a failure, but not this one),
# with the reason printed.
# A fourth argument names the test, for a second one on the same file.
function(add_exit_1_test kind commands reason)
  set(name ${kind})
  if(ARGC GREATER 3)
    set(name ${ARGV3})
  endif()
  add_test(NAME broken_fail_${name} COMMAND sh -c
    "out=$('$<TARGET_FILE:minipdf>' --no-window '${CMAKE_BINARY_DIR}/broken-${kind}.pdf' -e '${commands}' 2>&1); status=$?; echo \"$out\"; test $status -eq 1 && echo \"$out\" | grep -q '${reason}'")
  set_tests_properties(broken_fail_${name} PROPERTIES FIXTURES_REQUIRED broken_${kind})
endfunction()
add_exit_1_test(truncated "page 3; text; page 4; text" "^minipdf: text: page 4 cannot be shown: the page (object 17) is missing")
add_exit_1_test(badpage "page 2; dump" "^minipdf: dump: page 2 cannot be shown: its content cannot be read: object 13 is not in the file")
add_exit_1_test(stub "info" "^minipdf: cannot open .*broken-stub.pdf: none of the 4 pages the file lists is in it")
add_exit_1_test(badobjects "page 2; text; page 3; text"
  "^minipdf: text: page 3 cannot be shown: the page cannot be read: object 16 is in the damaged part of object stream 22")

# The other filters, alone, with predictors and one inside another: the tour
# file with its content packed each way reads like the plain one.
foreach(filters hex a85 rl lzw lzw:late flate:png flate:tiff lzw:png lzw:tiff a85,flate hex,rl,lzw:png a85,hex,lzw:tiff,flate:png)
  string(MAKE_C_IDENTIFIER ${filters} name)
  add_test(NAME filters_write_${name} COMMAND mkpdf --filters ${filters} tour ${CMAKE_BINARY_DIR}/filters-${name}.pdf)
  set_tests_properties(filters_write_${name} PROPERTIES FIXTURES_SETUP filters_${name})
  add_test(NAME filters_read_${name} COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/filters-${name}.pdf -e "info; dump; last; text")
  set_tests_properties(filters_read_${name} PROPERTIES FIXTURES_REQUIRED filters_${name}
    PASS_REGULAR_EXPRESSION "warnings  none.* in the file, packed with [A-Z].*text       38 runs, 976 glyphs.*warnings   none.*page 4")
endforeach()
# Where Ghostscript is installed it reads the same files, as a check on the
# writer's encoders by a reader that is not minipdf: the text it finds in
# each must be the text it finds in the plain file. Nothing else uses it.
find_program(GHOSTSCRIPT gs)
message(STATUS "Tests have Ghostscript read the packed sample files: ${GHOSTSCRIPT}")
if(GHOSTSCRIPT)
  foreach(filters hex a85 rl lzw lzw:late flate:png flate:tiff lzw:png lzw:tiff a85,flate hex,rl,lzw:png a85,hex,lzw:tiff,flate:png)
    string(MAKE_C_IDENTIFIER ${filters} name)
    add_test(NAME filters_ghostscript_${name} COMMAND sh -c
      "for f in sample-tour filters-${name}; do '${GHOSTSCRIPT}' -q -dNOPAUSE -dBATCH -sDEVICE=txtwrite -sOutputFile='${CMAKE_BINARY_DIR}/gs-${name}-'$f.txt '${CMAKE_BINARY_DIR}/'$f.pdf >/dev/null 2>&1 || exit 1; done; grep -q 'An A4 page of running text' '${CMAKE_BINARY_DIR}/gs-${name}-sample-tour.txt' && cmp '${CMAKE_BINARY_DIR}/gs-${name}-sample-tour.txt' '${CMAKE_BINARY_DIR}/gs-${name}-filters-${name}.txt'")
    set_tests_properties(filters_ghostscript_${name} PROPERTIES FIXTURES_REQUIRED "sample;filters_${name}")
  endforeach()
endif()

# Locked files: every string and stream encrypted with RC4 and the user
# password empty, as most locked files are. The tour file locked each way
# reads like the open one, without a password being asked for; one with a
# user password is refused with the reason.
foreach(lock 40 128 packed)
  if(lock STREQUAL packed)
    set(options --packed --lock 40)
    set(bits 40)
  else()
    set(options --lock ${lock})
    set(bits ${lock})
  endif()
  add_test(NAME locked_write_${lock} COMMAND mkpdf ${options} tour ${CMAKE_BINARY_DIR}/locked-${lock}.pdf)
  set_tests_properties(locked_write_${lock} PROPERTIES FIXTURES_SETUP locked_${lock})
  add_test(NAME locked_read_${lock} COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/locked-${lock}.pdf -e "info; dump; last; text")
  set_tests_properties(locked_read_${lock} PROPERTIES FIXTURES_REQUIRED locked_${lock}
    PASS_REGULAR_EXPRESSION "encrypted RC4 with a ${bits}-bit key; opened without a password.*title     minipdf sample document.*warnings  none.*text       38 runs, 976 glyphs.*warnings   none.*page 4")
endforeach()
add_test(NAME locked_write_password COMMAND mkpdf --password reader tour ${CMAKE_BINARY_DIR}/locked-password.pdf)
set_tests_properties(locked_write_password PROPERTIES FIXTURES_SETUP locked_password)
add_test(NAME locked_fail_password COMMAND sh -c
  "out=$('$<TARGET_FILE:minipdf>' --no-window '${CMAKE_BINARY_DIR}/locked-password.pdf' -e 'info' 2>&1); status=$?; echo \"$out\"; test $status -eq 1 && echo \"$out\" | grep -q 'locked-password.pdf: the file is password-protected (encrypted) and needs a password to open'")
set_tests_properties(locked_fail_password PROPERTIES FIXTURES_REQUIRED locked_password)
# Where Ghostscript is installed, the locking is checked in both directions
# by a program that is not minipdf. Ghostscript reads the files mkpdf locked
# and must find the text of the open file in each, and with the owner
# password the one that has a user password. And it locks the tour file
# itself, in each form of the standard security handler that uses RC4:
# minipdf must read from each what it reads from the file Ghostscript writes
# without a lock.
if(GHOSTSCRIPT)
  foreach(lock 40 128 packed password)
    add_test(NAME locked_ghostscript_${lock} COMMAND sh -c
      "for f in sample-tour locked-${lock}; do '${GHOSTSCRIPT}' -q -dNOPAUSE -dBATCH -sDEVICE=txtwrite -sPDFPassword=owner -sOutputFile='${CMAKE_BINARY_DIR}/gs-locked-${lock}-'$f.txt '${CMAKE_BINARY_DIR}/'$f.pdf >/dev/null 2>&1 || exit 1; done; grep -q 'An A4 page of running text' '${CMAKE_BINARY_DIR}/gs-locked-${lock}-sample-tour.txt' && cmp '${CMAKE_BINARY_DIR}/gs-locked-${lock}-sample-tour.txt' '${CMAKE_BINARY_DIR}/gs-locked-${lock}-locked-${lock}.txt'")
    set_tests_properties(locked_ghostscript_${lock} PROPERTIES FIXTURES_REQUIRED "sample;locked_${lock}")
  endforeach()
  foreach(form 2-40 3-40 3-128)
    string(REPLACE "-" ";" parts ${form})
    list(GET parts 0 revision)
    list(GET parts 1 bits)
    add_test(NAME locked_by_ghostscript_${form} COMMAND sh -c
      "cd '${CMAKE_BINARY_DIR}' && '${GHOSTSCRIPT}' -q -dNOPAUSE -dBATCH -sDEVICE=pdfwrite -dCompatibilityLevel=1.4 -sOutputFile=gs-open-${form}.pdf sample-tour.pdf && '${GHOSTSCRIPT}' -q -dNOPAUSE -dBATCH -sDEVICE=pdfwrite -dCompatibilityLevel=1.4 -sOwnerPassword=owner -sUserPassword= -dEncryptionR=${revision} -dKeyLength=${bits} -sOutputFile=gs-locked-${form}.pdf sample-tour.pdf && grep -q '/Encrypt' gs-locked-${form}.pdf && for f in open locked; do '$<TARGET_FILE:minipdf>' --no-window gs-$f-${form}.pdf -e 'text; next; text; next; text; next; text' > gs-$f-${form}.txt || exit 1; done; grep -q 'An A4 page of running text' gs-open-${form}.txt && cmp gs-open-${form}.txt gs-locked-${form}.txt && '$<TARGET_FILE:minipdf>' --no-window gs-locked-${form}.pdf -e info | grep -q 'encrypted RC4 with a ${bits}-bit key'")
    set_tests_properties(locked_by_ghostscript_${form} PROPERTIES FIXTURES_REQUIRED sample)
  endforeach()
endif()

# An article in columns, the same page drawn in five orders: the text of
# each has to be the text of the first, but for the head and the foot, which
# say which page it is. And a sentence that runs from the foot of the first
# column to the head of the second is found on the page drawn from the bottom
# up.
add_test(NAME columns_write COMMAND mkpdf columns ${CMAKE_BINARY_DIR}/sample-columns.pdf)
set_tests_properties(columns_write PROPERTIES FIXTURES_SETUP columns)
add_test(NAME columns_read COMMAND sh -c
  "page() { '$<TARGET_FILE:minipdf>' --no-window '${CMAKE_BINARY_DIR}/sample-columns.pdf' -e \"page $1; text\" | sed '1d;$d'; }; first=$(page 1); echo \"$first\" | grep -q '^1 Introduction$' || exit 1; for n in 2 3 4 5; do test \"$(page $n)\" = \"$first\" || { echo \"page $n reads differently from page 1\"; exit 1; }; done")
set_tests_properties(columns_read PROPERTIES FIXTURES_REQUIRED columns)
add_test(NAME columns_find COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-columns.pdf
  -e "find \"the type size. the reader opens the manual and expects\"")
set_tests_properties(columns_find PROPERTIES FIXTURES_REQUIRED columns
  PASS_REGULAR_EXPRESSION "     3    117.639    87.000  179.361   10.00  [^\n]*\\(over 2 lines\\)")

# A figure across both columns halfway down the page: both columns above it
# are read first, then its labels and caption, then both columns under it.
# Page 9 is drawn across the columns and page 10 with each column whole, past
# the figure; a sentence that runs from the foot of the left column above the
# figure to the head of the right one is found.
add_test(NAME columns_figure_read COMMAND sh -c
  "page() { '$<TARGET_FILE:minipdf>' --no-window '${CMAKE_BINARY_DIR}/sample-columns.pdf' -e \"page $1; text\" | sed '1d;$d'; }; ninth=$(page 9); echo \"$ninth\" | grep -B2 '^Figure 1[.] ' | head -n 1 | grep -q '^key press[.]$' || { echo 'the figure is not read after both columns above it'; exit 1; }; echo \"$ninth\" | grep -A1 'draws its lines in[.]$' | tail -n 1 | grep -q '^Every page is described by a short program that places$' || { echo 'the left column under the figure is not read after its caption'; exit 1; }; test \"$(page 10)\" = \"$ninth\" || { echo 'page 10 reads differently from page 9'; exit 1; }")
set_tests_properties(columns_figure_read PROPERTIES FIXTURES_REQUIRED columns)
add_test(NAME columns_figure_find COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-columns.pdf
  -e "find \"opens the manual and expects the first page at once. pages hang\"")
set_tests_properties(columns_figure_find PROPERTIES FIXTURES_REQUIRED columns
  PASS_REGULAR_EXPRESSION "    10    224.481   455.000   72.519   10.00  [^\n]*\\(over 2 lines\\)")

# The page of everything text can do, and the chart of the built-in font.
add_test(NAME text_write COMMAND mkpdf text ${CMAKE_BINARY_DIR}/sample-text.pdf)
set_tests_properties(text_write PROPERTIES FIXTURES_SETUP text)
add_test(NAME text_read COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-text.pdf -e "dump; text; save ${CMAKE_BINARY_DIR}/sample-text.png 100")
set_tests_properties(text_read PROPERTIES FIXTURES_REQUIRED text
  PASS_REGULAR_EXPRESSION "90 runs, 2936 glyphs.*25 glyphs with no shape.*warnings   none.*LETTER-SPACED WITH TC.*LETTERS MOVED BY TJ.*Sphinx of black quartz.*The first flight: five floors, a fine flourish")
add_test(NAME glyphs_write COMMAND mkpdf --flate glyphs ${CMAKE_BINARY_DIR}/sample-glyphs.pdf)
set_tests_properties(glyphs_write PROPERTIES FIXTURES_SETUP glyphs)
add_test(NAME glyphs_read COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-glyphs.pdf -e "dump; last; dump")
set_tests_properties(glyphs_read PROPERTIES FIXTURES_REQUIRED glyphs
  PASS_REGULAR_EXPRESSION "page 1 of 3.*not drawn  nothing: everything on the page was drawn.*warnings   none.*page 3 of 3.*not drawn  nothing: everything on the page was drawn")

# The page of composite fonts, plain and as newer programs write it; and the
# same page with fonts that cannot name their characters, which is shown with
# a warning and is not a failure.
add_test(NAME composite_write COMMAND mkpdf composite ${CMAKE_BINARY_DIR}/sample-composite.pdf)
set_tests_properties(composite_write PROPERTIES FIXTURES_SETUP composite)
add_test(NAME composite_read COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-composite.pdf -e "dump; text; save ${CMAKE_BINARY_DIR}/sample-composite.png 100")
set_tests_properties(composite_read PROPERTIES FIXTURES_REQUIRED composite
  PASS_REGULAR_EXPRESSION "66 runs, 2211 glyphs.*23 glyphs with no shape.*warnings   none.*Sphinx of black quartz, judge my vow: 0123456789.*LETTERS MOVED BY TJ.*The first flight: five floors, a fine flourish.*its parents define.*in thousandths of the type size. The reader opens the manual and expects the")
add_test(NAME composite_write_packed COMMAND mkpdf --packed composite ${CMAKE_BINARY_DIR}/sample-composite-packed.pdf)
set_tests_properties(composite_write_packed PROPERTIES FIXTURES_SETUP composite_packed)
add_test(NAME composite_read_packed COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-composite-packed.pdf -e "info; dump; text")
set_tests_properties(composite_read_packed PROPERTIES FIXTURES_REQUIRED composite_packed
  PASS_REGULAR_EXPRESSION "packed in object streams.*66 runs, 2211 glyphs.*23 glyphs with no shape.*warnings   none.*The first flight: five floors, a fine flourish")
add_test(NAME broken_write_nomap COMMAND mkpdf broken nomap ${CMAKE_BINARY_DIR}/broken-nomap.pdf)
set_tests_properties(broken_write_nomap PROPERTIES FIXTURES_SETUP broken_nomap)
add_test(NAME broken_read_nomap COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-nomap.pdf -e "dump; text")
set_tests_properties(broken_read_nomap PROPERTIES FIXTURES_REQUIRED broken_nomap
  PASS_REGULAR_EXPRESSION "66 runs, 2211 glyphs.*1316 glyphs with no shape.*warnings   font /F3 \\(Sample-Regular\\) does not say what its characters are \\(it has no /ToUnicode map\\): they are placed but shown as boxes, and their text cannot be read.*Composite fonts: two-byte codes")
add_test(NAME broken_write_badmap COMMAND mkpdf broken badmap ${CMAKE_BINARY_DIR}/broken-badmap.pdf)
set_tests_properties(broken_write_badmap PROPERTIES FIXTURES_SETUP broken_badmap)
add_test(NAME broken_read_badmap COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-badmap.pdf -e "dump; text")
set_tests_properties(broken_read_badmap PROPERTIES FIXTURES_REQUIRED broken_badmap
  PASS_REGULAR_EXPRESSION "66 runs, 2211 glyphs.*warnings   font /F4 \\(Sample-Bold\\) has a damaged /ToUnicode map \\(it stops before its end\\).*font /F4 \\(Sample-Bold\\): 26 characters on this page are not in its /ToUnicode map.*as first used Pack my .*How vexingly quick daft zebras jump!")
add_test(NAME broken_write_badmap_flate COMMAND mkpdf --flate broken badmap ${CMAKE_BINARY_DIR}/broken-badmap-flate.pdf)
set_tests_properties(broken_write_badmap_flate PROPERTIES FIXTURES_SETUP broken_badmap_flate)
add_test(NAME broken_read_badmap_flate COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-badmap-flate.pdf -e "dump; text")
set_tests_properties(broken_read_badmap_flate PROPERTIES FIXTURES_REQUIRED broken_badmap_flate
  PASS_REGULAR_EXPRESSION "66 runs, 2211 glyphs.*warnings   font /F4 \\(Sample-Bold\\) has a /ToUnicode map that cannot be read \\(its compressed data is damaged [0-9]+ bytes in.*How vexingly quick daft zebras jump!")

# The page of CMaps and vertical writing; then the same with bytes in its
# strings that are no code, which are passed over, and with a damaged CMap,
# plain (its two-byte codes are lost) and compressed (all of it is).
add_test(NAME cmaps_write COMMAND mkpdf cmaps ${CMAKE_BINARY_DIR}/sample-cmaps.pdf)
set_tests_properties(cmaps_write PROPERTIES FIXTURES_SETUP cmaps)
add_test(NAME cmaps_read COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-cmaps.pdf -e "dump; text; save ${CMAKE_BINARY_DIR}/sample-cmaps.png 100")
set_tests_properties(cmaps_read PROPERTIES FIXTURES_REQUIRED cmaps
  PASS_REGULAR_EXPRESSION "the CMap /Mixed-H in the file \\(codes of 1 or 2 bytes\\).*the CMap /Long-H in the file \\(codes of 1 or 2 or 4 bytes\\).*Identity-V, written top to bottom.*58 runs, 1413 glyphs.*18 glyphs with no shape.*warnings   none.*IDENTITY-V\"  \\(top to bottom\\).*ASCII in one byte, .* in two: 100 .* 200 .* 300.*Identity-H, but four codes moved: WAXY letters, an em each.*TJ MOVES DOWN.*THE COLUMNS OF A\nPAGE OF VERTICAL\nTEXT RUN FROM THE\nRIGHT TO THE LEFT")
add_test(NAME cmaps_write_packed COMMAND mkpdf --packed cmaps ${CMAKE_BINARY_DIR}/sample-cmaps-packed.pdf)
set_tests_properties(cmaps_write_packed PROPERTIES FIXTURES_SETUP cmaps_packed)
add_test(NAME cmaps_read_packed COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-cmaps-packed.pdf -e "info; dump; text")
set_tests_properties(cmaps_read_packed PROPERTIES FIXTURES_REQUIRED cmaps_packed
  PASS_REGULAR_EXPRESSION "packed in object streams.*58 runs, 1413 glyphs.*warnings   none.*THE COLUMNS OF A\nPAGE OF VERTICAL")
add_test(NAME broken_write_badcode COMMAND mkpdf broken badcode ${CMAKE_BINARY_DIR}/broken-badcode.pdf)
set_tests_properties(broken_write_badcode PROPERTIES FIXTURES_SETUP broken_badcode)
add_test(NAME broken_read_badcode COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-badcode.pdf -e "dump; text")
set_tests_properties(broken_read_badcode PROPERTIES FIXTURES_REQUIRED broken_badcode
  PASS_REGULAR_EXPRESSION "58 runs, 1413 glyphs.*warnings   font /F10 \\(Sample-Regular\\): 4 codes on this page are not in its CMap \\(the first is <FF>\\); skipped.*font /F3 \\(Sample-Regular\\): 26 codes on this page are not in its CMap \\(the first is <FF>\\); skipped.*ASCII in one byte, .* in two: 100 .* 200 .* 300.*AWAY, .*, kerned across both lengths")
add_test(NAME broken_write_badcmap COMMAND mkpdf broken badcmap ${CMAKE_BINARY_DIR}/broken-badcmap.pdf)
set_tests_properties(broken_write_badcmap PROPERTIES FIXTURES_SETUP broken_badcmap)
add_test(NAME broken_read_badcmap COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-badcmap.pdf -e "dump; text")
set_tests_properties(broken_read_badcmap PROPERTIES FIXTURES_REQUIRED broken_badcmap
  PASS_REGULAR_EXPRESSION "58 runs, 1388 glyphs.*warnings   font /F3 \\(Sample-Regular\\) has a damaged CMap \\(it stops before its end\\): codes that it no longer covers are skipped.*font /F3 \\(Sample-Regular\\): 25 codes on this page are not in its CMap \\(the first is <8140>\\); skipped.*ASCII in one byte,  in two: 100  200  300.*Four bytes for .*THE COLUMNS OF A")
add_test(NAME broken_write_badcmap_flate COMMAND mkpdf --flate broken badcmap ${CMAKE_BINARY_DIR}/broken-badcmap-flate.pdf)
set_tests_properties(broken_write_badcmap_flate PROPERTIES FIXTURES_SETUP broken_badcmap_flate)
add_test(NAME broken_read_badcmap_flate COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-badcmap-flate.pdf -e "dump; text")
set_tests_properties(broken_read_badcmap_flate PROPERTIES FIXTURES_REQUIRED broken_badcmap_flate
  PASS_REGULAR_EXPRESSION "not supported yet \\(its CMap cannot be read: its compressed data.*204 character codes in fonts that cannot be placed yet.*warnings   font /F3 \\(Sample-Regular\\) has a CMap that cannot be read \\(its compressed data.*\\): its text is left out.*Four bytes for .*THE COLUMNS OF A")

# The page of embedded TrueType fonts: every program is read, each font is
# matched to its glyphs by another rule, the outlines can be printed, and
# the page is drawn from them. Then the same page with the glyph data of its
# first font overwritten half way: the glyphs before the damage read and are
# drawn, the others say why they do not and show in the built-in font, and
# asking for the outline of one of those ends the script with status 1.
add_test(NAME truetype_write COMMAND mkpdf truetype ${CMAKE_BINARY_DIR}/sample-truetype.pdf)
set_tests_properties(truetype_write PROPERTIES FIXTURES_SETUP truetype)
add_test(NAME truetype_read COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-truetype.pdf -e
  "dump; text; font F2; font F4; font F5; font F6; font F7; font F8; outlines F2 30; outlines F7; save ${CMAKE_BINARY_DIR}/sample-truetype.png 100")
set_tests_properties(truetype_read PROPERTIES FIXTURES_REQUIRED truetype
  PASS_REGULAR_EXPRESSION "embedded TrueType program read \\(101 glyphs\\), drawn from the program.*29 runs, 1663 glyphs.*warnings   none.*sphinx of black quartz!.*glyphs by  the names of the encoding, by the program's Unicode code map.*glyphs by  the codes, by the program's symbol code map.*glyphs by  the names of the encoding, by the program's Macintosh code map.*glyphs by  the names of the encoding, by the program's glyph names.*glyphs by  the CIDs, which are the program's glyph numbers.*glyphs by  the CIDs, by the /CIDToGIDMap of the file.*glyph 30 \"A\": advance 600, 3 contours, 12 points, box 48 -12 552 711\n  M 48 16 L 271 711 L 357 683 L 134 -12 Z.*101 glyphs, 0 of them cannot be read")
add_test(NAME truetype_write_packed COMMAND mkpdf --packed truetype ${CMAKE_BINARY_DIR}/sample-truetype-packed.pdf)
set_tests_properties(truetype_write_packed PROPERTIES FIXTURES_SETUP truetype_packed)
add_test(NAME truetype_read_packed COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-truetype-packed.pdf -e "info; dump; outlines F2; outlines F8")
set_tests_properties(truetype_read_packed PROPERTIES FIXTURES_REQUIRED truetype_packed
  PASS_REGULAR_EXPRESSION "packed in object streams.*29 runs, 1663 glyphs.*warnings   none.*101 glyphs, 0 of them cannot be read.*101 glyphs, 0 of them cannot be read")
# The page of one embedded font at mixed sizes, 72 points down to 4, with
# raised footnote marks: all of it is drawn from the program.
add_test(NAME sizes_write COMMAND mkpdf sizes ${CMAKE_BINARY_DIR}/sample-sizes.pdf)
set_tests_properties(sizes_write PROPERTIES FIXTURES_SETUP sizes)
add_test(NAME sizes_read COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-sizes.pdf -e
  "dump; text; save ${CMAKE_BINARY_DIR}/sample-sizes.png 100")
set_tests_properties(sizes_read PROPERTIES FIXTURES_REQUIRED sizes
  PASS_REGULAR_EXPRESSION "fonts      /F1  SampleBlock, TrueType, WinAnsiEncoding, widths from the file, embedded TrueType program read \\(101 glyphs\\), drawn from the program\n  text       35 runs, 1254 glyphs\n  shapes     none\n  images     none\n  not drawn  nothing: everything on the page was drawn\n  warnings   none.*72.00    0.0  /F1    #000000  \"Type Sizes\".*404.00    6.00    0.0  /F1    #000000  \"1\".*4.00    0.0  /F1    #000000  \"5  4 pt: Footnotes are set this small.*#737373  \"6 pt in grey.*Type Sizes\nHeading at 48\n")
# The page of filled paths: every shape is read, nothing on the page is left
# out, and `dump` lists the shapes with their boxes, colours and outlines.
# The same page with its content packed reads alike.
add_test(NAME shapes_write COMMAND mkpdf shapes ${CMAKE_BINARY_DIR}/sample-shapes.pdf)
set_tests_properties(shapes_write PROPERTIES FIXTURES_SETUP shapes)
add_test(NAME shapes_read COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-shapes.pdf -e
  "dump; save ${CMAKE_BINARY_DIR}/sample-shapes.png 100")
set_tests_properties(shapes_read PROPERTIES FIXTURES_REQUIRED shapes
  PASS_REGULAR_EXPRESSION "text       33 runs, 1160 glyphs\n  shapes     44 filled\n  images     none\n  not drawn  nothing: everything on the page was drawn\n  warnings   none.*  shapes         x0        y0        x1        y1  colour   path\n              54.00    632.00    154.00    696.00  #595959  1 subpath: 4 lines\n.*  72.00    412.00    136.00    476.00  #2961BF  2 subpaths: 8 curves\n.* 322.00    412.00    388.00    476.00  #1A8033  2 subpaths: 8 lines\n")
add_test(NAME shapes_write_packed COMMAND mkpdf --packed shapes ${CMAKE_BINARY_DIR}/sample-shapes-packed.pdf)
set_tests_properties(shapes_write_packed PROPERTIES FIXTURES_SETUP shapes_packed)
add_test(NAME shapes_read_packed COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-shapes-packed.pdf -e "info; dump")
set_tests_properties(shapes_read_packed PROPERTIES FIXTURES_REQUIRED shapes_packed
  PASS_REGULAR_EXPRESSION "packed in object streams.*33 runs, 1160 glyphs\n  shapes     44 filled\n  images     none\n  not drawn  nothing: everything on the page was drawn\n  warnings   none")
# The page of the two fill rules: every path is filled once by each, and
# `dump` says which shapes are filled by the even-odd rule.
add_test(NAME evenodd_write COMMAND mkpdf evenodd ${CMAKE_BINARY_DIR}/sample-evenodd.pdf)
set_tests_properties(evenodd_write PROPERTIES FIXTURES_SETUP evenodd)
add_test(NAME evenodd_read COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-evenodd.pdf -e
  "dump; save ${CMAKE_BINARY_DIR}/sample-evenodd.png 100")
set_tests_properties(evenodd_read PROPERTIES FIXTURES_REQUIRED evenodd
  PASS_REGULAR_EXPRESSION "shown at   396 x 540 pt.*text       14 runs, 422 glyphs\n  shapes     8 filled\n  images     none\n  not drawn  nothing: everything on the page was drawn\n  warnings   none.* 151.96    375.64    228.04    448.00  #2961BF  1 subpath: 5 lines\n +281.96    375.64    358.04    448.00  #2961BF  1 subpath: 5 lines  \\(even-odd\\)\n.* 280.00     72.00    360.00    152.00  #2961BF  3 subpaths: 12 curves  \\(even-odd\\)\n")
# The page of lines: every path is drawn, at its width, and `dump` lists the
# lines with their widths on the page.
add_test(NAME lines_write COMMAND mkpdf lines ${CMAKE_BINARY_DIR}/sample-lines.pdf)
set_tests_properties(lines_write PROPERTIES FIXTURES_SETUP lines)
add_test(NAME lines_read COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-lines.pdf -e
  "dump; save ${CMAKE_BINARY_DIR}/sample-lines.png 100")
set_tests_properties(lines_read PROPERTIES FIXTURES_REQUIRED lines
  PASS_REGULAR_EXPRESSION "text       34 runs, 968 glyphs\n  shapes     4 filled, 47 lines\n  images     none\n  not drawn  nothing: everything on the page was drawn\n  warnings   none.*  54.00    687.00    290.00    687.00  #000000  1 subpath: 1 line  \\(line as thin as can be\\)\n.*  54.00    512.00    154.00    568.00  #595959  1 subpath: 4 lines  \\(line 3 wide\\)\n +184.00    512.00    284.00    568.00  #CC261A  1 subpath: 2 lines  \\(line 3 wide\\)\n +314.00    512.00    414.00    568.00  #CC261A  1 subpath: 3 lines  \\(line 3 wide\\)\n.*#2961BF  1 subpath: 4 curves  \\(line 2.4 to 8 wide\\)\n")
# The page of images: every one of them is drawn, also from a file that is
# packed and locked, whose images are compressed and encrypted.
add_test(NAME images_write COMMAND mkpdf images ${CMAKE_BINARY_DIR}/sample-images.pdf)
set_tests_properties(images_write PROPERTIES FIXTURES_SETUP images)
add_test(NAME images_read COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-images.pdf -e
  "dump; save ${CMAKE_BINARY_DIR}/sample-images.ppm 100")
set_tests_properties(images_read PROPERTIES FIXTURES_REQUIRED images FIXTURES_SETUP images_drawn
  PASS_REGULAR_EXPRESSION "images     23\n  not drawn  nothing: everything on the page was drawn.*648 x 432 pixels, DeviceRGB, 8 bits a sample\n.*DeviceGray, 1 bit a sample\n.*packed with ASCII85Decode, FlateDecode\n.*8 x 8 pixels, DeviceGray, 8 bits a sample, written into the content\n")
add_test(NAME images_write_locked COMMAND mkpdf --packed --lock 128 images ${CMAKE_BINARY_DIR}/sample-images-locked.pdf)
set_tests_properties(images_write_locked PROPERTIES FIXTURES_SETUP images_locked)
add_test(NAME images_read_locked COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-images-locked.pdf -e
  "info; dump; save ${CMAKE_BINARY_DIR}/sample-images-locked.ppm 100")
set_tests_properties(images_read_locked PROPERTIES FIXTURES_REQUIRED images_locked FIXTURES_SETUP images_drawn
  PASS_REGULAR_EXPRESSION "encrypted RC4 with a 128-bit key.*images     23\n  not drawn  nothing: everything on the page was drawn.*648 x 432 pixels, DeviceRGB, 8 bits a sample, packed with FlateDecode\n")
# And the two pictures are one picture.
add_test(NAME images_locked_same COMMAND ${CMAKE_COMMAND} -E compare_files
  ${CMAKE_BINARY_DIR}/sample-images.ppm ${CMAKE_BINARY_DIR}/sample-images-locked.ppm)
set_tests_properties(images_locked_same PROPERTIES FIXTURES_REQUIRED images_drawn)

# The page of line joins: `dump` names the corners that are not the default.
add_test(NAME joins_write COMMAND mkpdf joins ${CMAKE_BINARY_DIR}/sample-joins.pdf)
set_tests_properties(joins_write PROPERTIES FIXTURES_SETUP joins)
add_test(NAME joins_read COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-joins.pdf -e
  "dump; save ${CMAKE_BINARY_DIR}/sample-joins.png 100")
set_tests_properties(joins_read PROPERTIES FIXTURES_REQUIRED joins
  PASS_REGULAR_EXPRESSION "shown at   396 x 648 pt.*text       22 runs, 600 glyphs\n  shapes     3 filled, 24 lines\n  images     none\n  not drawn  nothing: everything on the page was drawn\n  warnings   none.* 158.00    518.00    210.00    544.00  #2961BF  1 subpath: 2 lines  \\(line 14 wide\\)\n +240.00    518.00    292.00    544.00  #2961BF  1 subpath: 2 lines  \\(line 14 wide, round corners\\)\n +322.00    518.00    374.00    544.00  #2961BF  1 subpath: 2 lines  \\(line 14 wide, corners cut off\\)\n.*#1A8033  1 subpath: 2 lines  \\(line 8 to 16 wide, corners cut off\\)\n")
add_test(NAME font_write COMMAND mkpdf font ${CMAKE_BINARY_DIR}/sample-font.ttf)
add_test(NAME broken_write_badfont COMMAND mkpdf broken badfont ${CMAKE_BINARY_DIR}/broken-badfont.pdf)
set_tests_properties(broken_write_badfont PROPERTIES FIXTURES_SETUP broken_badfont)
add_test(NAME broken_read_badfont COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-badfont.pdf -e "dump; text; outlines F2; outlines F4")
set_tests_properties(broken_read_badfont PROPERTIES FIXTURES_REQUIRED broken_badfont
  PASS_REGULAR_EXPRESSION "29 runs, 1663 glyphs.*not drawn  112 glyphs that cannot be read from the font's program \\(shown in the built-in font\\).*sphinx of black quartz!.*glyph 30 \"A\": advance 600, 3 contours, 12 points.*cannot be read: .*101 glyphs, 65 of them cannot be read.*101 glyphs, 0 of them cannot be read")
add_exit_1_test(badfont "outlines F2 30; outlines F2 60" "^minipdf: outlines: glyph 60 cannot be read: it names glyph 5480 as a part, and the font has only 101 glyphs")

# Where Ghostscript and Python are installed: every glyph of the sample
# pages must be where Ghostscript puts it, advance as far and stand for the
# same text; and the tables of the standard fonts in the source must be what
# Ghostscript's fonts give.
find_program(PYTHON3 python3)
if(GHOSTSCRIPT AND PYTHON3)
  add_test(NAME text_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/compare_with_ghostscript.py
    $<TARGET_FILE:minipdf> ${CMAKE_BINARY_DIR}/sample-text.pdf)
  set_tests_properties(text_ghostscript PROPERTIES FIXTURES_REQUIRED text
    PASS_REGULAR_EXPRESSION "2936 glyphs compared with Ghostscript: 0 differ")
  add_test(NAME tour_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/compare_with_ghostscript.py
    $<TARGET_FILE:minipdf> ${CMAKE_BINARY_DIR}/sample-tour.pdf)
  set_tests_properties(tour_ghostscript PROPERTIES FIXTURES_REQUIRED sample
    PASS_REGULAR_EXPRESSION "5073 glyphs compared with Ghostscript: 0 differ")
  add_test(NAME composite_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/compare_with_ghostscript.py
    $<TARGET_FILE:minipdf> ${CMAKE_BINARY_DIR}/sample-composite.pdf)
  set_tests_properties(composite_ghostscript PROPERTIES FIXTURES_REQUIRED composite
    PASS_REGULAR_EXPRESSION "2202 glyphs compared with Ghostscript: 0 differ.* 9 compared by text and start only")
  add_test(NAME sizes_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/compare_with_ghostscript.py
    $<TARGET_FILE:minipdf> ${CMAKE_BINARY_DIR}/sample-sizes.pdf)
  set_tests_properties(sizes_ghostscript PROPERTIES FIXTURES_REQUIRED sizes
    PASS_REGULAR_EXPRESSION "1254 glyphs compared with Ghostscript: 0 differ")
  add_test(NAME cmaps_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/compare_with_ghostscript.py
    $<TARGET_FILE:minipdf> ${CMAKE_BINARY_DIR}/sample-cmaps.pdf)
  set_tests_properties(cmaps_ghostscript PROPERTIES FIXTURES_REQUIRED cmaps
    PASS_REGULAR_EXPRESSION "1413 glyphs compared with Ghostscript: 0 differ.* 18 strings of vertical writing compared")
  # The bytes that are no code: Ghostscript passes over as many as minipdf,
  # so that everything after them is where it was.
  add_test(NAME badcode_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/compare_with_ghostscript.py
    $<TARGET_FILE:minipdf> ${CMAKE_BINARY_DIR}/broken-badcode.pdf)
  set_tests_properties(badcode_ghostscript PROPERTIES FIXTURES_REQUIRED broken_badcode
    PASS_REGULAR_EXPRESSION "1413 glyphs compared with Ghostscript: 0 differ.* 30 places where both pass over bytes that are no code")
  # Where the ink of a glyph written down the page is, against Ghostscript's
  # drawing: its text output has only the text position.
  add_test(NAME vertical_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/vertical_with_ghostscript.py
    $<TARGET_FILE:minipdf>)
  set_tests_properties(vertical_ghostscript PROPERTIES
    PASS_REGULAR_EXPRESSION "vertical writing puts its ink where Ghostscript does")
  # Word spacing and two-byte codes, against Ghostscript's drawing: its text
  # output, which the comparison above reads, gets this one wrong.
  add_test(NAME composite_word_spacing_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/word_spacing_with_ghostscript.py
    $<TARGET_FILE:minipdf>)
  set_tests_properties(composite_word_spacing_ghostscript PROPERTIES
    PASS_REGULAR_EXPRESSION "word spacing leaves two-byte codes alone in both")
  # The TrueType reader against Ghostscript's two: every outline of the
  # sample font, and a PDF that Ghostscript writes with the font in it.
  add_test(NAME truetype_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/truetype_with_ghostscript.py
    $<TARGET_FILE:minipdf> $<TARGET_FILE:mkpdf>)
  set_tests_properties(truetype_ghostscript PROPERTIES
    PASS_REGULAR_EXPRESSION "97 glyphs \\(398 contours, 2352 points\\) compared with Ghostscript's reader: 0 differ.*101 glyphs \\(413 contours, 2532 points\\) compared with FreeType in Ghostscript: 0 differ.*5 other layouts of the font read alike.*122 characters of a PDF written by Ghostscript have the outlines of the sample font.*TrueType outlines are read as Ghostscript reads them")
  # The drawing of the sample font against Ghostscript's: every glyph
  # filled as a shape, and the lines of the sample page and of the page of
  # sizes as text.
  add_test(NAME truetype_drawing_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/truetype_drawing_with_ghostscript.py
    $<TARGET_FILE:minipdf> $<TARGET_FILE:mkpdf>)
  set_tests_properties(truetype_drawing_ghostscript PROPERTIES
    PASS_REGULAR_EXPRESSION "94 glyphs at 100 points, filled as shapes by Ghostscript.*16 lines of the sample page in 6 embedded fonts.*21 lines of the page of sizes, 4 to 72 points.*embedded TrueType fonts are drawn as Ghostscript draws them")
  # The pages of filled paths, of the two fill rules, of lines and of line joins against
  # Ghostscript's pictures of them, shape by shape: where each is, how much
  # ink it has, and its pixels.
  add_test(NAME shapes_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/shapes_with_ghostscript.py
    $<TARGET_FILE:minipdf> $<TARGET_FILE:mkpdf>)
  set_tests_properties(shapes_ghostscript PROPERTIES
    PASS_REGULAR_EXPRESSION "mkpdf shapes: 44 shapes in 22 groups, 0 of the shapes filled by the even-odd rule and 0 of them lines; left out are 3 of the groups.*14 groups of filled shapes at 100 dots per inch.*5 groups of fine detail at 172 dots per inch.*mkpdf evenodd: 8 shapes in 8 groups, 4 of the shapes filled by the even-odd rule and 0 of them lines; left out are 0 of the groups.*8 groups of filled shapes at 172 dots per inch.*mkpdf lines: 51 shapes in 29 groups, 1 of the shapes filled by the even-odd rule and 47 of them lines; left out are 0 of the groups with text across or around them and 2 of lines of width 0.*16 groups of lines at 100 dots per inch.*17 groups of lines at 172 dots per inch.*mkpdf joins: 27 shapes in 24 groups, 0 of the shapes filled by the even-odd rule and 24 of them lines; left out are 0 of the groups with text across or around them and 0 of lines of width 0.*24 groups of lines at 100 dots per inch.*24 groups of lines at 172 dots per inch.*paths are filled and drawn as Ghostscript fills and draws them")
  # The page of images against Ghostscript's picture of it, image by image:
  # pixel for pixel where an image is shown at its size or larger, and by
  # its mean where it is shown smaller.
  add_test(NAME images_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/images_with_ghostscript.py
    $<TARGET_FILE:minipdf> $<TARGET_FILE:mkpdf>)
  set_tests_properties(images_ghostscript PROPERTIES
    PASS_REGULAR_EXPRESSION "mkpdf images: 23 images, of which 2 have text across them or are clipped by text and are left out.*20 images drawn pixel by pixel and 1 shown smaller at 100 dots per inch.*20 images drawn pixel by pixel and 1 shown smaller at 172 dots per inch.*images are drawn as Ghostscript draws them")
  add_test(NAME font_tables_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/scripts/make_font_tables.py --check
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()

# And packed objects around content that is not Flate.
add_test(NAME filters_write_packed COMMAND mkpdf --packed --filters a85,lzw tour ${CMAKE_BINARY_DIR}/filters-packed.pdf)
set_tests_properties(filters_write_packed PROPERTIES FIXTURES_SETUP filters_packed)
add_test(NAME filters_read_packed COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/filters-packed.pdf -e "info; dump; last; text")
set_tests_properties(filters_read_packed PROPERTIES FIXTURES_REQUIRED filters_packed
  PASS_REGULAR_EXPRESSION "15 of them packed in object streams.*packed with ASCII85Decode, LZWDecode.*text       38 runs, 976 glyphs.*page 4")

# Packed content that is cut short or overwritten part way is shown as far as
# it unpacks, with the reason; overwritten from the start, the page fails.
add_test(NAME broken_write_shortdata COMMAND mkpdf --filters a85,lzw broken shortdata ${CMAKE_BINARY_DIR}/broken-shortdata.pdf)
set_tests_properties(broken_write_shortdata PROPERTIES FIXTURES_SETUP broken_shortdata)
add_test(NAME broken_read_shortdata COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-shortdata.pdf -e "page 2; dump; text")
set_tests_properties(broken_read_shortdata PROPERTIES FIXTURES_REQUIRED broken_shortdata
  PASS_REGULAR_EXPRESSION "the page is damaged: its ASCII85 data is damaged [0-9]+ bytes in \\(the data ends before its end marker\\).*Text operators")
add_test(NAME broken_write_baddata COMMAND mkpdf --filters lzw broken baddata ${CMAKE_BINARY_DIR}/broken-baddata.pdf)
set_tests_properties(broken_write_baddata PROPERTIES FIXTURES_SETUP broken_baddata)
add_test(NAME broken_read_baddata COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/broken-baddata.pdf -e "page 2; dump; text")
set_tests_properties(broken_read_baddata PROPERTIES FIXTURES_REQUIRED broken_baddata
  PASS_REGULAR_EXPRESSION "the page is damaged: its LZW data is damaged 386 bytes in \\(a code for a sequence that has not been defined\\).*Text operators")
add_test(NAME broken_write_nodata COMMAND mkpdf --filters hex,rl broken nodata ${CMAKE_BINARY_DIR}/broken-nodata.pdf)
set_tests_properties(broken_write_nodata PROPERTIES FIXTURES_SETUP broken_nodata)
add_exit_1_test(nodata "page 1; text; page 2; text"
  "^minipdf: text: page 2 cannot be shown: its content cannot be unpacked: its ASCIIHex data is damaged 0 bytes in (a character that is not a hexadecimal digit)")

set_tests_properties(sample_write PROPERTIES FIXTURES_SETUP sample)
set_tests_properties(sample_read PROPERTIES FIXTURES_REQUIRED sample
  PASS_REGULAR_EXPRESSION "text       38 runs, 976 glyphs")
# A word looked for through the whole file, and the same in a file that has
# lost its last page, where the hits of the others come with exit status 1.
add_test(NAME sample_find COMMAND minipdf --no-window ${CMAKE_BINARY_DIR}/sample-tour.pdf -e "find TURNED")
set_tests_properties(sample_find PROPERTIES FIXTURES_REQUIRED sample
  PASS_REGULAR_EXPRESSION "     3    213.140   700.000   62.220   20.00  \"turned\".*17 hits on 3 pages \\(4 pages searched\\)")
add_exit_1_test(truncated "find turned" "^10 hits on 2 pages (3 pages searched, 1 page could not be)" truncated_find)

# Pages taken out of a file into a file of their own: pages 10 to 14 of a
# book of 20 read in the new file as they do in the book, also where the book
# is locked and packed, and the new file has nothing to work around.
add_test(NAME extract_write COMMAND mkpdf book 20 ${CMAKE_BINARY_DIR}/extract-book.pdf)
add_test(NAME extract_write_locked COMMAND mkpdf --lock 128 --packed book 20 ${CMAKE_BINARY_DIR}/extract-locked.pdf)
set_tests_properties(extract_write extract_write_locked PROPERTIES FIXTURES_SETUP extract)
add_test(NAME extract_pages COMMAND sh -c
  "cd '${CMAKE_BINARY_DIR}' && m='$<TARGET_FILE:minipdf>' && $m --no-window extract-book.pdf -e 'text 10-14' > extract-book.txt && grep -q '^Chapter 10$' extract-book.txt && grep -q '^Chapter 14$' extract-book.txt && for f in extract-book extract-locked; do $m --no-window $f.pdf -e \"extract 10-14 $f-part.pdf\" | grep -q '^wrote .*: 5 pages (10-14 of 20), ' || exit 1; $m --no-window $f-part.pdf -e 'text 1-5; info' > $f-part-info.txt || exit 1; grep -q '^pages     5$' $f-part-info.txt && grep -q '^warnings  none$' $f-part-info.txt && ! grep -q -e '^encrypted' -e 'packed in object streams' -e 'reading through the file' $f-part-info.txt || { echo \"$f-part.pdf is not a sound file of five pages\"; exit 1; }; $m --no-window $f-part.pdf -e 'text 1-5' > $f-part.txt && cmp extract-book.txt $f-part.txt || exit 1; done")
set_tests_properties(extract_pages PROPERTIES FIXTURES_REQUIRED extract)
# Pictures of several pages in one go, a file for each: those of pages 10 to
# 14 of the book are, byte for byte, those of the five pages taken out of it.
add_test(NAME extract_pictures COMMAND sh -c
  "cd '${CMAKE_BINARY_DIR}' && m='$<TARGET_FILE:minipdf>' && $m --no-window extract-book.pdf -e 'extract 10-14 extract-pics-part.pdf; save 10-14 extract-pics-book.ppm 50' | grep -c '^wrote ' | grep -q '^6$' || exit 1; $m --no-window extract-pics-part.pdf -e 'save 1-5 extract-pics-part.ppm 50' | grep -q '^wrote extract-pics-part-5.ppm: page 5, 425 x 550 pixels$' || exit 1; for n in 0 1 2 3 4; do cmp extract-pics-book-1$n.ppm extract-pics-part-$((n+1)).ppm || exit 1; done")
set_tests_properties(extract_pictures PROPERTIES FIXTURES_REQUIRED extract)
# What cannot be done says why, with exit status 1, and writes nothing.
add_test(NAME extract_fail COMMAND sh -c
  "cd '${CMAKE_BINARY_DIR}' && rm -f extract-none.pdf && m='$<TARGET_FILE:minipdf>' || exit 1; $m --no-window extract-book.pdf -e 'extract 18-22 extract-none.pdf' 2> extract-fail.txt; test $? -eq 1 || exit 1; grep -q '^minipdf: extract: there is no page 22; the file has 20$' extract-fail.txt || exit 1; $m --no-window extract-book.pdf -e 'extract 1-2 extract-book.pdf' 2> extract-fail.txt; test $? -eq 1 || exit 1; grep -q 'is the file that is open' extract-fail.txt || exit 1; test ! -e extract-none.pdf")
set_tests_properties(extract_fail PROPERTIES FIXTURES_REQUIRED extract)

# The new file is written by code that the viewer's own reader then reads,
# and a mistake the two share would go round unnoticed. So Ghostscript reads
# it as well: without a complaint about anything it had to repair, and with
# the text it finds on those pages of the file they were taken from. The
# pages of the sample files bring along a turned page, a crop box, embedded
# TrueType fonts and composite fonts.
if(GHOSTSCRIPT)
  foreach(sample "book:10:14:book 20" "locked:10:14:--lock 128 --packed book 20" "tour:2:4:--flate tour" "truetype:1:1:truetype" "composite:1:1:--packed composite")
    string(REGEX MATCH "^([^:]*):([^:]*):([^:]*):(.*)$" matched "${sample}")
    set(name ${CMAKE_MATCH_1})
    set(first ${CMAKE_MATCH_2})
    set(last ${CMAKE_MATCH_3})
    set(arguments ${CMAKE_MATCH_4})
    add_test(NAME extract_ghostscript_${name} COMMAND sh -c
      "cd '${CMAKE_BINARY_DIR}' && gs='${GHOSTSCRIPT}' && '$<TARGET_FILE:mkpdf>' ${arguments} gs-extract-${name}.pdf > /dev/null && '$<TARGET_FILE:minipdf>' --no-window gs-extract-${name}.pdf -e 'extract ${first}-${last} gs-extract-${name}-part.pdf' > /dev/null || exit 1; if \"$gs\" -dNOPAUSE -dBATCH -sDEVICE=nullpage gs-extract-${name}-part.pdf 2>&1 | grep -i -e 'were encountered' -e 'repaired or ignored' -e 'error'; then echo 'Ghostscript had to repair the new file'; exit 1; fi; \"$gs\" -q -dNOPAUSE -dBATCH -sDEVICE=txtwrite -sPDFPassword=owner -dFirstPage=${first} -dLastPage=${last} -sOutputFile=gs-extract-${name}.txt gs-extract-${name}.pdf > /dev/null 2>&1 && \"$gs\" -q -dNOPAUSE -dBATCH -sDEVICE=txtwrite -sOutputFile=gs-extract-${name}-part.txt gs-extract-${name}-part.pdf > /dev/null 2>&1 && test -s gs-extract-${name}.txt && cmp gs-extract-${name}.txt gs-extract-${name}-part.txt")
  endforeach()
endif()

# Highlights: some text of two pages marked into a new file and then some
# more into that file itself, which has to read as the book it was made
# from, with one more cross-reference section each time and nothing to warn
# of, and the same for a locked and packed file. Text that is not there
# fails and writes nothing.
add_test(NAME highlight_write COMMAND sh -c
  "cd '${CMAKE_BINARY_DIR}' && m='$<TARGET_FILE:minipdf>' && $m --no-window extract-book.pdf -e 'text 1-20' > highlight-book.txt || exit 1; for f in extract-book extract-locked; do rm -f highlight-$f.pdf; $m --no-window $f.pdf -e \"highlight 10-11 chapter highlight-$f.pdf\" | grep -q \"^wrote highlight-$f.pdf: 2 highlights on 2 pages, \" || exit 1; $m --no-window highlight-$f.pdf -e \"highlight 10 manual highlight-$f.pdf\" | grep -q \"^wrote highlight-$f.pdf: [0-9]* highlights* on page 10, \" || exit 1; cmp -s -n $(wc -c < $f.pdf) $f.pdf highlight-$f.pdf || { echo \"highlight-$f.pdf does not start with $f.pdf\"; exit 1; }; $m --no-window highlight-$f.pdf -e 'info' > highlight-$f-info.txt || exit 1; grep -q '^pages     20$' highlight-$f-info.txt && grep -q '^warnings  none$' highlight-$f-info.txt && grep -q ', 3 cross-reference sections$' highlight-$f-info.txt || { echo \"highlight-$f.pdf is not a sound file of twenty pages\"; exit 1; }; $m --no-window highlight-$f.pdf -e 'text 1-20' | cmp - highlight-book.txt || exit 1; $m --no-window highlight-$f.pdf -e \"highlight 10 Chapter highlight-$f.pdf\" | grep -q 'is left as it is: no new highlight$' || exit 1; test ! -e highlight-$f.pdf.part || exit 1; done; $m --no-window extract-book.pdf -e 'highlight 10 zebra highlight-none.pdf' 2> highlight-fail.txt; test $? -eq 1 || exit 1; grep -q '^minipdf: highlight: \"zebra\" is not in the text of page 10$' highlight-fail.txt && test ! -e highlight-none.pdf")
set_tests_properties(highlight_write PROPERTIES FIXTURES_REQUIRED extract)
# minipdf does not draw the highlights it writes, and reads them with the
# reader of the code that wrote them. So Ghostscript reads the files as
# well and draws the pages: every highlight has to be on its text, as the
# colour multiplied into the page, with nothing else on the page changed.
if(GHOSTSCRIPT AND PYTHON3)
  add_test(NAME highlight_ghostscript COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tests/highlight_with_ghostscript.py
    $<TARGET_FILE:minipdf> $<TARGET_FILE:mkpdf>)
  set_tests_properties(highlight_ghostscript PROPERTIES
    PASS_REGULAR_EXPRESSION "mkpdf book 20, page 12: 12 highlighted stretches.*mkpdf --lock 128 --packed book 20, page 7: 7 highlighted.*mkpdf --flate tour, page 3: 3 highlighted.*mkpdf truetype, page 1: 10 highlighted.*highlights show in Ghostscript where they were made")
endif()

# The pictures are PNG files packed by the project's own compressor, which
# the tests unpack with the project's own decompressor. So ImageMagick, where
# it is installed, reads them as well: each page of the sample file saved as
# PNG has to be, pixel for pixel, the same page saved as PPM, which is the
# pixels as they are.
find_program(IMAGEMAGICK convert)
message(STATUS "Tests have ImageMagick read the PNG files: ${IMAGEMAGICK}")
if(IMAGEMAGICK)
  add_test(NAME png_imagemagick COMMAND sh -c
    "cd '${CMAKE_BINARY_DIR}' && '$<TARGET_FILE:minipdf>' --no-window sample-tour.pdf -e 'save 1-4 png-tour.png 100; save 1-4 png-tour.ppm 100' > /dev/null || exit 1; for n in 1 2 3 4; do '${IMAGEMAGICK}' png-tour-$n.png png-tour-$n-read.ppm && cmp png-tour-$n-read.ppm png-tour-$n.ppm || exit 1; test $(wc -c < png-tour-$n.png) -lt $(($(wc -c < png-tour-$n.ppm) / 10)) || { echo \"png-tour-$n.png is not much smaller than the pixels\"; exit 1; }; done")
  set_tests_properties(png_imagemagick PROPERTIES FIXTURES_REQUIRED sample)
endif()
