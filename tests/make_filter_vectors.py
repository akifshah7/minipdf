#!/usr/bin/env python3
"""Writes tests/filter_vectors.h: stream data packed by programs other than
minipdf's own writer, so that the filters are not only checked against
themselves.

  python3 tests/make_filter_vectors.py        (from the top of the repository)

ASCII85 comes from Python's base64 module. LZW and RunLength come from
ImageMagick, which writes a PDF file whose image is packed that way; the whole
file is kept, so the tests also open a PDF that minipdf did not write. Every
filter, both settings of /EarlyChange and every predictor come from the
filters of Ghostscript's PostScript interpreter.
Temporary files go to scratch/ and are removed again.
"""
import base64
import os
import subprocess
import sys

MASK = 0xFFFFFFFF
WORDS = ["the", "page", "stream", "object", "0 0 1 rg", "BT /F1 12 Tf", "Td", "(Hello) Tj",
         "ET", "endobj", "72 700", "<<", ">>", "/Length", "q 1 0 0 1 0 0 cm Q", "\n"]


# The three generators of tests/helpers.h.
def generate(n, seed):
    out, state = bytearray(), seed
    while len(out) < n:
        state = (state * 1103515245 + 12345) & MASK
        r = (state >> 16) & 0x7FFF
        if r % 23 == 0:
            out.append(r & 0xFF)
        else:
            out += WORDS[r % 16].encode() + b" "
    return bytes(out[:n])


def noise(n, seed):
    out, state = bytearray(), seed
    for _ in range(n):
        state = (state * 1664525 + 1013904223) & MASK
        out.append(state >> 24)
    return bytes(out)


def runs_of(n, seed):
    out, state = bytearray(), seed
    while len(out) < n:
        state = (state * 1664525 + 1013904223) & MASK
        length = 1 + (state >> 12) % 200 if (state >> 8) % 7 == 0 else 1 + (state >> 12) % 6
        out += bytes([state >> 24]) * length
    return bytes(out[:n])


def hex_lines(data, indent="     "):
    text = data.hex()
    if not text:
        return indent + '""'
    return "\n".join(indent + '"' + text[i:i + 100] + '"' for i in range(0, len(text), 100))


def imagemagick_pdf(data, width, height, compress):
    """A PDF whose one image is `data` as 8-bit grey samples, packed by ImageMagick."""
    assert len(data) == width * height
    os.makedirs("scratch", exist_ok=True)
    raw, pdf = "scratch/vector.gray", "scratch/vector.pdf"
    try:
        with open(raw, "wb") as f:
            f.write(data)
        subprocess.check_call(["convert", "-size", "%dx%d" % (width, height), "-depth", "8", "gray:" + raw,
                               "-compress", compress, pdf])
        with open(pdf, "rb") as f:
            return f.read()
    finally:
        for path in (raw, pdf):
            if os.path.exists(path):
                os.remove(path)


def ghostscript(data, encoder, settings=""):
    """`data` through one of Ghostscript's encoding filters, e.g. "LZWEncode" with
    "/EarlyChange 0". RunLengthEncode takes its record size where the others take a dictionary."""
    os.makedirs("scratch", exist_ok=True)
    paths = ["scratch/vector.in", "scratch/vector.out", "scratch/vector.ps"]
    try:
        with open(paths[0], "wb") as f:
            f.write(data)
        operand = "0" if encoder == "RunLengthEncode" else "<< %s >>" % settings
        with open(paths[2], "w") as f:
            f.write("/in (%s) (r) file def\n/target (%s) (w) file def\n" % (paths[0], paths[1]))
            f.write("/out target %s /%s filter def\n" % (operand, encoder))
            f.write("/buf 4096 string def\n")
            f.write("{ in buf readstring exch out exch writestring not { exit } if } loop\n")
            f.write("out closefile target closefile\n")
        subprocess.check_call(["gs", "-q", "-dNODISPLAY", "-dBATCH", "-dNOPAUSE", "-dNOSAFER", paths[2]])
        with open(paths[1], "rb") as f:
            return f.read()
    finally:
        for path in paths:
            if os.path.exists(path):
                os.remove(path)


