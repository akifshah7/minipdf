#!/usr/bin/env python3
"""Checks the drawing of embedded TrueType fonts against Ghostscript's.

  python3 tests/truetype_drawing_with_ghostscript.py build/minipdf build/mkpdf

truetype_with_ghostscript.py compares the outlines minipdf reads; this one
compares the pictures: that the right glyph is drawn in the right place, at
the right size, filled where it should be and nowhere else, with edges of
the right greys.

1. Every glyph of the sample font (`mkpdf font`) at 100 points, each in a
   cell of its own on one page. For minipdf the page is a PDF, written here,
   with the font in it as a composite font whose codes are the glyph numbers.
   Ghostscript loads the font file with its own TrueType reader and fills
   each glyph's outline as a shape at the same place (charpath, fill), which
   is the one way to have it draw a glyph as the outline is: text it fits to
   the pixel grid. It is also told to count a pixel as inside by its middle
   (.setfilladjust2), where by default it fills every pixel a shape touches.
   Both draw at 72 dots per inch, and in every cell the ink is compared. The
   limits leave room for Ghostscript's greys, which come from 16 points
   tried in each pixel and so place an edge to a quarter of a pixel. Four
   glyphs are left out, which Ghostscript's reader refuses or puts together
   differently (see truetype_with_ghostscript.py).

2. The page of `mkpdf truetype`, at 300 dots per inch, both drawing the PDF:
   each line set in an embedded font is compared as a whole. This covers the
   places of the glyphs along a line and the six ways the page's fonts name
   their glyphs. Here Ghostscript draws text, so the limits are wide: fitted
   to the grid, a glyph of its is up to a pixel away from where the outline
   says, and its dots, which enclose 241.5 square pixels at 100 points, come
   out as 228. A glyph that was the wrong one, a point out of place, or had
   a hole filled in would still be far outside them.

3. The page of `mkpdf sizes`, the same font from 72 points down to 4, at 300
   dots per inch, again as text in both. Ghostscript sets each glyph of small
   type on a whole pixel, so within a line its letters wander by a pixel or
   two and the pictures cannot be laid over each other; what is compared is
   where each line's ink starts and ends, how high its middle is, and how
   much ink it has, which say that every size is drawn at its size and in
   its place.

What is compared, for a cell or a line:

- the middle of the ink (its centre of gravity), which says where the glyphs
  are and does not depend on how the edges are drawn;
- how much ink there is;
- how much the two pictures differ pixel by pixel, as a share of the ink.

The files are written to a folder next to the minipdf program, which is
removed again.
"""
import os
import re
import shutil
import subprocess
import sys

FONT = "SampleBlock-Regular"
GLYPHS = 101
SIZE, PER_ROW, WIDTH, HEIGHT = 100, 16, 1100, 1000
LEFT_OUT = ("Aring", "aring", "ordfeminine", "ordmasculine")

# Fills the outline of every glyph at its place on the chart. The glyphs are
# reached by number through a font made of the loaded one, with the glyphs
# named by their numbers under the codes 0 to 255. A glyph that Ghostscript
# cannot give is named in the output. Shapes are filled by the middles of the
# pixels (of the 16 parts of each that the greys are made from).
CHART = r"""
/base /%(font)s findfont def
/count %(count)d def
base dup length dict begin { 1 index /FID ne { def } { pop pop } ifelse } forall
/Encoding 256 array def
/CharStrings 257 dict def
CharStrings /.notdef 0 put
0 1 255 {
  /i exch def
  i count lt {
    /digits i 10 string cvs def
    /name digits length 1 add string def
    name 0 103 put
    name 1 digits putinterval
    name cvn dup CharStrings exch i put
    Encoding exch i exch put
  } { Encoding i /.notdef put } ifelse
} for
currentdict end /Numbered exch definefont %(size)d scalefont setfont
/one 1 string def
0 0 .setfilladjust2
%(places)s
showpage
"""


