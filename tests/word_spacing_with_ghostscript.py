#!/usr/bin/env python3
"""Checks one rule of composite fonts against Ghostscript's drawing: word
spacing (Tw) is for the one-byte code 32 and does nothing to a two-byte code,
not even to the code 0x0020.

  python3 tests/word_spacing_with_ghostscript.py build/minipdf

compare_with_ghostscript.py cannot check this, because the text output of
Ghostscript 10.02 that it reads does add the spacing after code 0x0020,
where Ghostscript's own drawing does not. So this asks the drawing: a line of
two-byte codes, half of them 0x0020, is drawn with Tw 0 and with Tw 30, and
the ink must be in the same place both times, in Ghostscript and in minipdf.
The characters are Japanese because those are what Ghostscript can draw for
a font that is not in the file. As a check on the check, the same line with
character spacing (Tc), which does apply, must come out wider in both.

The files are written next to the minipdf program and removed again.
"""
import os
import re
import subprocess
import sys


def pdf(operators):
    cmap = (b"/CIDInit /ProcSet findresource begin 12 dict begin begincmap /CMapName /X def /CMapType 2 def\n"
            b"1 begincodespacerange <0000> <FFFF> endcodespacerange\n"
            b"2 beginbfchar <0020> <65E5> <0021> <672C> endbfchar\n"
            b"endcmap CMapName currentdict /CMap defineresource pop end end\n")
    content = b"BT /F1 40 Tf 50 100 Td " + operators.encode() + b" <002000210020002100200021> Tj ET\n"
    stream = lambda data: b"<< /Length %d >>\nstream\n" % len(data) + data + b"\nendstream"
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 900 200] /Contents 4 0 R /Resources << /Font << /F1 5 0 R >> >> >>",
        stream(content),
        b"<< /Type /Font /Subtype /Type0 /BaseFont /Sample /Encoding /Identity-H /DescendantFonts [6 0 R] /ToUnicode 8 0 R >>",
        b"<< /Type /Font /Subtype /CIDFontType2 /BaseFont /Sample /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) "
        b"/Supplement 0 >> /FontDescriptor 7 0 R /DW 1000 /CIDToGIDMap /Identity >>",
        b"<< /Type /FontDescriptor /FontName /Sample /Flags 4 /FontBBox [0 -200 1000 900] /ItalicAngle 0 /Ascent 900 "
        b"/Descent -200 /CapHeight 700 /StemV 80 >>",
        stream(cmap),
    ]
    out, offsets = b"%PDF-1.4\n", []
    for number, body in enumerate(objects, 1):
        offsets.append(len(out))
        out += b"%d 0 obj\n" % number + body + b"\nendobj\n"
    xref = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objects) + 1)
    out += b"".join(b"%010d 00000 n \n" % offset for offset in offsets)
    return out + b"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objects) + 1, xref)


def widths(minipdf, operators):
    """How wide the line's ink is in Ghostscript, and from the first glyph to the last in minipdf."""
    path = os.path.join(os.path.dirname(os.path.abspath(minipdf)), "word-spacing-check.pdf")
    try:
        with open(path, "wb") as f:
            f.write(pdf(operators))
        gs = subprocess.run(["gs", "-q", "-dNOPAUSE", "-dBATCH", "-sDEVICE=bbox", path],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout.decode()
        ours = subprocess.check_output([minipdf, "--no-window", path, "-e", "glyphs"]).decode()
    finally:
        if os.path.exists(path):
            os.remove(path)
    box = re.search(r"%%HiResBoundingBox: ([\d.]+) [\d.]+ ([\d.]+) [\d.]+", gs)
    if not box:
        sys.exit("Ghostscript drew nothing:\n" + gs)
    xs = [float(m[1]) for m in re.finditer(r"^\s*([\d.]+)\s+[\d.]+\s+[\d.]+\s+[\d.]+\s+/F1\s", ours, re.M)]
    if len(xs) != 6:
        sys.exit("minipdf did not place six glyphs:\n" + ours)
    return float(box[2]) - float(box[1]), xs[-1] - xs[0]


def main():
    minipdf = sys.argv[1]
    plain = widths(minipdf, "0 Tw")
    word = widths(minipdf, "30 Tw")
    character = widths(minipdf, "30 Tc")
    print("width of the line in points, Ghostscript's ink and minipdf's glyphs: plain %.2f %.2f, with Tw 30 %.2f %.2f, "
          "with Tc 30 %.2f %.2f" % (plain + word + character))
    ok = True
    if abs(word[0] - plain[0]) > 0.05:
        print("Ghostscript's drawing moves two-byte codes for word spacing: this check no longer holds")
        ok = False
    if abs(word[1] - plain[1]) > 0.05:
        print("minipdf moves two-byte codes for word spacing; Ghostscript's drawing does not")
        ok = False
    if abs((character[0] - plain[0]) - 150) > 0.05 or abs((character[1] - plain[1]) - 150) > 0.05:
        print("character spacing of 30 over five gaps should widen the line by 150 in both")
        ok = False
    print("word spacing leaves two-byte codes alone in both" if ok else "FAILED")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