def ghostscript_vectors():
    """(name, filter, early change, predictor, colors, bits, columns, generator, size, seed, packed)"""
    plain = {"t": generate, "n": noise, "r": runs_of}
    vectors = []

    def add(name, encoder, kind, size, seed, early=1, predictor=1, colors=1, bits=8, columns=1):
        settings = ""
        if encoder == "LZWEncode":
            settings += "/EarlyChange %d " % early
        if predictor != 1:
            settings += "/Predictor %d /Colors %d /BitsPerComponent %d /Columns %d" % (predictor, colors, bits, columns)
        packed = ghostscript(plain[kind](size, seed), encoder, settings)
        vectors.append((name, encoder.replace("Encode", ""), early, predictor, colors, bits, columns, kind, size, seed, packed))

    add("text as hexadecimal", "ASCIIHexEncode", "t", 500, 101)
    add("noise as ASCII85", "ASCII85Encode", "n", 501, 102)
    add("runs", "RunLengthEncode", "r", 3000, 103)
    add("text", "RunLengthEncode", "t", 700, 104)
    # Long enough for every width of code and for the table to fill and be cleared.
    add("noise", "LZWEncode", "n", 6000, 105)
    add("text", "LZWEncode", "t", 9000, 106)
    add("noise, codes growing late", "LZWEncode", "n", 6000, 107, early=0)
    add("text, codes growing late", "LZWEncode", "t", 9000, 108, early=0)
    add("runs, codes growing late", "LZWEncode", "r", 9000, 109, early=0)

    # The predictors, eight rows each, in rows that end on a byte and rows that do not.
    seed = 200
    shapes = [(1, 8, 7), (3, 8, 5), (4, 8, 4), (1, 16, 9), (3, 16, 4), (1, 1, 37), (1, 1, 64), (3, 1, 11), (4, 1, 8),
              (1, 2, 13), (3, 2, 5), (1, 4, 11), (3, 4, 6), (4, 4, 4)]
    for colors, bits, columns in shapes:
        row = (colors * bits * columns + 7) // 8
        for predictor in (2, 11, 12, 13, 14, 15):
            seed += 1
            encoder = "LZWEncode" if seed % 2 else "FlateEncode"
            # Runs, so that neighbouring samples are often alike, as in a picture.
            add("%d x %d bits x %d" % (colors, bits, columns), encoder, "r" if seed % 3 else "n", 8 * row, seed,
                predictor=predictor, colors=colors, bits=bits, columns=columns)
    return vectors


def main():
    version = subprocess.check_output(["convert", "-version"]).decode().split("\n")[0]
    version = version.replace("Version: ", "").split(" https")[0]
    gs_version = subprocess.check_output(["gs", "--version"]).decode().strip()
    out = []
    out.append("// Stream data packed by other programs, so that the filters are checked against")
    out.append("// more than minipdf's own writer. Made by tests/make_filter_vectors.py with")
    out.append("// Python %d.%d, %s and Ghostscript %s;" % (sys.version_info[0], sys.version_info[1], version, gs_version))
    out.append("// the plain data comes from the generators in tests/helpers.h.")
    out.append("")
    out.append("// ASCII85 as Python's base64.a85encode writes it. All in hexadecimal.")
    out.append("struct Ascii85Vector {")
    out.append("    const char* name;")
    out.append("    const char* plain;")
    out.append("    const char* packed;")
    out.append("};")
    out.append("static const Ascii85Vector kAscii85Vectors[] = {")
    cases = [
        ("empty", b"", {}),
        ("one byte", b"a", {}),
        ("two bytes", b"ab", {}),
        ("three bytes", b"abc", {}),
        ("four bytes", b"abcd", {}),
        ("five bytes", b"abcde", {}),
        ("zero bytes", b"\0" * 13, {}),
        ("the largest group", b"\xff" * 8, {}),
        ("content", b"BT /F1 12 Tf 72 700 Td (Hello, world) Tj ET\n", {}),
        ("text in lines", generate(1500, 41), {"wrapcol": 72}),
        ("noise in lines", noise(1001, 42), {"wrapcol": 60}),
        ("runs with the opening mark kept", runs_of(700, 43), {"keep": True}),
    ]
    for name, plain, options in cases:
        packed = base64.a85encode(plain, adobe=True, wrapcol=options.get("wrapcol", 0))
        if not options.get("keep"):
            assert packed.startswith(b"<~")
            packed = packed[2:].lstrip(b"\n")
        out.append('    {"%s",\n%s,\n%s},' % (name, hex_lines(plain), hex_lines(packed)))
    out.append("};")
    out.append("")
    out.append("// A PDF file from ImageMagick (convert -compress LZW): its image, object 8, is")
    out.append("// generate(8000, 31) followed by noise(4000, 32), as 120 x 100 grey samples.")
    out.append("static const char* const kImageMagickLzwPdf =")
    out.append(hex_lines(imagemagick_pdf(generate(8000, 31) + noise(4000, 32), 120, 100, "LZW"), "    ") + ";")
    out.append("")
    out.append("// The same with convert -compress RLE: the image is runsOf(6000, 33), 100 x 60.")
    out.append("static const char* const kImageMagickRunLengthPdf =")
    out.append(hex_lines(imagemagick_pdf(runs_of(6000, 33), 100, 60, "RLE"), "    ") + ";")
    out.append("")
    out.append("// Data packed by the encoding filters of Ghostscript's PostScript interpreter. The plain")
    out.append("// data is generate (t), noise (n) or runsOf (r) of `size` bytes with `seed`; with a")
    out.append("// predictor, that is eight rows of samples.")
    out.append("struct GhostscriptVector {")
    out.append("    const char* name;")
    out.append("    const char* filter;   // LZW, Flate, ASCII85, ASCIIHex or RunLength")
    out.append("    int earlyChange;      // LZW only")
    out.append("    int predictor, colors, bits, columns;")
    out.append("    char kind;")
    out.append("    int size;")
    out.append("    unsigned seed;")
    out.append("    const char* packed;   // hexadecimal")
    out.append("};")
    out.append("static const GhostscriptVector kGhostscriptVectors[] = {")
    for v in ghostscript_vectors():
        out.append('    {"%s", "%s", %d, %d, %d, %d, %d, \'%s\', %d, %d,\n%s},' % (v[:10] + (hex_lines(v[10]),)))
    out.append("};")
    with open("tests/filter_vectors.h", "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
