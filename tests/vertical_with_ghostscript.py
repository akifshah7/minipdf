#!/usr/bin/env python3
"""Checks against Ghostscript's drawing where a glyph is put in vertical
writing: which point of it goes to the text position (the position vector,
from /DW2, /W2 or the default: the middle of the glyph's top, 880 up from its
baseline), and how far down the next glyph starts.

  python3 tests/vertical_with_ghostscript.py build/minipdf

compare_with_ghostscript.py cannot check this: Ghostscript's text output
gives the text position of a vertical string, not where the ink is. So this
measures ink. One Japanese character (those are what Ghostscript can draw
for a font that is not in the file) is drawn at 100 points, once written
across and once written down with the same settings, and the ink must have
moved between the two by what the font's vertical metrics say, in
Ghostscript's drawing and in minipdf's. The two programs draw different
shapes (minipdf has no shape for the character and draws a box), which is
why only the move is compared and not the ink itself.

The files are written next to the minipdf program and removed again.
"""
import os
import re
import subprocess
import sys


def pdf(encoding, cid_entries, operators, codes):
    cmap = (b"/CIDInit /ProcSet findresource begin 12 dict begin begincmap /CMapName /X def /CMapType 2 def\n"
            b"1 begincodespacerange <0000> <FFFF> endcodespacerange\n"
            b"1 beginbfchar <0020> <65E5> endbfchar\n"
            b"endcmap CMapName currentdict /CMap defineresource pop end end\n")
    content = ("BT /F1 100 Tf 300 400 Td %s <%s> Tj ET\n" % (operators, codes)).encode()
    stream = lambda data: b"<< /Length %d >>\nstream\n" % len(data) + data + b"\nendstream"
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 800 600] /Contents 4 0 R /Resources << /Font << /F1 5 0 R >> >> >>",
        stream(content),
        b"<< /Type /Font /Subtype /Type0 /BaseFont /Sample /Encoding /" + encoding.encode() +
        b" /DescendantFonts [6 0 R] /ToUnicode 8 0 R >>",
        b"<< /Type /Font /Subtype /CIDFontType2 /BaseFont /Sample /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) "
        b"/Supplement 0 >> /FontDescriptor 7 0 R /CIDToGIDMap /Identity " + cid_entries.encode() + b" >>",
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


def ink(minipdf, encoding, cid_entries, operators, codes):
    """The left and bottom edge of the ink, in points: Ghostscript's, then minipdf's."""
    folder = os.path.dirname(os.path.abspath(minipdf))
    path, picture = os.path.join(folder, "vertical-check.pdf"), os.path.join(folder, "vertical-check.ppm")
    try:
        with open(path, "wb") as f:
            f.write(pdf(encoding, cid_entries, operators, codes))
        gs = subprocess.run(["gs", "-q", "-dNOPAUSE", "-dBATCH", "-sDEVICE=bbox", path],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout.decode()
        subprocess.check_call([minipdf, "--no-window", path, "-e", "save %s 72" % picture], stdout=subprocess.DEVNULL)
        with open(picture, "rb") as f:
            data = f.read()
    finally:
        for name in (path, picture):
            if os.path.exists(name):
                os.remove(name)
    box = re.search(r"%%HiResBoundingBox: ([\d.]+) ([\d.]+) [\d.]+ [\d.]+", gs)
    if not box:
        sys.exit("Ghostscript drew nothing:\n" + gs)
    # A binary PPM: "P6", width, height, 255, then three bytes a pixel from the top row down.
    header = re.match(rb"P6\s+(\d+)\s+(\d+)\s+(\d+)\s", data)
    width, height = int(header[1]), int(header[2])
    pixels = data[header.end():]
    left, bottom = width, 0
    for row in range(height):
        line = pixels[row * width * 3:(row + 1) * width * 3]
        if line.count(b"\xff") == len(line):
            continue
        bottom = row + 1
        for column in range(width):
            if line[column * 3:column * 3 + 3] != b"\xff\xff\xff":
                left = min(left, column)
                break
    return (float(box[1]), float(box[2])), (float(left), float(height - bottom))


def main():
    minipdf = sys.argv[1]
    # What the CID font says, the text state, and how far the ink of the
    # glyph written down must be from that of the glyph written across.
    cases = [
        ("no vertical metrics: hung from the middle of its top, 880 up", "/DW 1000", "", (-50, -88)),
        ("/DW2 [700 -1000]", "/DW 1000 /DW2 [700 -1000]", "", (-50, -70)),
        ("/W2 [32 [-1000 200 600]]", "/DW 1000 /W2 [32 [-1000 200 600]]", "", (-20, -60)),
        ("/W2 [32 32 -1000 300 500]", "/DW 1000 /W2 [32 32 -1000 300 500]", "", (-30, -50)),
        ("/W [32 [600]]: the middle of a narrower glyph", "/DW 1000 /W [32 [600]]", "", (-30, -88)),
        ("50 Tz: the way across is halved, the way down is not", "/DW 1000", "50 Tz", (-25, -88)),
        ("20 Ts: raised by 20 as when written across", "/DW 1000", "20 Ts", (-50, -88)),
    ]
    ok = True
    for what, entries, operators, expected in cases:
        across = ink(minipdf, "Identity-H", entries, operators, "0020")
        down = ink(minipdf, "Identity-V", entries, operators, "0020")
        moves = [(down[i][0] - across[i][0], down[i][1] - across[i][1]) for i in range(2)]
        good = all(abs(moves[i][k] - expected[k]) <= (0.05, 1.01)[i] for i in range(2) for k in range(2))
        ok = ok and good
        print("%-56s expected %4d %4d   Ghostscript %7.2f %7.2f   minipdf %4.0f %4.0f   %s"
              % (what, expected[0], expected[1], moves[0][0], moves[0][1], moves[1][0], moves[1][1], "" if good else "DIFFERS"))
    # The advance: a second glyph below the first lowers the foot of the ink by it.
    for what, entries, operators, expected in [
        ("the default advance of 1000 down", "/DW 1000", "", -100),
        ("/DW2 [880 -1500]", "/DW 1000 /DW2 [880 -1500]", "", -150),
        ("/W2 [32 [-700 500 880]]", "/DW 1000 /W2 [32 [-700 500 880]]", "", -70),
        ("5 Tc is added to it: closer by 5", "/DW 1000", "5 Tc", -95),
    ]:
        one = ink(minipdf, "Identity-V", entries, operators, "0020")
        two = ink(minipdf, "Identity-V", entries, operators, "00200020")
        moves = [two[i][1] - one[i][1] for i in range(2)]
        good = abs(moves[0] - expected) <= 0.05 and abs(moves[1] - expected) <= 1.01
        ok = ok and good
        print("%-56s expected      %4d   Ghostscript         %7.2f   minipdf      %4.0f   %s"
              % (what, expected, moves[0], moves[1], "" if good else "DIFFERS"))
    print("vertical writing puts its ink where Ghostscript does" if ok else "FAILED")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