def place(glyph):
    """Where a glyph's origin is on the chart, in points from the bottom left."""
    return 40 + (glyph % PER_ROW) * 64, HEIGHT - 130 - (glyph // PER_ROW) * 135


def picture(path):
    """A binary PGM or PPM file as (width, height, one byte a pixel: 0 black, 255 white)."""
    with open(path, "rb") as f:
        data = f.read()
    header = re.match(rb"P([56])\s+(?:#[^\n]*\n)?(\d+)\s+(\d+)\s+(\d+)\s", data)
    pixels = data[header.end():]
    if header[1] == b"6":
        pixels = pixels[1::3]   # the green of red, green, blue: the text is black
    return int(header[2]), int(header[3]), pixels


def ghostscript(arguments, output, folder):
    """Has Ghostscript draw a page; returns what it printed."""
    done = subprocess.run(["gs", "-q", "-dNOPAUSE", "-dBATCH", "-sDEVICE=pgmraw", "-dTextAlphaBits=4",
                           "-dGraphicsAlphaBits=4", "-sOutputFile=" + output] + arguments,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(os.environ, TMPDIR=folder))
    out = done.stdout.decode(errors="replace")
    if done.returncode != 0 or "Error" in out:
        sys.exit("Ghostscript could not draw:\n" + out)
    return out


def ours(minipdf, pdf, dpi):
    """The first page of a PDF as minipdf draws it."""
    subprocess.check_call([minipdf, "--no-window", pdf, "-e", "save %s.ppm %d" % (pdf, dpi)], stdout=subprocess.DEVNULL)
    return picture(pdf + ".ppm")


def same_size(a, b):
    if a[:2] != b[:2]:
        sys.exit("the pictures differ in size: Ghostscript %dx%d, minipdf %dx%d" % (a[0], a[1], b[0], b[1]))
    return a[0], a[2], b[2]


def measure(width, theirs, ours, x0, y0, x1, y1):
    """For a rectangle of both pictures: the ink of each in pixels, the middle
    of each one's ink, and the difference between the two in pixels."""
    result = []
    difference = 0
    rows = []
    for pixels in (theirs, ours):
        ink = sum_x = sum_y = 0
        mine = []
        for y in range(y0, y1):
            row = pixels[y * width + x0:y * width + x1]
            mine.append(row)
            dark = (x1 - x0) * 255 - sum(row)
            if dark:
                ink += dark
                sum_y += dark * (y + 0.5)
                sum_x += sum((255 - value) * (x + 0.5) for x, value in enumerate(row, x0) if value != 255)
        rows.append(mine)
        result.append((ink / 255.0, sum_x / ink if ink else 0.0, sum_y / ink if ink else 0.0))
    for a, b in zip(*rows):
        if a != b:
            difference += sum(abs(p - q) for p, q in zip(a, b))
    return result[0], result[1], difference / 255.0


class Limits:
    def __init__(self, middle, ink, difference):
        self.middle, self.ink, self.difference = middle, ink, difference
        self.worst = [0.0, 0.0, 0.0]
        self.failures = []

    def check(self, label, theirs, ours, difference):
        if theirs[0] < 1 and ours[0] < 1:
            return False   # nothing drawn by either: a space
        ink = max(theirs[0], 1.0)
        off = max(abs(theirs[1] - ours[1]), abs(theirs[2] - ours[2]))
        values = (off, abs(ours[0] - theirs[0]) / ink, difference / ink)
        self.worst = [max(a, b) for a, b in zip(self.worst, values)]
        if values[0] > self.middle or values[1] > self.ink or values[2] > self.difference:
            self.failures.append("%s: the middle of the ink is %.2f pixels apart, Ghostscript has %.1f pixels of ink and "
                                 "minipdf %.1f, and they differ in %.1f" % (label, off, theirs[0], ours[0], difference))
        return True

    def report(self, what):
        print("%s: the middle of the ink at most %.2f pixels apart (limit %.2f), the ink within %.1f%% (limit %.0f%%), "
              "the pictures at most %.1f%% of the ink apart (limit %.0f%%)"
              % (what, self.worst[0], self.middle, self.worst[1] * 100, self.ink * 100, self.worst[2] * 100,
                 self.difference * 100))
        for failure in self.failures:
            print("  DIFFERS " + failure)
        return not self.failures


def ends(width, pixels, y0, y1):
    """The first and the last column with ink in the rows y0 to y1."""
    first, last = width, -1
    for y in range(y0, y1):
        row = pixels[y * width:(y + 1) * width]
        bare = row.lstrip(b"\xff")
        if bare:
            first = min(first, width - len(bare))
            last = max(last, len(row.rstrip(b"\xff")) - 1)
    return first, last


def chart(font):
    """A PDF page with every glyph of the font at 100 points, and the cell of each in a picture of it."""
    cells = []
    content = b"BT /F1 %d Tf\n" % SIZE
    for glyph in range(GLYPHS):
        x, y = place(glyph)
        cells.append((x - 4, HEIGHT - y - 110, x + 60, HEIGHT - y + 25))
        content += b"1 0 0 1 %d %d Tm <%04X> Tj\n" % (x, y, glyph)
    content += b"ET\n"
    width, height = WIDTH, HEIGHT
    stream = lambda data, entries=b"": b"<< /Length %d %s>>\nstream\n" % (len(data), entries) + data + b"\nendstream"
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %d %d] /Contents 4 0 R /Resources << /Font << /F1 5 0 R >> >> >>"
        % (width, height),
        stream(content),
        b"<< /Type /Font /Subtype /Type0 /BaseFont /SampleBlock /Encoding /Identity-H /DescendantFonts [6 0 R] >>",
        b"<< /Type /Font /Subtype /CIDFontType2 /BaseFont /SampleBlock /CIDSystemInfo << /Registry (Adobe) "
        b"/Ordering (Identity) /Supplement 0 >> /FontDescriptor 7 0 R /CIDToGIDMap /Identity /DW 600 >>",
        b"<< /Type /FontDescriptor /FontName /SampleBlock /Flags 4 /FontBBox [0 -200 1000 900] /ItalicAngle 0 "
        b"/Ascent 900 /Descent -200 /CapHeight 700 /StemV 80 /FontFile2 8 0 R >>",
        stream(font, b"/Length1 %d " % len(font)),
    ]
    out, offsets = b"%PDF-1.4\n", []
    for number, body in enumerate(objects, 1):
        offsets.append(len(out))
        out += b"%d 0 obj\n" % number + body + b"\nendobj\n"
    xref = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objects) + 1)
    out += b"".join(b"%010d 00000 n \n" % offset for offset in offsets)
    out += b"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objects) + 1, xref)
    return out, cells


