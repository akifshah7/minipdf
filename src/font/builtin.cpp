#include "font/builtin.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <vector>

#include "render/raster.h"

namespace minipdf::font {

namespace {

// Glyph shapes. Units are thousandths of an em with the baseline at y = 0 and
// y up. The numbers are centre lines for a pen of radius 38, so a line at
// y = 38 sits on the baseline and one at y = 680 reaches the cap height.
//
//   M x y                  start a line
//   L x y                  straight piece
//   A cx cy rx ry a0 a1    arc of an ellipse from angle a0 to a1 (degrees,
//                          counter-clockwise positive), joined to the line so far
//   C x1 y1 x2 y2 x y      cubic curve
//   E cx cy rx ry          a whole ellipse
//
// `advance` is the width the shape is designed for (Helvetica's).
struct GlyphDef {
    char32_t code;
    int advance;
    const char* path;
};

const GlyphDef kGlyphs[] = {
    {' ', 278, ""},
    {'!', 278, "M 139 680 L 139 230 E 139 48 10 10"},
    {'"', 355, "M 115 680 L 115 480 M 240 680 L 240 480"},
    {'#', 556, "M 215 680 L 150 38 M 420 680 L 355 38 M 60 470 L 520 470 M 40 250 L 500 250"},
    {'$', 556, "A 278 505 185 145 30 270 A 278 214 200 146 90 -150 M 278 760 L 278 -50"},
    {'%', 889, "E 210 520 130 160 E 680 198 130 160 M 660 700 L 230 20"},
    {'&', 667, "M 620 38 L 192 522 A 300 565 115 125 200 -30 L 125 311 A 290 200 215 172 140 365 L 580 330"},
    {'\'', 191, "M 96 680 L 96 480"},
    {'(', 333, "A 887 255 777 777 145 215"},
    {')', 333, "A -554 255 777 777 35 -35"},
    {'*', 389, "M 195 680 L 195 440 M 90 620 L 300 500 M 300 620 L 90 500"},
    {'+', 584, "M 292 60 L 292 470 M 85 265 L 499 265"},
    {',', 278, "M 150 60 L 100 -100"},
    {'-', 333, "M 65 270 L 268 270"},
    {'.', 278, "E 139 48 10 10"},
    {'/', 278, "M 20 -10 L 258 700"},
    {'0', 556, "E 278 359 190 331"},
    {'1', 556, "M 150 550 L 310 680 L 310 38"},
    {'2', 556, "A 278 490 190 200 160 -48 L 85 38 L 480 38"},
    {'3', 556, "A 270 525 170 165 150 -90 A 270 194 195 166 90 -150"},
    {'4', 556, "M 400 38 L 400 680 L 60 220 L 510 220"},
    {'5', 556, "M 470 680 L 150 680 L 113 376 A 270 240 205 212 140 -150"},
    {'6', 556, "M 430 660 C 250 700 95 520 95 235 E 285 235 190 207"},
    {'7', 556, "M 70 680 L 490 680 L 220 38"},
    {'8', 556, "E 278 525 160 165 E 278 194 195 166"},
    {'9', 556, "M 126 58 C 306 18 461 198 461 483 E 271 483 190 207"},
    {':', 278, "E 139 48 10 10 E 139 440 10 10"},
    {';', 278, "E 139 440 10 10 M 150 60 L 100 -100"},
    {'<', 584, "M 500 480 L 80 265 L 500 50"},
    {'=', 584, "M 80 360 L 504 360 M 80 170 L 504 170"},
    {'>', 584, "M 84 480 L 504 265 L 84 50"},
    {'?', 556, "A 278 505 180 185 170 -45 C 345 312 278 300 278 215 E 278 48 10 10"},
    {'@', 1015, "E 490 290 140 160 M 630 450 L 630 230 A 778 230 148 110 180 360 A 507 290 420 400 -8 300"},
    {'A', 667, "M 52 38 L 333 680 L 615 38 M 140 240 L 526 240"},
    {'B', 667, "M 117 38 L 117 680 A 400 525 155 155 90 -90 L 117 370 M 400 370 A 410 204 185 166 90 -90 L 117 38"},
    {'C', 722, "A 375 359 292 331 42 318"},
    {'D', 722, "M 124 38 L 124 680 A 330 359 300 321 90 -90 L 124 38"},
    {'E', 667, "M 585 680 L 124 680 L 124 38 L 595 38 M 124 370 L 550 370"},
    {'F', 611, "M 560 680 L 124 680 L 124 38 M 124 360 L 510 360"},
    {'G', 778, "A 395 359 310 331 42 360 L 430 359"},
    {'H', 722, "M 119 38 L 119 680 M 603 38 L 603 680 M 119 370 L 603 370"},
    {'I', 278, "M 139 38 L 139 680"},
    {'J', 500, "M 385 680 L 385 200 A 215 200 170 172 0 -160"},
    {'K', 667, "M 119 38 L 119 680 M 600 680 L 119 290 M 280 420 L 620 38"},
    {'L', 556, "M 124 680 L 124 38 L 520 38"},
    {'M', 833, "M 119 38 L 119 680 L 416 38 L 714 680 L 714 38"},
    {'N', 722, "M 119 38 L 119 680 L 603 38 L 603 680"},
    {'O', 778, "E 389 359 312 331"},
    {'P', 667, "M 124 38 L 124 680 A 395 505 190 175 90 -90 L 124 330"},
    {'Q', 778, "E 389 359 312 331 M 470 180 L 700 10"},
    {'R', 722, "M 124 38 L 124 680 A 420 512 190 168 90 -90 L 124 344 M 430 344 L 640 38"},
    {'S', 667, "A 333 520 230 170 30 270 A 333 189 250 161 90 -150"},
    {'T', 611, "M 40 680 L 571 680 M 305 680 L 305 38"},
    {'U', 722, "M 119 680 L 119 280 A 361 280 242 252 180 360 L 603 680"},
    {'V', 667, "M 50 680 L 333 38 L 617 680"},
    {'W', 944, "M 45 680 L 250 38 L 472 680 L 694 38 L 899 680"},
    {'X', 667, "M 60 680 L 607 38 M 607 680 L 60 38"},
    {'Y', 667, "M 50 680 L 333 300 L 617 680 M 333 300 L 333 38"},
    {'Z', 611, "M 70 680 L 545 680 L 62 38 L 560 38"},
    {'[', 278, "M 230 700 L 110 700 L 110 -170 L 230 -170"},
    {'\\', 278, "M 20 700 L 258 -10"},
    {']', 278, "M 48 700 L 168 700 L 168 -170 L 48 -170"},
    {'^', 469, "M 50 380 L 234 680 L 419 380"},
    {'_', 556, "M 20 -100 L 536 -100"},
    {'`', 333, "M 80 720 L 220 600"},
    {'a', 556, "M 440 38 L 440 340 A 270 340 170 153 0 150 M 440 300 L 245 300 A 245 165 175 135 90 330 L 440 130"},
    {'b', 556, "M 103 680 L 103 38 E 290 262 187 231"},
    {'c', 500, "A 265 262 195 231 45 315"},
    {'d', 556, "M 453 680 L 453 38 E 266 262 187 231"},
    {'e', 556, "M 88 262 L 468 262 A 278 262 190 231 0 318"},
    {'f', 278, "M 125 38 L 125 570 A 225 570 100 110 180 90 M 30 485 L 240 485"},
    {'g', 556, "M 453 485 L 453 -10 A 266 -10 187 160 0 -150 E 266 262 187 231"},
    {'h', 556, "M 103 680 L 103 38 M 103 300 A 278 300 175 193 180 0 L 453 38"},
    {'i', 222, "M 111 38 L 111 485 E 111 650 10 10"},
    {'j', 222, "M 111 485 L 111 -60 A 1 -60 110 110 0 -80 E 111 650 10 10"},
    {'k', 500, "M 103 680 L 103 38 M 440 485 L 103 200 M 230 308 L 460 38"},
    {'l', 222, "M 111 680 L 111 38"},
    {'m', 833, "M 103 485 L 103 38 M 103 310 A 259.5 310 156.5 183 180 0 L 416 38 M 416 310 A 573 310 157 183 180 0 L 730 38"},
    {'n', 556, "M 103 485 L 103 38 M 103 300 A 278 300 175 193 180 0 L 453 38"},
    {'o', 556, "E 278 262 197 231"},
    {'p', 556, "M 103 485 L 103 -170 E 290 262 187 231"},
    {'q', 556, "M 453 485 L 453 -170 E 266 262 187 231"},
    {'r', 333, "M 103 485 L 103 38 M 103 300 A 253 300 150 185 180 75"},
    {'s', 500, "A 250 378 165 115 25 270 A 250 146.5 180 116.5 90 -155"},
    {'t', 278, "M 125 640 L 125 130 A 225 130 100 100 180 275 M 30 485 L 245 485"},
    {'u', 556, "M 103 485 L 103 222 A 278 222 175 192 180 360 M 453 485 L 453 38"},
    {'v', 500, "M 45 485 L 250 38 L 455 485"},
    {'w', 722, "M 40 485 L 195 38 L 361 485 L 527 38 L 682 485"},
    {'x', 500, "M 55 485 L 445 38 M 445 485 L 55 38"},
    {'y', 500, "M 45 485 L 250 38 M 455 485 L 155 -170"},
    {'z', 500, "M 60 485 L 440 485 L 55 38 L 450 38"},
    {'{', 334, "M 260 700 C 120 700 220 265 70 265 C 220 265 120 -170 260 -170"},
    {'|', 260, "M 130 720 L 130 -190"},
    {'}', 334, "M 74 700 C 214 700 114 265 264 265 C 114 265 214 -170 74 -170"},
    {'~', 584, "M 80 235 C 150 340 230 330 292 265 C 354 200 434 190 504 295"},
    {0x00B0, 400, "E 200 560 80 80"},                                            // degree
    {0x2013, 556, "M 40 270 L 516 270"},                                         // en dash
    {0x2014, 1000, "M 40 270 L 960 270"},                                        // em dash
    {0x2022, 350, "E 175 350 40 40"},                                            // bullet
    {0x2026, 1000, "E 167 48 10 10 E 500 48 10 10 E 833 48 10 10"},              // ellipsis
    {0xFB01, 500, "M 125 38 L 125 570 A 225 570 100 110 180 90 M 30 485 L 240 485 M 389 38 L 389 485 E 389 650 10 10"},  // fi
    {0xFB02, 500, "M 125 38 L 125 570 A 225 570 100 110 180 90 M 30 485 L 240 485 M 389 38 L 389 680"},                  // fl

    // Accents, as characters of their own and as the marks of the accented
    // letters below. They are drawn for a lower-case letter 333 wide.
    {0x00A8, 333, "E 87 670 10 10 E 247 670 10 10"},                             // dieresis
    {0x00AF, 333, "M 57 665 L 277 665"},                                         // macron
    {0x00B4, 333, "M 228 730 L 118 610"},                                        // acute
    {0x00B8, 333, "M 175 0 L 150 -75 A 110 -120 70 55 35 -140"},                 // cedilla
    {0x02C6, 333, "M 67 610 L 167 730 L 267 610"},                               // circumflex
    {0x02C7, 333, "M 67 730 L 167 610 L 267 730"},                               // caron
    {0x02D8, 333, "M 78 702 A 167 740 95 110 200 340"},                          // breve
    {0x02D9, 333, "E 167 670 10 10"},                                            // dot above
    {0x02DA, 333, "E 167 690 62 62"},                                            // ring
    {0x02DB, 333, "M 215 20 C 150 -40 130 -120 240 -130"},                       // ogonek
    {0x02DC, 333, "M 52 640 C 95 740 140 720 167 675 C 194 630 239 610 282 710"},  // tilde
    {0x02DD, 333, "M 150 730 L 80 610 M 280 730 L 210 610"},                     // double acute
    {0x0326, 333, "M 175 -80 L 140 -190"},                                       // comma below (a mark only)

    // Latin letters that are not a letter and an accent.
    {0x00C6, 1000, "M 52 38 L 480 680 L 940 680 M 480 680 L 480 38 L 950 38 M 480 370 L 900 370 M 187 240 L 480 240"},  // AE
    {0x00D0, 722, "M 124 38 L 124 680 A 330 359 300 321 90 -90 L 124 38 M 30 370 L 330 370"},                            // Eth
    {0x00D8, 778, "E 389 359 312 331 M 90 0 L 690 720"},                                                                 // Oslash
    {0x00DE, 667, "M 124 38 L 124 680 M 124 540 A 395 380 190 160 90 -90 L 124 220"},                                    // Thorn
    {0x00DF, 611, "M 103 38 L 103 530 A 258 530 155 150 180 -40 L 300 380 A 300 209 178 171 90 -120"},                   // germandbls
    {0x00E6, 889, "M 440 38 L 440 340 A 270 340 170 153 0 150 M 440 300 L 245 300 A 245 165 175 135 90 330 L 440 130 "
                  "M 440 262 L 820 262 A 630 262 190 231 0 318"},                                                        // ae
    {0x00F0, 556, "E 278 235 190 205 M 468 235 C 468 470 380 610 200 690 M 190 590 L 400 680"},                          // eth
    {0x00F8, 556, "E 278 262 197 231 M 85 0 L 470 525"},                                                                 // oslash
    {0x00FE, 556, "M 103 680 L 103 -170 E 290 262 187 231"},                                                             // thorn
    {0x0131, 222, "M 111 38 L 111 485"},                                                                                 // dotless i
    {0x0237, 222, "M 111 485 L 111 -60 A 1 -60 110 110 0 -80"},                                                          // dotless j
    {0x0141, 556, "M 124 680 L 124 38 L 520 38 M 30 290 L 290 440"},                                                     // Lslash
    {0x0142, 222, "M 111 680 L 111 38 M 30 300 L 192 420"},                                                              // lslash
    {0x0152, 1000, "M 930 680 L 330 680 A 330 359 250 321 90 270 L 940 38 M 520 680 L 520 38 M 520 370 L 880 370"},      // OE
    {0x0153, 944, "E 260 262 180 231 M 440 262 L 850 262 A 645 262 205 231 0 318"},                                      // oe
    {0x0192, 556, "M 60 -150 C 200 -170 230 -60 260 200 L 300 560 C 320 700 400 720 500 690 M 150 420 L 430 420"},       // florin

    // Punctuation and signs of the Latin encodings.
    {0x00A1, 278, "M 139 -170 L 139 280 E 139 462 10 10"},                                         // exclamdown
    {0x00A2, 556, "A 290 262 180 231 45 315 M 290 600 L 290 -80"},                                 // cent
    {0x00A3, 556, "M 470 600 A 330 520 140 160 30 180 L 190 38 M 80 38 L 480 38 M 90 330 L 380 330"},  // sterling
    {0x00A4, 556, "E 278 330 150 150 M 110 498 L 172 436 M 446 498 L 384 436 M 110 162 L 172 224 M 446 162 L 384 224"},  // currency
    {0x00A5, 556, "M 60 680 L 278 340 L 496 680 M 278 340 L 278 38 M 110 340 L 446 340 M 110 200 L 446 200"},  // yen
    {0x00A6, 260, "M 130 720 L 130 360 M 130 170 L 130 -190"},                                     // brokenbar
    {0x00A7, 556, "A 278 560 140 115 30 270 E 278 330 150 115 M 278 215 A 278 100 140 115 90 -150"},  // section
    {0x00A9, 737, "E 368 340 330 330 A 368 340 160 170 45 315"},                                   // copyright
    {0x00AA, 370, "E 170 560 105 115 M 275 680 L 275 440 M 60 380 L 310 380"},                     // ordfeminine
    {0x00AB, 556, "M 250 420 L 110 262 L 250 105 M 440 420 L 300 262 L 440 105"},                  // guillemotleft
    {0x00AC, 584, "M 80 330 L 504 330 L 504 150"},                                                 // logicalnot
    {0x00AE, 737, "E 368 340 330 330 M 260 170 L 260 510 A 380 425 95 85 90 -90 L 260 340 M 385 340 L 480 170"},  // registered
    {0x00B1, 584, "M 292 150 L 292 520 M 85 335 L 499 335 M 85 60 L 499 60"},                      // plusminus
    {0x00B2, 333, "A 167 585 95 100 160 -48 L 70 400 L 268 400"},                                  // twosuperior
    {0x00B3, 333, "A 163 610 85 78 150 -90 A 163 462 98 70 90 -150"},                              // threesuperior
    {0x00B5, 556, "M 103 485 L 103 -170 M 103 222 A 278 222 175 192 180 360 M 453 485 L 453 38"},  // mu
    {0x00B6, 537, "M 400 -100 L 400 680 L 250 680 A 250 520 170 160 90 270 L 300 360 M 300 680 L 300 -100"},  // paragraph
    {0x00B7, 278, "E 139 262 10 10"},                                                              // periodcentered
    {0x00B9, 333, "M 100 610 L 185 680 L 185 400"},                                                // onesuperior
    {0x00BA, 365, "E 182 560 105 115 M 60 380 L 305 380"},                                         // ordmasculine
    {0x00BB, 556, "M 116 420 L 256 262 L 116 105 M 306 420 L 446 262 L 306 105"},                  // guillemotright
    {0x00BC, 834, "M 100 610 L 185 680 L 185 400 M 600 700 L 230 -20 M 710 0 L 710 280 L 560 85 L 770 85"},  // onequarter
    {0x00BD, 834, "M 100 610 L 185 680 L 185 400 M 600 700 L 230 -20 A 660 185 95 95 160 -45 L 565 0 L 765 0"},  // onehalf
    {0x00BE, 834, "A 163 610 85 78 150 -90 A 163 462 98 70 90 -150 M 620 700 L 250 -20 M 710 0 L 710 280 L 560 85 L 770 85"},  // threequarters
    {0x00BF, 556, "A 278 5 180 185 -170 45 C 345 198 278 210 278 295 E 278 462 10 10"},            // questiondown
    {0x00D7, 584, "M 110 440 L 474 90 M 474 440 L 110 90"},                                        // multiply
    {0x00F7, 584, "M 85 265 L 499 265 E 292 440 10 10 E 292 90 10 10"},                            // divide
    {0x2018, 222, "M 85 680 L 135 520"},                                                           // quoteleft
    {0x2019, 222, "M 137 680 L 87 520"},                                                           // quoteright
    {0x201A, 222, "M 137 90 L 87 -70"},                                                            // quotesinglbase
    {0x201C, 333, "M 60 680 L 110 520 M 200 680 L 250 520"},                                       // quotedblleft
    {0x201D, 333, "M 130 680 L 80 520 M 270 680 L 220 520"},                                       // quotedblright
    {0x201E, 333, "M 130 90 L 80 -70 M 270 90 L 220 -70"},                                         // quotedblbase
    {0x2020, 556, "M 278 680 L 278 -150 M 110 480 L 446 480"},                                     // dagger
    {0x2021, 556, "M 278 680 L 278 -150 M 110 500 L 446 500 M 110 60 L 446 60"},                   // daggerdbl
    {0x2030, 1000, "E 180 520 110 160 E 510 198 110 160 E 820 198 110 160 M 560 700 L 170 20"},    // perthousand
    {0x2039, 333, "M 220 420 L 100 262 L 220 105"},                                                // guilsinglleft
    {0x203A, 333, "M 113 420 L 233 262 L 113 105"},                                                // guilsinglright
    {0x20AC, 556, "A 320 340 230 310 50 310 M 40 420 L 400 420 M 40 270 L 370 270"},               // Euro
    {0x2122, 1000, "M 110 680 L 370 680 M 240 680 L 240 400 M 470 400 L 470 680 L 620 480 L 770 680 L 770 400"},  // trademark
    {0x2212, 584, "M 85 265 L 499 265"},                                                           // minus

    // Mathematical signs of Mac OS Roman and the Symbol font.
    {0x2200, 713, "M 52 680 L 356 38 L 661 680 M 150 470 L 563 470"},                              // universal
    {0x2202, 494, "M 130 640 C 280 720 410 560 400 250 E 232 232 168 195"},                        // partialdiff
    {0x2203, 549, "M 80 680 L 470 680 L 470 38 L 80 38 M 470 359 L 130 359"},                      // existential
    {0x2205, 823, "E 411 340 300 320 M 150 -20 L 680 700"},                                        // emptyset
    {0x2206, 612, "M 40 38 L 306 680 L 572 38 L 40 38"},                                           // Delta
    {0x2207, 713, "M 40 680 L 673 680 L 356 38 L 40 680"},                                         // gradient
    {0x2208, 713, "M 620 580 L 380 580 A 380 330 290 250 90 270 L 620 80 M 90 330 L 620 330"},     // element
    {0x220B, 439, "M 40 580 L 150 580 A 150 330 250 250 90 -90 L 40 80 M 400 330 L 40 330"},       // suchthat
    {0x220F, 823, "M 60 680 L 763 680 M 190 680 L 190 -20 M 633 680 L 633 -20"},                   // product
    {0x2211, 713, "M 600 680 L 110 680 L 370 330 L 110 -20 L 610 -20"},                            // summation
    {0x221A, 549, "M 40 320 L 130 350 L 265 38 L 500 720"},                                        // radical
    {0x221D, 713, "M 640 430 C 480 430 420 100 250 100 C 130 100 80 180 80 265 C 80 350 130 430 250 430 C 420 430 480 100 640 100"},  // proportional
    {0x221E, 713, "E 215 265 140 130 E 498 265 140 130"},                                          // infinity
    {0x2220, 768, "M 680 680 L 80 38 L 700 38"},                                                   // angle
    {0x2227, 603, "M 60 38 L 301 500 L 542 38"},                                                   // logicaland
    {0x2228, 603, "M 60 500 L 301 38 L 542 500"},                                                  // logicalor
    {0x2229, 768, "M 100 38 L 100 300 A 384 300 284 280 180 0 L 668 38"},                          // intersection
    {0x222A, 768, "M 100 600 L 100 320 A 384 320 284 280 180 360 L 668 600"},                      // union
    {0x222B, 274, "M 30 -150 C 137 -170 137 -100 137 100 L 137 500 C 137 700 137 760 244 740"},    // integral
    {0x223C, 549, "M 60 235 C 130 340 200 330 274 265 C 350 200 420 190 489 295"},                 // similar
    {0x2245, 549, "M 60 420 C 130 520 200 510 274 455 C 350 400 420 390 489 490 M 60 280 L 489 280 M 60 130 L 489 130"},  // congruent
    {0x2248, 549, "M 60 330 C 130 430 200 420 274 365 C 350 310 420 300 489 400 M 60 150 C 130 250 200 240 274 185 C 350 130 420 120 489 220"},  // approxequal
    {0x2260, 549, "M 60 360 L 489 360 M 60 170 L 489 170 M 380 520 L 170 10"},                     // notequal
    {0x2261, 549, "M 60 430 L 489 430 M 60 265 L 489 265 M 60 100 L 489 100"},                     // equivalence
    {0x2264, 549, "M 470 500 L 80 330 L 470 160 M 80 60 L 470 60"},                                // lessequal
    {0x2265, 549, "M 80 500 L 470 330 L 80 160 M 80 60 L 470 60"},                                 // greaterequal
    {0x2282, 713, "M 620 580 L 370 580 A 370 330 280 250 90 270 L 620 80"},                        // propersubset
    {0x2283, 713, "M 90 580 L 340 580 A 340 330 280 250 90 -90 L 90 80"},                          // propersuperset
    {0x22C5, 250, "E 125 265 10 10"},                                                              // dotmath
    {0x2190, 987, "M 60 265 L 930 265 M 250 440 L 60 265 L 250 90"},                               // arrowleft
    {0x2191, 603, "M 301 -100 L 301 720 M 120 530 L 301 720 L 482 530"},                           // arrowup
    {0x2192, 987, "M 60 265 L 930 265 M 740 440 L 930 265 L 740 90"},                              // arrowright
    {0x2193, 603, "M 301 720 L 301 -100 M 120 90 L 301 -100 L 482 90"},                            // arrowdown
    {0x2194, 1042, "M 60 265 L 980 265 M 250 440 L 60 265 L 250 90 M 790 440 L 980 265 L 790 90"}, // arrowboth
    {0x2032, 247, "M 160 700 L 90 480"},                                                           // minute
    {0x2033, 411, "M 160 700 L 90 480 M 320 700 L 250 480"},                                       // second
    {0x25CA, 494, "M 247 700 L 60 340 L 247 -20 L 434 340 L 247 700"},                             // lozenge

    // Greek, for the Symbol font. The capitals that look like Latin ones are
    // among the look-alikes below.
    {0x0393, 603, "M 124 38 L 124 680 L 560 680"},                                                 // Gamma
    {0x0398, 741, "E 370 359 300 331 M 200 359 L 540 359"},                                        // Theta
    {0x039B, 686, "M 52 38 L 343 680 L 634 38"},                                                   // Lambda
    {0x039E, 645, "M 80 680 L 565 680 M 150 359 L 495 359 M 70 38 L 575 38"},                      // Xi
    {0x03A0, 768, "M 60 680 L 708 680 M 150 680 L 150 38 M 618 680 L 618 38"},                     // Pi
    {0x03A3, 592, "M 540 680 L 70 680 L 320 359 L 70 38 L 550 38"},                                // Sigma
    {0x03A6, 763, "E 381 359 290 220 M 381 680 L 381 38"},                                         // Phi
    {0x03A8, 795, "M 90 680 L 90 480 A 397 480 307 250 180 360 L 704 680 M 397 680 L 397 38"},     // Psi
    {0x03A9, 768, "M 80 38 L 290 38 C 60 200 80 680 384 680 C 688 680 708 200 478 38 L 688 38"},   // Omega
    {0x03B1, 631, "E 265 262 185 231 M 450 485 L 450 150 C 450 80 500 38 580 50"},                 // alpha
    {0x03B2, 549, "M 90 -170 L 90 540 A 255 540 165 140 180 -60 A 270 210 190 172 90 -160"},       // beta
    {0x03B3, 411, "M 30 485 L 205 60 L 380 485 M 205 60 L 205 -170"},                              // gamma
    {0x03B4, 494, "E 247 232 172 200 M 150 400 C 60 560 150 700 400 660"},                         // delta
    {0x03B5, 439, "A 245 372 135 113 50 270 A 245 148 150 110 90 310"},                            // epsilon
    {0x03B6, 494, "M 80 680 L 400 680 C 150 500 60 300 110 150 C 150 50 380 80 380 -20 C 380 -100 300 -130 250 -120"},  // zeta
    {0x03B7, 603, "M 103 485 L 103 38 M 103 300 A 290 300 187 193 180 0 L 477 -170"},              // eta
    {0x03B8, 521, "E 260 359 170 331 M 90 359 L 430 359"},                                         // theta
    {0x03B9, 329, "M 130 485 L 130 130 A 220 130 90 92 180 290"},                                  // iota
    {0x03BA, 549, "M 103 485 L 103 38 M 460 485 L 103 230 M 240 330 L 480 38"},                    // kappa
    {0x03BB, 549, "M 60 680 L 500 38 M 275 370 L 50 38"},                                          // lambda
    {0x03BD, 521, "M 45 485 L 250 38 C 400 200 470 350 470 485"},                                  // nu
    {0x03BE, 493, "M 100 680 L 400 680 M 380 680 C 100 640 100 420 330 400 C 60 380 40 60 300 40 C 400 30 420 -60 330 -130"},  // xi
    {0x03C0, 549, "M 40 485 L 510 485 M 180 485 L 180 38 M 380 485 L 380 38"},                     // pi
    {0x03C1, 549, "M 95 -170 L 95 262 E 288 262 193 231"},                                         // rho
    {0x03C2, 439, "M 390 430 A 250 310 170 175 45 250 C 330 100 420 40 330 -120"},                 // final sigma
    {0x03C3, 603, "E 270 262 190 223 M 270 485 L 570 485"},                                        // sigma
    {0x03C4, 439, "M 40 485 L 400 485 M 215 485 L 215 130 A 305 130 90 92 180 290"},               // tau
    {0x03C5, 576, "M 90 485 L 90 230 A 288 230 198 200 180 360 L 486 485"},                        // upsilon
    {0x03C6, 521, "E 260 262 190 231 M 260 680 L 260 -170"},                                       // phi
    {0x03C7, 549, "M 40 485 L 500 -170 M 500 485 L 40 -170"},                                      // chi
    {0x03C8, 686, "M 90 485 L 90 260 A 343 260 253 230 180 360 L 596 485 M 343 680 L 343 -170"},   // psi
    {0x03C9, 686, "M 130 485 C 20 300 60 38 200 38 C 300 38 343 150 343 300 C 343 150 386 38 486 38 C 626 38 666 300 556 485"},  // omega
};

// Accented letters: a letter with a mark from above set over or under it.
// {character, letter, mark, shift of the mark to the right and upwards}. A
// capital or a tall letter carries its mark 195 higher. The list was made
// from the decompositions in the Unicode character data.
const struct { char32_t code, base, mark; int dx, dy; } kComposites[] = {
    {0x00C0, 0x0041, 0x0060, 0, 195}, {0x00C1, 0x0041, 0x00B4, 0, 195}, {0x00C2, 0x0041, 0x02C6, 0, 195},
    {0x00C3, 0x0041, 0x02DC, 0, 195}, {0x00C4, 0x0041, 0x00A8, 0, 195}, {0x00C5, 0x0041, 0x02DA, 0, 195},
    {0x00C7, 0x0043, 0x00B8, 0, 0}, {0x00C8, 0x0045, 0x0060, 0, 195}, {0x00C9, 0x0045, 0x00B4, 0, 195},
    {0x00CA, 0x0045, 0x02C6, 0, 195}, {0x00CB, 0x0045, 0x00A8, 0, 195}, {0x00CC, 0x0049, 0x0060, 0, 195},
    {0x00CD, 0x0049, 0x00B4, 0, 195}, {0x00CE, 0x0049, 0x02C6, 0, 195}, {0x00CF, 0x0049, 0x00A8, 0, 195},
    {0x00D1, 0x004E, 0x02DC, 0, 195}, {0x00D2, 0x004F, 0x0060, 0, 195}, {0x00D3, 0x004F, 0x00B4, 0, 195},
    {0x00D4, 0x004F, 0x02C6, 0, 195}, {0x00D5, 0x004F, 0x02DC, 0, 195}, {0x00D6, 0x004F, 0x00A8, 0, 195},
    {0x00D9, 0x0055, 0x0060, 0, 195}, {0x00DA, 0x0055, 0x00B4, 0, 195}, {0x00DB, 0x0055, 0x02C6, 0, 195},
    {0x00DC, 0x0055, 0x00A8, 0, 195}, {0x00DD, 0x0059, 0x00B4, 0, 195}, {0x00E0, 0x0061, 0x0060, 0, 0},
    {0x00E1, 0x0061, 0x00B4, 0, 0}, {0x00E2, 0x0061, 0x02C6, 0, 0}, {0x00E3, 0x0061, 0x02DC, 0, 0},
    {0x00E4, 0x0061, 0x00A8, 0, 0}, {0x00E5, 0x0061, 0x02DA, 0, 0}, {0x00E7, 0x0063, 0x00B8, 0, 0},
    {0x00E8, 0x0065, 0x0060, 0, 0}, {0x00E9, 0x0065, 0x00B4, 0, 0}, {0x00EA, 0x0065, 0x02C6, 0, 0},
    {0x00EB, 0x0065, 0x00A8, 0, 0}, {0x00EC, 0x0131, 0x0060, 0, 0}, {0x00ED, 0x0131, 0x00B4, 0, 0},
    {0x00EE, 0x0131, 0x02C6, 0, 0}, {0x00EF, 0x0131, 0x00A8, 0, 0}, {0x00F1, 0x006E, 0x02DC, 0, 0},
    {0x00F2, 0x006F, 0x0060, 0, 0}, {0x00F3, 0x006F, 0x00B4, 0, 0}, {0x00F4, 0x006F, 0x02C6, 0, 0},
    {0x00F5, 0x006F, 0x02DC, 0, 0}, {0x00F6, 0x006F, 0x00A8, 0, 0}, {0x00F9, 0x0075, 0x0060, 0, 0},
    {0x00FA, 0x0075, 0x00B4, 0, 0}, {0x00FB, 0x0075, 0x02C6, 0, 0}, {0x00FC, 0x0075, 0x00A8, 0, 0},
    {0x00FD, 0x0079, 0x00B4, 0, 0}, {0x00FF, 0x0079, 0x00A8, 0, 0}, {0x0100, 0x0041, 0x00AF, 0, 195},
    {0x0101, 0x0061, 0x00AF, 0, 0}, {0x0102, 0x0041, 0x02D8, 0, 195}, {0x0103, 0x0061, 0x02D8, 0, 0},
    {0x0104, 0x0041, 0x02DB, 200, 0}, {0x0105, 0x0061, 0x02DB, 105, 0}, {0x0106, 0x0043, 0x00B4, 0, 195},
    {0x0107, 0x0063, 0x00B4, 0, 0}, {0x0108, 0x0043, 0x02C6, 0, 195}, {0x0109, 0x0063, 0x02C6, 0, 0},
    {0x010A, 0x0043, 0x02D9, 0, 195}, {0x010B, 0x0063, 0x02D9, 0, 0}, {0x010C, 0x0043, 0x02C7, 0, 195},
    {0x010D, 0x0063, 0x02C7, 0, 0}, {0x010E, 0x0044, 0x02C7, 0, 195}, {0x0112, 0x0045, 0x00AF, 0, 195},
    {0x0113, 0x0065, 0x00AF, 0, 0}, {0x0114, 0x0045, 0x02D8, 0, 195}, {0x0115, 0x0065, 0x02D8, 0, 0},
    {0x0116, 0x0045, 0x02D9, 0, 195}, {0x0117, 0x0065, 0x02D9, 0, 0}, {0x0118, 0x0045, 0x02DB, 150, 0},
    {0x0119, 0x0065, 0x02DB, 60, 0}, {0x011A, 0x0045, 0x02C7, 0, 195}, {0x011B, 0x0065, 0x02C7, 0, 0},
    {0x011C, 0x0047, 0x02C6, 0, 195}, {0x011D, 0x0067, 0x02C6, 0, 0}, {0x011E, 0x0047, 0x02D8, 0, 195},
    {0x011F, 0x0067, 0x02D8, 0, 0}, {0x0120, 0x0047, 0x02D9, 0, 195}, {0x0121, 0x0067, 0x02D9, 0, 0},
    {0x0122, 0x0047, 0x0326, 0, 0}, {0x0123, 0x0067, 0x0326, 0, 0}, {0x0124, 0x0048, 0x02C6, 0, 195},
    {0x0125, 0x0068, 0x02C6, 0, 195}, {0x0128, 0x0049, 0x02DC, 0, 195}, {0x0129, 0x0131, 0x02DC, 0, 0},
    {0x012A, 0x0049, 0x00AF, 0, 195}, {0x012B, 0x0131, 0x00AF, 0, 0}, {0x012C, 0x0049, 0x02D8, 0, 195},
    {0x012D, 0x0131, 0x02D8, 0, 0}, {0x012E, 0x0049, 0x02DB, 0, 0}, {0x012F, 0x0069, 0x02DB, 0, 0},
    {0x0130, 0x0049, 0x02D9, 0, 195}, {0x0134, 0x004A, 0x02C6, 0, 195}, {0x0135, 0x0237, 0x02C6, 0, 0},
    {0x0136, 0x004B, 0x0326, 0, 0}, {0x0137, 0x006B, 0x0326, 0, 0}, {0x0139, 0x004C, 0x00B4, 0, 195},
    {0x013A, 0x006C, 0x00B4, 0, 195}, {0x013B, 0x004C, 0x0326, 0, 0}, {0x013C, 0x006C, 0x0326, 0, 0},
    {0x0143, 0x004E, 0x00B4, 0, 195}, {0x0144, 0x006E, 0x00B4, 0, 0}, {0x0145, 0x004E, 0x0326, 0, 0},
    {0x0146, 0x006E, 0x0326, 0, 0}, {0x0147, 0x004E, 0x02C7, 0, 195}, {0x0148, 0x006E, 0x02C7, 0, 0},
    {0x014C, 0x004F, 0x00AF, 0, 195}, {0x014D, 0x006F, 0x00AF, 0, 0}, {0x014E, 0x004F, 0x02D8, 0, 195},
    {0x014F, 0x006F, 0x02D8, 0, 0}, {0x0150, 0x004F, 0x02DD, 0, 195}, {0x0151, 0x006F, 0x02DD, 0, 0},
    {0x0154, 0x0052, 0x00B4, 0, 195}, {0x0155, 0x0072, 0x00B4, 0, 0}, {0x0156, 0x0052, 0x0326, 0, 0},
    {0x0157, 0x0072, 0x0326, 0, 0}, {0x0158, 0x0052, 0x02C7, 0, 195}, {0x0159, 0x0072, 0x02C7, 0, 0},
    {0x015A, 0x0053, 0x00B4, 0, 195}, {0x015B, 0x0073, 0x00B4, 0, 0}, {0x015C, 0x0053, 0x02C6, 0, 195},
    {0x015D, 0x0073, 0x02C6, 0, 0}, {0x015E, 0x0053, 0x00B8, 0, 0}, {0x015F, 0x0073, 0x00B8, 0, 0},
    {0x0160, 0x0053, 0x02C7, 0, 195}, {0x0161, 0x0073, 0x02C7, 0, 0}, {0x0162, 0x0054, 0x00B8, 0, 0},
    {0x0163, 0x0074, 0x00B8, 0, 0}, {0x0164, 0x0054, 0x02C7, 0, 195}, {0x0168, 0x0055, 0x02DC, 0, 195},
    {0x0169, 0x0075, 0x02DC, 0, 0}, {0x016A, 0x0055, 0x00AF, 0, 195}, {0x016B, 0x0075, 0x00AF, 0, 0},
    {0x016C, 0x0055, 0x02D8, 0, 195}, {0x016D, 0x0075, 0x02D8, 0, 0}, {0x016E, 0x0055, 0x02DA, 0, 195},
    {0x016F, 0x0075, 0x02DA, 0, 0}, {0x0170, 0x0055, 0x02DD, 0, 195}, {0x0171, 0x0075, 0x02DD, 0, 0},
    {0x0172, 0x0055, 0x02DB, 0, 0}, {0x0173, 0x0075, 0x02DB, 110, 0}, {0x0174, 0x0057, 0x02C6, 0, 195},
    {0x0175, 0x0077, 0x02C6, 0, 0}, {0x0176, 0x0059, 0x02C6, 0, 195}, {0x0177, 0x0079, 0x02C6, 0, 0},
    {0x0178, 0x0059, 0x00A8, 0, 195}, {0x0179, 0x005A, 0x00B4, 0, 195}, {0x017A, 0x007A, 0x00B4, 0, 0},
    {0x017B, 0x005A, 0x02D9, 0, 195}, {0x017C, 0x007A, 0x02D9, 0, 0}, {0x017D, 0x005A, 0x02C7, 0, 195},
    {0x017E, 0x007A, 0x02C7, 0, 0}, {0x1E02, 0x0042, 0x02D9, 0, 195}, {0x1E03, 0x0062, 0x02D9, 0, 195},
    {0x1E0A, 0x0044, 0x02D9, 0, 195}, {0x1E0B, 0x0064, 0x02D9, 0, 195}, {0x1E10, 0x0044, 0x00B8, 0, 0},
    {0x1E11, 0x0064, 0x00B8, 0, 0}, {0x1E1E, 0x0046, 0x02D9, 0, 195}, {0x1E1F, 0x0066, 0x02D9, 0, 195},
    {0x1E20, 0x0047, 0x00AF, 0, 195}, {0x1E21, 0x0067, 0x00AF, 0, 0}, {0x1E22, 0x0048, 0x02D9, 0, 195},
    {0x1E23, 0x0068, 0x02D9, 0, 195}, {0x1E26, 0x0048, 0x00A8, 0, 195}, {0x1E27, 0x0068, 0x00A8, 0, 195},
    {0x1E28, 0x0048, 0x00B8, 0, 0}, {0x1E29, 0x0068, 0x00B8, 0, 0}, {0x1E30, 0x004B, 0x00B4, 0, 195},
    {0x1E31, 0x006B, 0x00B4, 0, 195}, {0x1E3E, 0x004D, 0x00B4, 0, 195}, {0x1E3F, 0x006D, 0x00B4, 0, 0},
    {0x1E40, 0x004D, 0x02D9, 0, 195}, {0x1E41, 0x006D, 0x02D9, 0, 0}, {0x1E44, 0x004E, 0x02D9, 0, 195},
    {0x1E45, 0x006E, 0x02D9, 0, 0}, {0x1E54, 0x0050, 0x00B4, 0, 195}, {0x1E55, 0x0070, 0x00B4, 0, 0},
    {0x1E56, 0x0050, 0x02D9, 0, 195}, {0x1E57, 0x0070, 0x02D9, 0, 0}, {0x1E58, 0x0052, 0x02D9, 0, 195},
    {0x1E59, 0x0072, 0x02D9, 0, 0}, {0x1E60, 0x0053, 0x02D9, 0, 195}, {0x1E61, 0x0073, 0x02D9, 0, 0},
    {0x1E6A, 0x0054, 0x02D9, 0, 195}, {0x1E6B, 0x0074, 0x02D9, 0, 195}, {0x1E7C, 0x0056, 0x02DC, 0, 195},
    {0x1E7D, 0x0076, 0x02DC, 0, 0}, {0x1E80, 0x0057, 0x0060, 0, 195}, {0x1E81, 0x0077, 0x0060, 0, 0},
    {0x1E82, 0x0057, 0x00B4, 0, 195}, {0x1E83, 0x0077, 0x00B4, 0, 0}, {0x1E84, 0x0057, 0x00A8, 0, 195},
    {0x1E85, 0x0077, 0x00A8, 0, 0}, {0x1E86, 0x0057, 0x02D9, 0, 195}, {0x1E87, 0x0077, 0x02D9, 0, 0},
    {0x1E8A, 0x0058, 0x02D9, 0, 195}, {0x1E8B, 0x0078, 0x02D9, 0, 0}, {0x1E8C, 0x0058, 0x00A8, 0, 195},
    {0x1E8D, 0x0078, 0x00A8, 0, 0}, {0x1E8E, 0x0059, 0x02D9, 0, 195}, {0x1E8F, 0x0079, 0x02D9, 0, 0},
    {0x1E90, 0x005A, 0x02C6, 0, 195}, {0x1E91, 0x007A, 0x02C6, 0, 0}, {0x1E97, 0x0074, 0x00A8, 0, 195},
    {0x1E98, 0x0077, 0x02DA, 0, 0}, {0x1E99, 0x0079, 0x02DA, 0, 0}, {0x1EBC, 0x0045, 0x02DC, 0, 195},
    {0x1EBD, 0x0065, 0x02DC, 0, 0}, {0x1EF2, 0x0059, 0x0060, 0, 195}, {0x1EF3, 0x0079, 0x0060, 0, 0},
    {0x1EF8, 0x0059, 0x02DC, 0, 195}, {0x1EF9, 0x0079, 0x02DC, 0, 0}, {0x01CD, 0x0041, 0x02C7, 0, 195},
    {0x01CE, 0x0061, 0x02C7, 0, 0}, {0x01CF, 0x0049, 0x02C7, 0, 195}, {0x01D0, 0x0131, 0x02C7, 0, 0},
    {0x01D1, 0x004F, 0x02C7, 0, 195}, {0x01D2, 0x006F, 0x02C7, 0, 0}, {0x01D3, 0x0055, 0x02C7, 0, 195},
    {0x01D4, 0x0075, 0x02C7, 0, 0}, {0x0218, 0x0053, 0x0326, 0, 0}, {0x0219, 0x0073, 0x0326, 0, 0},
    {0x021A, 0x0054, 0x0326, 0, 0}, {0x021B, 0x0074, 0x0326, 0, 0},
};

// Characters drawn with another character's shape.
const struct { char32_t from, to; } kLookAlikes[] = {
    {0x00A0, ' '},    {0x00AD, '-'},    {0x2010, '-'},    {0x2011, '-'},    {0x2044, '/'},    {0x2215, '/'},
    {0x2219, 0x2022}, {0x2217, '*'},    {0x2223, '|'},    {0x02CA, 0x00B4}, {0x02CB, '`'},    {0x02C9, 0x00AF},
    {0x2126, 0x03A9}, {0x0394, 0x2206}, {0x03BC, 0x00B5}, {0x03D1, 0x03B8}, {0x03D5, 0x03C6}, {0x03D6, 0x03C9},
    {0x03D2, 'Y'},    {0x2236, ':'},    {0x2329, '<'},    {0x232A, '>'},    {0x27E8, '<'},    {0x27E9, '>'},
    // Greek capitals with the shape of a Latin one, and omicron.
    {0x0391, 'A'},    {0x0392, 'B'},    {0x0395, 'E'},    {0x0396, 'Z'},    {0x0397, 'H'},    {0x0399, 'I'},
    {0x039A, 'K'},    {0x039C, 'M'},    {0x039D, 'N'},    {0x039F, 'O'},    {0x03A1, 'P'},    {0x03A4, 'T'},
    {0x03A5, 'Y'},    {0x03A7, 'X'},    {0x03BF, 'o'},
};

struct Op {
    char kind;
    double v[6];
};

struct Glyph {
    int advance = 0;
    std::vector<Op> ops;
};

int operandCount(char kind) {
    switch (kind) {
        case 'M': case 'L': return 2;
        case 'E': return 4;
        case 'A': case 'C': return 6;
        default: return 0;
    }
}

class GlyphTable {
public:
    GlyphTable() {
        for (const GlyphDef& def : kGlyphs) {
            Glyph g;
            g.advance = def.advance;
            const char* p = def.path;
            while (*p) {
                if (*p == ' ') {
                    ++p;
                    continue;
                }
                Op op{*p++, {}};
                for (int i = 0; i < operandCount(op.kind); ++i) {
                    char* end = nullptr;
                    op.v[i] = std::strtod(p, &end);
                    p = end;
                }
                g.ops.push_back(op);
            }
            glyphs_.emplace_back(def.code, std::move(g));
        }
        std::sort(glyphs_.begin(), glyphs_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

        // An accented letter is the letter's lines and the mark's, the mark
        // centred on the letter.
        std::vector<std::pair<char32_t, Glyph>> composed;
        for (const auto& c : kComposites) {
            const Glyph* base = find(c.base);
            const Glyph* mark = find(c.mark);
            if (!base || !mark) continue;
            Glyph g = *base;
            const double dx = (base->advance - mark->advance) / 2.0 + c.dx;
            for (Op op : mark->ops) {
                const int points = op.kind == 'C' ? 3 : 1;   // the other operands are radii and angles
                for (int i = 0; i < points; ++i) {
                    op.v[2 * i] += dx;
                    op.v[2 * i + 1] += c.dy;
                }
                g.ops.push_back(op);
            }
            composed.emplace_back(c.code, std::move(g));
        }
        for (auto& entry : composed) glyphs_.push_back(std::move(entry));
        std::sort(glyphs_.begin(), glyphs_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    }

    // Every character that has a shape, look-alikes included, in order.
    std::vector<char32_t> characters() const {
        std::vector<char32_t> all;
        for (const auto& entry : glyphs_) all.push_back(entry.first);
        for (const auto& alias : kLookAlikes) {
            if (find(alias.to)) all.push_back(alias.from);
        }
        std::sort(all.begin(), all.end());
        all.erase(std::unique(all.begin(), all.end()), all.end());
        return all;
    }

    const Glyph* find(char32_t code) const {
        for (const auto& alias : kLookAlikes) {
            if (alias.from == code) {
                code = alias.to;
                break;
            }
        }
        auto it = std::lower_bound(glyphs_.begin(), glyphs_.end(), code,
                                   [](const auto& entry, char32_t c) { return entry.first < c; });
        return it != glyphs_.end() && it->first == code ? &it->second : nullptr;
    }

private:
    std::vector<std::pair<char32_t, Glyph>> glyphs_;
};

const GlyphTable& table() {
    static const GlyphTable t;
    return t;
}

struct Polyline {
    std::vector<Point> points;
    bool closed = false;
};

const double kPi = 3.14159265358979323846;

double distance(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Adds a polygon so that every piece of a stroke winds the same way; pieces
// that wound in opposite directions would cancel where they overlap.
void addOriented(Rasterizer& r, Point* points, int n) {
    double area = 0;
    for (int i = 0; i < n; ++i) {
        const Point& a = points[i];
        const Point& b = points[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
    }
    if (area > 0) std::reverse(points, points + n);
    r.addPolygon(points, n);
}

void addDisc(Rasterizer& r, Point centre, double radius) {
    Point points[96];
    const int n = std::clamp(static_cast<int>(std::ceil(std::sqrt(radius) * 10)), 8, 96);
    for (int i = 0; i < n; ++i) {
        const double angle = 2 * kPi * i / n;
        points[i] = {centre.x + radius * std::cos(angle), centre.y + radius * std::sin(angle)};
    }
    addOriented(r, points, n);
}

// The outline of a round pen dragged along a line: a rectangle per piece, a
// disc at each end and sharp corner, and a small wedge on the outside of each
// gentle bend. The pieces overlap freely; the rasterizer fills their union.
void strokePolyline(Rasterizer& r, const Polyline& line, double radius) {
    std::vector<Point> q;
    q.reserve(line.points.size());
    for (const Point& p : line.points) {
        if (q.empty() || distance(q.back(), p) > 1e-4) q.push_back(p);
    }
    bool closed = line.closed;
    if (closed && q.size() > 1 && distance(q.front(), q.back()) <= 1e-4) q.pop_back();
    const int n = static_cast<int>(q.size());
    if (n == 0) return;
    if (n == 1) {
        addDisc(r, q[0], radius);
        return;
    }
    if (n < 3) closed = false;

    const int segments = closed ? n : n - 1;
    std::vector<Point> dir(static_cast<size_t>(segments));
    for (int i = 0; i < segments; ++i) {
        const Point a = q[i], b = q[(i + 1) % n];
        const double length = distance(a, b);
        dir[i] = {(b.x - a.x) / length, (b.y - a.y) / length};
        const Point normal{-dir[i].y * radius, dir[i].x * radius};
        Point quad[4] = {{a.x + normal.x, a.y + normal.y},
                         {b.x + normal.x, b.y + normal.y},
                         {b.x - normal.x, b.y - normal.y},
                         {a.x - normal.x, a.y - normal.y}};
        addOriented(r, quad, 4);
    }

    for (int i = 0; i < n; ++i) {
        if (!closed && (i == 0 || i == n - 1)) {
            addDisc(r, q[i], radius);
            continue;
        }
        const Point before = dir[(i - 1 + segments) % segments];
        const Point after = dir[i % segments];
        const double dot = before.x * after.x + before.y * after.y;
        const double cross = before.x * after.y - before.y * after.x;
        if (dot < 0.85) {
            addDisc(r, q[i], radius);
            continue;
        }
        if (std::fabs(cross) < 1e-9) continue;
        const double side = (cross > 0 ? -1.0 : 1.0) * radius;  // the outside of the bend
        Point wedge[3] = {q[i],
                          {q[i].x - before.y * side, q[i].y + before.x * side},
                          {q[i].x - after.y * side, q[i].y + after.x * side}};
        addOriented(r, wedge, 3);
    }
}

double penRadius(Style style) {
    if (style.mono) return style.bold ? 50 : 28;
    return style.bold ? 62 : 38;
}

}  // namespace

bool builtinHasGlyph(char32_t unicode) { return table().find(unicode) != nullptr; }

std::vector<char32_t> builtinCharacters() { return table().characters(); }

double builtinAdvance(char32_t unicode) {
    const Glyph* glyph = table().find(unicode);
    return glyph ? glyph->advance : 0;
}

void addBuiltinGlyph(Rasterizer& r, char32_t unicode, double advance, Style style, const Matrix& m, double grow) {
    const Glyph* glyph = table().find(unicode);
    if (!glyph || glyph->ops.empty()) return;
    const double scale = std::sqrt(std::fabs(m.a * m.d - m.b * m.c));
    if (!(scale > 0) || !std::isfinite(scale)) return;

    // Fit the shape to the width the PDF font gives this character, within
    // limits so that an odd width does not squash it beyond recognition.
    const double fit = std::clamp(advance / glyph->advance, 0.5, 1.5);
    const double centre = glyph->advance / 2.0;
    const double slant = style.italic ? 0.2 : 0.0;
    auto place = [&](double x, double y) {
        return m.apply({advance / 2 + (x - centre) * fit + slant * y, y});
    };

    std::vector<Polyline> lines;
    double curX = 0, curY = 0;  // in glyph units
    auto current = [&]() -> Polyline& {
        if (lines.empty() || lines.back().closed) lines.emplace_back();
        return lines.back();
    };
    auto arcSteps = [&](double rx, double ry, double degrees) {
        const double radiusPx = std::max(rx, ry) * scale;
        const int whole = std::clamp(static_cast<int>(std::ceil(std::sqrt(radiusPx) * 10)), 12, 240);
        return std::max(2, static_cast<int>(std::ceil(whole * std::fabs(degrees) / 360)));
    };

    for (const Op& op : glyph->ops) {
        const double* v = op.v;
        switch (op.kind) {
            case 'M':
                lines.emplace_back();
                lines.back().points.push_back(place(v[0], v[1]));
                curX = v[0];
                curY = v[1];
                break;
            case 'L':
                current().points.push_back(place(v[0], v[1]));
                curX = v[0];
                curY = v[1];
                break;
            case 'A': {
                Polyline& line = current();
                const int steps = arcSteps(v[2], v[3], v[5] - v[4]);
                for (int i = 0; i <= steps; ++i) {
                    const double angle = (v[4] + (v[5] - v[4]) * i / steps) * kPi / 180;
                    curX = v[0] + v[2] * std::cos(angle);
                    curY = v[1] + v[3] * std::sin(angle);
                    line.points.push_back(place(curX, curY));
                }
                break;
            }
            case 'E': {
                lines.emplace_back();
                Polyline& line = lines.back();
                line.closed = true;
                const int steps = arcSteps(v[2], v[3], 360);
                for (int i = 0; i < steps; ++i) {
                    const double angle = 2 * kPi * i / steps;
                    line.points.push_back(place(v[0] + v[2] * std::cos(angle), v[1] + v[3] * std::sin(angle)));
                }
                break;
            }
            case 'C': {
                Polyline& line = current();
                const double chord = std::hypot(v[4] - curX, v[5] - curY) * scale;
                const int steps = std::clamp(static_cast<int>(std::ceil(std::sqrt(chord) * 3)), 6, 96);
                const double x0 = curX, y0 = curY;
                for (int i = 1; i <= steps; ++i) {
                    const double t = static_cast<double>(i) / steps, u = 1 - t;
                    curX = u * u * u * x0 + 3 * u * u * t * v[0] + 3 * u * t * t * v[2] + t * t * t * v[4];
                    curY = u * u * u * y0 + 3 * u * u * t * v[1] + 3 * u * t * t * v[3] + t * t * t * v[5];
                    line.points.push_back(place(curX, curY));
                }
                break;
            }
            default:
                break;
        }
    }

    // Below about 0.8 px a line turns into a faint smear, so small text gets
    // a slightly heavier pen, up to a share of its own size.
    const double radius = std::max(penRadius(style) * scale, std::min(0.4, 60 * scale)) + grow;
    if (!(radius > 0.01)) return;
    for (const Polyline& line : lines) strokePolyline(r, line, radius);
}

void addMissingGlyph(Rasterizer& r, double advance, const Matrix& m) {
    if (!(advance > 0)) advance = 500;
    const double x0 = advance * 0.15, x1 = advance * 0.85, y0 = 0, y1 = 700;
    const double t = std::min(50.0, (x1 - x0) / 4);
    const Point outer[4] = {m.apply({x0, y0}), m.apply({x1, y0}), m.apply({x1, y1}), m.apply({x0, y1})};
    // The inner rectangle runs the other way round, which makes it a hole.
    const Point inner[4] = {m.apply({x0 + t, y1 - t}), m.apply({x1 - t, y1 - t}), m.apply({x1 - t, y0 + t}),
                            m.apply({x0 + t, y0 + t})};
    r.addPolygon(outer, 4);
    r.addPolygon(inner, 4);
}

}  // namespace minipdf::font
