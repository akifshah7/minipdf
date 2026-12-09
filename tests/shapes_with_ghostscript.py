#!/usr/bin/env python3
"""Checks the filling of paths and the lines along them against Ghostscript's.

  python3 tests/shapes_with_ghostscript.py build/minipdf build/mkpdf

Both programs draw the page of `mkpdf shapes`, which is filled by the
non-zero rule, the page of `mkpdf evenodd`, which has the same paths filled
by each of the two rules side by side, the page of `mkpdf lines`, whose
paths are drawn as lines of many widths, and the page of `mkpdf joins`,
which has the same lines with each of the three kinds of corner side by
side, at 100 and at 172 dots per inch, and the pictures are compared shape
by shape. (All four pages are a whole
number of pixels high at those sizes. Where a page is not, Ghostscript puts
the bottom of the page on the bottom of the picture and minipdf the top on
the top, and everything is half a pixel apart.) Where the shapes are and
what they are made of comes from `minipdf -e dump`, which lists the box of
every shape; shapes whose boxes touch are taken together (the three discs
that cover each other, the fan of bars). The box of a line is that of its
path, so it is widened by five line widths, which is as far as a pointed
corner reaches, or by 12 points for the widest lines, whose corners on these
pages reach no further. For each such group, in a rectangle two pixels wider than
its box:

- the middle of the ink (its centre of gravity), which says where the shape
  is and does not depend on how its edges are drawn;
- how much ink there is, which says how large it is, and whether a hole is
  open or an overlap filled;
- how much the two pictures differ pixel by pixel, as a share of the ink.

Ink is what a pixel lacks of white, over its red, green and blue, so a
shape in the wrong colour has the wrong ink.

Ghostscript is told to count a pixel as inside a shape by its middle
(.setfilladjust2), where by default it fills every pixel a shape touches;
not to move lines onto whole pixels (setstrokeadjust); and to turn CMYK into
RGB by the plain formula (-dUseFastColor), not through a colour profile. Its
greys come from 16 points tried in each pixel, which places an edge only to
a quarter of a pixel, so it draws at four times the size and scales the
picture down (-dDownScaleFactor), which places an edge to a sixteenth. A
level or upright edge is still out by up to half of that along its whole
length, so the outline of a rectangle can have a few percent more or less
ink than it should, and a line or bar a third of a pixel wide ten percent.
There are therefore three sets of limits: for filled shapes; for lines at
least a pixel and a half wide, whose ink is all edge, so that the pictures
differ in more of it; and wide ones for the rows of fine detail and fine
lines and for lines thinner than that, which a shape in the wrong place or
of the wrong size would still be outside. That thin shapes and lines have
exactly the ink of their size is for the unit tests (tests/test_shapes.cpp,
tests/test_lines.cpp, tests/test_render.cpp). The colours of the two differ
by one step in 255 in places, which moves the middle of the ink of shapes in
several colours by up to an eighth of a pixel.

Left out are the groups with text across them or clipped by text, three on
the first page, since Ghostscript draws its letters in another font; and
lines of width 0, the thinnest line there is, which minipdf draws one pixel
wide and Ghostscript as wide as one of the points it tries, here a
sixteenth of a pixel.

The files are written to a folder next to the minipdf program, which is
removed again.
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import zlib



def picture(path):
    """A binary PPM file as (width, height, three bytes a pixel)."""
    with open(path, "rb") as f:
        data = f.read()
    header = re.match(rb"P6\s+(?:#[^\n]*\n)?(\d+)\s+(\d+)\s+(\d+)\s", data)
    return int(header[1]), int(header[2]), data[header.end():]


def png(path):
    """A PNG file of 8-bit RGB, as Ghostscript's png16m device writes it, as (width, height, three bytes a pixel)."""
    with open(path, "rb") as f:
        data = f.read()
    at, packed, width, height = 8, b"", 0, 0
    while at < len(data):
        length, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + length]
        at += 12 + length
        if kind == b"IHDR":
            width, height, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if (depth, colour, interlace) != (8, 2, 0):
                sys.exit("%s is not a plain 8-bit RGB PNG" % path)
        elif kind == b"IDAT":
            packed += body
    raw, stride = zlib.decompress(packed), width * 3
    pixels, before = bytearray(), bytearray(stride)
    for y in range(height):
        kind, row = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        # Each row is stored as its difference from the byte to the left, the row above, their mean, or Paeth's pick.
        if kind == 1:
            for i in range(3, stride):
                row[i] = (row[i] + row[i - 3]) & 255
        elif kind == 2:
            row = bytearray((a + b) & 255 for a, b in zip(row, before))
        elif kind == 3:
            for i in range(stride):
                row[i] = (row[i] + ((row[i - 3] if i >= 3 else 0) + before[i]) // 2) & 255
        elif kind == 4:
            for i in range(stride):
                a, b, c = (row[i - 3] if i >= 3 else 0), before[i], (before[i - 3] if i >= 3 else 0)
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                row[i] = (row[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        pixels += row
        before = row
    return width, height, bytes(pixels)


def touch(a, b, margin=0.0):
    return a[0] <= b[2] + margin and b[0] <= a[2] + margin and a[1] <= b[3] + margin and b[1] <= a[3] + margin


def read_dump(dump):
    """The height of the page, the boxes of the shapes, roughly those of the text runs, and the y of the heading
    over the fine detail (None on a page without one)."""
    shapes, runs, fine, part = [], [], None, None
    height = float(re.search(r"^  shown at   [\d.]+ x ([\d.]+) pt", dump, re.M)[1])
    for line in dump.split("\n"):
        if line.startswith("  runs "):
            part = "runs"
        elif line.startswith("  shapes ") and " x0 " in line:
            part = "shapes"
        elif part == "runs":
            run = re.match(r'\s+(-?[\d.]+)\s+(-?[\d.]+)\s+([\d.]+)\s+[\d.]+\s+/\S+\s+#\w+\s+"(.*)"', line)
            if run:
                x, y, size = float(run[1]), float(run[2]), float(run[3])
                runs.append((x, y - 0.25 * size, x + 0.6 * size * len(run[4]), y + 0.8 * size))
                if run[4].startswith("Fine "):
                    fine = y
        elif part == "shapes":
            shape = re.match(r"\s+(-?[\d.]+)\s+(-?[\d.]+)\s+(-?[\d.]+)\s+(-?[\d.]+)\s+#\w+\s", line)
            if shape:
                box = [float(shape[i]) for i in range(1, 5)]
                # A line: how wide it is where it is narrowest and widest, 0 for the thinnest line there is.
                wide = re.search(r"\(line (?:([\d.]+) to )?([\d.]+) wide(?:, [a-z ]+)?\)$", line)
                width = float(wide[1] or wide[2]) if wide else 0.0 if "(line as thin as can be" in line else None
                reach = min(5 * float(wide[2]), 12.0) if wide else 0.0
                shapes.append(([box[0] - reach, box[1] - reach, box[2] + reach, box[3] + reach], width))
    return height, shapes, runs, fine


def groups_of(shapes):
    """Shapes whose boxes touch, each group as the box around it, the number of shapes in it, and the width of
    the thinnest line among them (None for a group of fills)."""
    groups = []
    for box, width in shapes:
        box, count = list(box), 1
        for other in [g for g in groups if touch(g[0], box, 1.0)]:
            groups.remove(other)
            box = [min(box[0], other[0][0]), min(box[1], other[0][1]), max(box[2], other[0][2]), max(box[3], other[0][3])]
            count += other[1]
            if other[2] is not None:
                width = other[2] if width is None else min(width, other[2])
        groups.append((box, count, width))
    return groups


def measure(width, height, theirs, ours, box, page_height, dpi):
    """For the rectangle around a box, in both pictures: the ink in pixels and its middle; and their difference."""
    scale = dpi / 72.0
    x0, x1 = max(int(box[0] * scale) - 2, 0), min(int(box[2] * scale) + 3, width)
    y0, y1 = max(int((page_height - box[3]) * scale) - 2, 0), min(int((page_height - box[1]) * scale) + 3, height)
    result, rows = [], []
    for pixels in (theirs, ours):
        ink = sum_x = sum_y = 0
        mine = []
        for y in range(y0, y1):
            row = pixels[3 * (y * width + x0):3 * (y * width + x1)]
            mine.append(row)
            dark = len(row) * 255 - sum(row)
            if dark:
                ink += dark
                sum_y += dark * (y + 0.5)
                sum_x += sum((255 - value) * (x0 + i // 3 + 0.5) for i, value in enumerate(row) if value != 255)
        rows.append(mine)
        result.append((ink / 255.0, sum_x / ink if ink else 0.0, sum_y / ink if ink else 0.0))
    difference = sum(sum(abs(p - q) for p, q in zip(a, b)) for a, b in zip(*rows) if a != b)
    return result[0], result[1], difference / 255.0


class Limits:
    def __init__(self, middle, ink, difference):
        self.middle, self.ink, self.difference = middle, ink, difference
        self.worst = [0.0, 0.0, 0.0]
        self.count = 0
        self.failures = []

    def check(self, label, theirs, ours, difference):
        ink = max(theirs[0], 1.0)
        off = max(abs(theirs[1] - ours[1]), abs(theirs[2] - ours[2]))
        values = (off, abs(ours[0] - theirs[0]) / ink, difference / ink)
        self.worst = [max(a, b) for a, b in zip(self.worst, values)]
        self.count += 1
        if theirs[0] < 1 or values[0] > self.middle or values[1] > self.ink or values[2] > self.difference:
            self.failures.append("%s: the middle of the ink is %.2f pixels apart, Ghostscript has %.1f pixels of ink and "
                                 "minipdf %.1f, and they differ in %.1f" % (label, off, theirs[0], ours[0], difference))

    def report(self, what):
        print("%d %s: the middle of the ink at most %.2f pixels apart (limit %.2f), the ink within %.1f%% (limit %.0f%%), "
              "the pictures at most %.1f%% of the ink apart (limit %.0f%%)"
              % (self.count, what, self.worst[0], self.middle, self.worst[1] * 100, self.ink * 100, self.worst[2] * 100,
                 self.difference * 100))
        for failure in self.failures:
            print("  DIFFERS " + failure)
        return not self.failures


def compare(minipdf, mkpdf, kind, folder):
    """Has both draw one of mkpdf's pages and compares their shapes. True when all are within the limits."""
    page, theirs_file, ours_file = (os.path.join(folder, name) for name in (kind + ".pdf", "ghostscript.png", "minipdf.ppm"))
    subprocess.check_call([mkpdf, kind, page], stdout=subprocess.DEVNULL)
    dump = subprocess.run([minipdf, "--no-window", page, "-e", "dump"], stdout=subprocess.PIPE, check=True).stdout.decode()
    page_height, shapes, runs, fine = read_dump(dump)
    if not shapes or "not drawn  nothing: everything on the page was drawn" not in dump:
        sys.exit("the page of `mkpdf %s` did not read as expected:\n%s" % (kind, dump))
    groups = sorted(groups_of(shapes), key=lambda g: (-g[0][3], g[0][0]))
    with_text = [g for g in groups if any(touch(g[0], run) for run in runs)]
    thinnest = [g for g in groups if g[2] == 0 and g not in with_text]
    compared = [g for g in groups if g not in with_text and g not in thinnest]
    even_odd, lines = len(re.findall(r"\(even-odd\)", dump)), len(re.findall(r"\(line [^)]*\)$", dump, re.M))
    print("mkpdf %s: %d shapes in %d groups, %d of the shapes filled by the even-odd rule and %d of them lines; left out "
          "are %d of the groups with text across or around them and %d of lines of width 0"
          % (kind, len(shapes), len(groups), even_odd, lines, len(with_text), len(thinnest)))
    ok = True
    for dpi in (100, 172):
        if page_height * dpi % 72:
            sys.exit("the page of `mkpdf %s` is not a whole number of pixels high at %d dots per inch" % (kind, dpi))
        done = subprocess.run(["gs", "-q", "-dNOPAUSE", "-dBATCH", "-dSAFER", "-sDEVICE=png16m", "-r%d" % (4 * dpi),
                               "-dDownScaleFactor=4", "-dTextAlphaBits=4", "-dGraphicsAlphaBits=4", "-dUseFastColor=true",
                               "-sOutputFile=" + theirs_file, "-c", "0 0 .setfilladjust2 false setstrokeadjust", "-f", page],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(os.environ, TMPDIR=folder))
        printed = done.stdout.decode(errors="replace")
        if done.returncode != 0 or "Error" in printed:
            sys.exit("Ghostscript could not draw:\n" + printed)
        subprocess.check_call([minipdf, "--no-window", page, "-e", "save %s %d" % (ours_file, dpi)], stdout=subprocess.DEVNULL)
        theirs, ours = png(theirs_file), picture(ours_file)
        if theirs[:2] != ours[:2]:
            sys.exit("the pictures differ in size: Ghostscript %dx%d, minipdf %dx%d" % (theirs[:2] + ours[:2]))
        plain, drawn, detail = Limits(0.25, 0.01, 0.02), Limits(0.25, 0.01, 0.04), Limits(2.0, 0.12, 0.25)
        for box, count, width in compared:
            a, b, difference = measure(theirs[0], theirs[1], theirs[2], ours[2], box, page_height, dpi)
            label = "the %s in the box %g %g %g %g" % ("shape" if count == 1 else "%d shapes" % count, *box)
            if (fine is not None and box[3] < fine) or (width is not None and width * dpi / 72 < 1.5):
                detail.check(label, a, b, difference)
            else:
                (plain if width is None else drawn).check(label, a, b, difference)
        for limits, what in ((plain, "filled shapes"), (drawn, "lines"), (detail, "fine detail")):
            if limits.count:
                ok = limits.report("groups of %s at %d dots per inch" % (what, dpi)) and ok
    return ok


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    minipdf, mkpdf = sys.argv[1], sys.argv[2]
    folder = os.path.join(os.path.dirname(os.path.abspath(minipdf)), "shapes-with-ghostscript")
    shutil.rmtree(folder, ignore_errors=True)
    os.mkdir(folder)
    ok = True
    try:
        for kind in ("shapes", "evenodd", "lines", "joins"):
            ok = compare(minipdf, mkpdf, kind, folder) and ok
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    print("paths are filled and drawn as Ghostscript fills and draws them" if ok else "FAILED")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