def main():
    minipdf, mkpdf = sys.argv[1], sys.argv[2]
    folder = os.path.join(os.path.dirname(os.path.abspath(minipdf)), "drawing-check")
    shutil.rmtree(folder, ignore_errors=True)
    os.mkdir(folder)
    font_file, chart_file, program, page_file, sizes_file, theirs_file = (
        os.path.join(folder, name) for name in ("font.ttf", "chart.pdf", "chart.ps", "page.pdf", "sizes.pdf", "ghostscript.pgm"))
    ok = True
    try:
        # 1. Glyph by glyph.
        subprocess.check_call([mkpdf, "font", font_file], stdout=subprocess.DEVNULL)
        with open(font_file, "rb") as f:
            pdf, cells = chart(f.read())
        with open(chart_file, "wb") as f:
            f.write(pdf)
        names = dict(re.findall(r'^glyph (\d+) "([^"]*)"', subprocess.run(
            [minipdf, "--no-window", chart_file, "-e", "outlines F1"], stdout=subprocess.PIPE, check=True).stdout.decode(), re.M))
        places = "\n".join("newpath %d %d moveto one 0 %d put { one false charpath fill } stopped { (REFUSED %d) = } if"
                           % (place(glyph) + (glyph, glyph)) for glyph in range(GLYPHS))
        with open(program, "w") as f:
            f.write(CHART % {"font": FONT, "count": GLYPHS, "size": SIZE, "places": places})
        printed = ghostscript(["-r72", "-g%dx%d" % (WIDTH, HEIGHT), "-dNOSAFER", "-dDisableFAPI", "-sFONTPATH=" + folder, program],
                              theirs_file, folder)
        refused = sorted(names.get(number, number) for number in re.findall(r"REFUSED (\d+)", printed))
        width, theirs, mine = same_size(picture(theirs_file), ours(minipdf, chart_file, 72))
        limits = Limits(0.2, 0.02, 0.05)
        drawn = 0
        for glyph, (x0, y0, x1, y1) in enumerate(cells):
            if names.get(str(glyph)) in LEFT_OUT:
                continue
            a, b, difference = measure(width, theirs, mine, x0, y0, x1, y1)
            drawn += limits.check('glyph %d "%s"' % (glyph, names.get(str(glyph), "")), a, b, difference)
        print("Ghostscript's reader refuses: " + (", ".join(refused) or "none"))
        ok = limits.report("%d glyphs at 100 points, filled as shapes by Ghostscript" % drawn) and ok

        # 2. The lines of the sample page.
        subprocess.check_call([mkpdf, "truetype", page_file], stdout=subprocess.DEVNULL)
        dump = subprocess.run([minipdf, "--no-window", page_file, "-e", "dump"], stdout=subprocess.PIPE,
                              check=True).stdout.decode()
        embedded = set(re.findall(r"/(\w+)  [^\n]*drawn from the program", dump))
        dpi = 300
        ghostscript(["-r%d" % dpi, "-dSAFER", page_file], theirs_file, folder)
        width, theirs, mine = same_size(picture(theirs_file), ours(minipdf, page_file, dpi))
        limits = Limits(1.5, 0.02, 0.25)
        lines = 0
        for run in re.finditer(r"^\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+[\d.]+\s+/(\w+)\s", dump, re.M):
            y, size, name = float(run[2]), float(run[3]), run[4]
            if name not in embedded:
                continue
            top, bottom = int((792 - y - size) * dpi / 72), int((792 - y + 0.3 * size) * dpi / 72)
            a, b, difference = measure(width, theirs, mine, 0, top, width, bottom)
            lines += limits.check("the line at y = %g in /%s" % (y, name), a, b, difference)
        ok = limits.report("%d lines of the sample page in %d embedded fonts, as text in both" % (lines, len(embedded))) and ok

        # 3. The page of mixed sizes: a band for each baseline, as tall as its largest type.
        subprocess.check_call([mkpdf, "sizes", sizes_file], stdout=subprocess.DEVNULL)
        dump = subprocess.run([minipdf, "--no-window", sizes_file, "-e", "dump"], stdout=subprocess.PIPE,
                              check=True).stdout.decode()
        ghostscript(["-r%d" % dpi, "-dSAFER", sizes_file], theirs_file, folder)
        width, theirs, mine = same_size(picture(theirs_file), ours(minipdf, sizes_file, dpi))
        bands = {}
        for run in re.finditer(r"^\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+[\d.]+\s+/(\w+)\s", dump, re.M):
            bands[float(run[2])] = max(bands.get(float(run[2]), 0.0), float(run[3]))
        worst, failures = [0.0, 0.0, 0.0], []
        for y, size in sorted(bands.items(), reverse=True):
            top, bottom = int((792 - y - size) * dpi / 72), int((792 - y + 0.3 * size) * dpi / 72)
            a, b, _ = measure(width, theirs, mine, 0, top, width, bottom)
            theirs_ends, mine_ends = ends(width, theirs, top, bottom), ends(width, mine, top, bottom)
            values = (max(abs(p - q) for p, q in zip(theirs_ends, mine_ends)), abs(a[2] - b[2]), abs(a[0] - b[0]) / max(a[0], 1.0))
            worst = [max(p, q) for p, q in zip(worst, values)]
            if values[0] > 2 or values[1] > 0.75 or values[2] > 0.025:
                failures.append("the line at y = %g, %g points: Ghostscript's ink runs from column %d to %d and minipdf's "
                                "from %d to %d, their middles are %.2f pixels apart in height, and they have %.0f and "
                                "%.0f pixels of ink" % ((y, size) + theirs_ends + mine_ends + (values[1], a[0], b[0])))
        print("%d lines of the page of sizes, %g to %g points, as text in both: the ends of the ink at most %d pixels apart "
              "(limit 2), its middle at most %.2f pixels apart in height (limit 0.75), the ink within %.1f%% (limit 2.5%%)"
              % (len(bands), min(bands.values()), max(bands.values()), worst[0], worst[1], worst[2] * 100))
        for failure in failures:
            print("  DIFFERS " + failure)
        ok = ok and not failures
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    print("embedded TrueType fonts are drawn as Ghostscript draws them" if ok else "FAILED")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
