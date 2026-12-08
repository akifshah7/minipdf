cmake_minimum_required(VERSION 3.20)
project(minipdf CXX)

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
  src/base/file.cpp
  src/base/inflate.cpp
  src/font/builtin.cpp
  src/font/metrics.cpp
  src/pdf/content.cpp
  src/pdf/document.cpp
  src/pdf/encoding.cpp
  src/pdf/filters.cpp
  src/pdf/font.cpp
  src/pdf/lexer.cpp
  src/pdf/object.cpp
  src/pdf/parser.cpp
  src/pdf/repair.cpp
  src/pdf/text.cpp
  src/render/glyphcache.cpp
  src/render/pixmap.cpp
  src/render/raster.cpp
  src/render/renderer.cpp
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

# Test tools: a PDF writer and a program that writes sample files with it.
add_library(pdfwriter STATIC tools/pdfwriter.cpp tools/deflate.cpp)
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
  tests/test_packed.cpp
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
  PASS_REGULAR_EXPRESSION "text       15 runs, 202 glyphs.*the page is damaged: its compressed data is damaged 346 bytes in")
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
function(add_exit_1_test kind commands reason)
  add_test(NAME broken_fail_${kind} COMMAND sh -c
    "out=$('$<TARGET_FILE:minipdf>' --no-window '${CMAKE_BINARY_DIR}/broken-${kind}.pdf' -e '${commands}' 2>&1); status=$?; echo \"$out\"; test $status -eq 1 && echo \"$out\" | grep -q '${reason}'")
  set_tests_properties(broken_fail_${kind} PROPERTIES FIXTURES_REQUIRED broken_${kind})
endfunction()
add_exit_1_test(truncated "page 3; text; page 4; text" "^minipdf: text: page 4 cannot be shown: the page (object 17) is missing")
add_exit_1_test(badpage "page 2; dump" "^minipdf: dump: page 2 cannot be shown: its content cannot be read: object 13 is not in the file")
add_exit_1_test(stub "info" "^minipdf: cannot open .*broken-stub.pdf: none of the 4 pages the file lists is in it")
add_exit_1_test(badobjects "page 2; text; page 3; text"
  "^minipdf: text: page 3 cannot be shown: the page cannot be read: object 16 is in the damaged part of object stream 22")

set_tests_properties(sample_write PROPERTIES FIXTURES_SETUP sample)
set_tests_properties(sample_read PROPERTIES FIXTURES_REQUIRED sample
  PASS_REGULAR_EXPRESSION "text       38 runs, 976 glyphs")
