#!/usr/bin/env python3
"""Checks that the highlights minipdf adds to a file show in another program.

  python3 tests/highlight_with_ghostscript.py build/minipdf build/mkpdf

The highlights are written by code that minipdf's own reader then reads, and
minipdf does not draw them, so a mistake in them would go unnoticed here.
Ghostscript reads each file as well. For each sample file of `mkpdf`, some
text of one page is highlighted into a new file with `highlight`, and then
some more into that file itself, and of the result:

- it starts with the file it was made from, byte for byte;
- Ghostscript reads it without a complaint about anything it had to repair,
  and finds the text in it that it finds in the file it was made from;
- Ghostscript's picture of the page is, outside the highlights, the picture
  of the page before, pixel for pixel;
- inside each highlight every pixel is what it was with the highlighter's
  colour multiplied into it: white is the colour and black still black;
- each highlight has ink of the page under it, so it lies on text.

Where the highlights are is read from what was added to the file
(/QuadPoints), and where the page lies in the picture from `minipdf -e dump`
(the crop box and the quarter turns of the page). A pixel counts as inside a
highlight or outside all of them when its middle is a pixel or more from
the edge; those on an edge are a mix and are left out.

The files are written to a folder next to the minipdf program, which is
removed again.
"""
import os
import re
import shutil
import subprocess
import sys

DPI = 144
COLOUR = (1.0, 0.9, 0.0)

# A name, what mkpdf is asked for, the page, and the two texts to highlight,
# which must not lie over each other.
SAMPLES = [
    ("book", ["book", "20"], 12, "the same text that drawing", "Chapter 12"),
    ("packed", ["--packed", "book", "20"], 12, "cross-reference table", "a key press"),
    ("locked", ["--lock", "128", "--packed", "book", "20"], 7, "Chapter 7", "thousandths of the type size"),
    ("locked40", ["--lock", "40", "book", "20"], 13, "page", "matrix"),
    ("turned", ["--flate", "tour"], 3, "a quarter turn clockwise", "corner"),
    ("spaced", ["tour"], 2, "Character spacing", "AVATAR"),
    ("truetype", ["truetype"], 1, "sphinx of black quartz", "BROWN FOX"),
]


def picture(path):
    """A binary PPM file as (width, height, three bytes a pixel)."""
    with open(path, "rb") as f:
        data = f.read()
    header = re.match(rb"P6\s+(?:#[^\n]*\n)?(\d+)\s+(\d+)\s+(\d+)\s", data)
    return int(header[1]), int(header[2]), data[header.end():]


def ghostscript(arguments, folder):
    done = subprocess.run(["gs", "-q", "-dNOPAUSE", "-dBATCH", "-dSAFER"] + arguments,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(os.environ, TMPDIR=folder))
    return done.returncode, done.stdout.decode("latin-1")


def drawn(folder, pdf, page, name):
    """Ghostscript's picture of one page, the part of it that its crop box shows."""
    out = os.path.join(folder, name + ".ppm")
    code, said = ghostscript(["-sDEVICE=ppmraw", "-r%d" % DPI, "-dUseCropBox", "-dFirstPage=%d" % page,
                              "-dLastPage=%d" % page, "-sOutputFile=" + out, pdf], folder)
    if code != 0 or said.strip():
        sys.exit("Ghostscript could not draw page %d of %s:\n%s" % (page, pdf, said))
    return picture(out)


def text_of(folder, pdf, name):
    out = os.path.join(folder, name + ".txt")
    code, said = ghostscript(["-sDEVICE=txtwrite", "-sOutputFile=" + out, pdf], folder)
    if code != 0:
        sys.exit("Ghostscript could not read the text of %s:\n%s" % (pdf, said))
    with open(out, "rb") as f:
        return f.read()


def check(minipdf, mkpdf, folder, name, arguments, page, first, second):
    source = os.path.join(folder, name + ".pdf")
    marked = os.path.join(folder, name + "-marked.pdf")
    subprocess.check_call([mkpdf] + arguments + [source], stdout=subprocess.DEVNULL)

    def run(pdf, commands):
        done = subprocess.run([minipdf, "--no-window", pdf, "-e", commands], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if done.returncode != 0:
            sys.exit("%s: minipdf -e '%s' failed: %s" % (name, commands, done.stderr.decode()))
        return done.stdout.decode()

    # The first text into a new file, the second into that file itself.
    said = run(source, 'highlight %d "%s" %s' % (page, first, marked))
    said += run(marked, 'highlight %d "%s" %s' % (page, second, marked))
    if len(re.findall(r"^wrote .*: \d+ highlights? on page %d, \d+ bytes \(\d+ added\)$" % page, said, re.M)) != 2:
        sys.exit("%s: highlight did not say what it wrote:\n%s" % (name, said))
    if os.path.exists(marked + ".part"):
        sys.exit("%s: a half-written file was left behind" % name)
    with open(source, "rb") as f:
        before = f.read()
    with open(marked, "rb") as f:
        after = f.read()
    if after[:len(before)] != before or len(after) <= len(before):
        sys.exit("%s: the new file does not start with the old one" % name)

    code, complaints = ghostscript(["-sDEVICE=nullpage", marked], folder)
    if code != 0 or re.search(r"(?i)were encountered|repaired|error|warning", complaints):
        sys.exit("%s: Ghostscript had to repair the new file:\n%s" % (name, complaints))
    text = text_of(folder, source, name)
    if not text.strip() or text != text_of(folder, marked, name + "-marked"):
        sys.exit("%s: Ghostscript finds other text in the new file than in the old" % name)

    # Where the page lies in the picture.
    dump = run(source, "page %d; dump" % page)
    x0, y0, x1, y1 = (float(v) for v in re.search(r"crop box\s+(\S+) (\S+) (\S+) (\S+)", dump).groups())
    turn = int(re.search(r"rotate\s+(\d+)", dump)[1])
    scale = DPI / 72.0

    def place(x, y):
        if turn == 90:
            return (y - y0) * scale, (x - x0) * scale
        if turn == 180:
            return (x1 - x) * scale, (y - y0) * scale
        if turn == 270:
            return (y1 - y) * scale, (x1 - x) * scale
        return (x - x0) * scale, (y1 - y) * scale

    # The corners of each highlight, as the file has them: the start and
    # the end of the top, then of the foot. Around the quad that is the
    # first, second, fourth and third.
    quads = []
    for points in re.findall(rb"/Subtype /Highlight [^>]*?/QuadPoints \[([^\]]*)\]", after[len(before):]):
        numbers = [float(v) for v in points.split()]
        for at in range(0, len(numbers), 8):
            corners = [place(numbers[at + 2 * i], numbers[at + 2 * i + 1]) for i in (0, 1, 3, 2)]
            area = sum(corners[i][0] * corners[(i + 1) % 4][1] - corners[(i + 1) % 4][0] * corners[i][1] for i in range(4))
            quads.append(corners if area > 0 else corners[::-1])
    if len(quads) < 2:
        sys.exit("%s: the new file has no highlights" % name)

    def depth(quad, x, y):
        """How far inside the quad a point is; negative when it is outside by at least that much."""
        least = 1e9
        for i in range(4):
            (ax, ay), (bx, by) = quad[i], quad[(i + 1) % 4]
            length = ((bx - ax) ** 2 + (by - ay) ** 2) ** 0.5
            least = min(least, ((bx - ax) * (y - ay) - (by - ay) * (x - ax)) / length)
        return least

    width, height, old = drawn(folder, source, page, name)
    width2, height2, new = drawn(folder, marked, page, name + "-marked")
    if (width, height) != (width2, height2):
        sys.exit("%s: the page has another size with highlights on it" % name)
    old, new = bytearray(old), bytearray(new)
    inside = wrong = 0
    for number, quad in enumerate(quads):
        pixels = ink = 0
        for y in range(max(0, int(min(p[1] for p in quad)) - 3), min(height, int(max(p[1] for p in quad)) + 4)):
            for x in range(max(0, int(min(p[0] for p in quad)) - 3), min(width, int(max(p[0] for p in quad)) + 4)):
                at = 3 * (y * width + x)
                deepest = max(depth(q, x + 0.5, y + 0.5) for q in quads)
                if deepest >= 1 and depth(quad, x + 0.5, y + 0.5) >= 1:
                    pixels += 1
                    ink += 1 if sum(old[at:at + 3]) < 384 else 0
                    if any(abs(new[at + i] - old[at + i] * COLOUR[i]) > 2 for i in range(3)):
                        wrong += 1
                if deepest > -1:
                    # Dealt with here, or on an edge: not part of what has to be as it was.
                    old[at:at + 3] = new[at:at + 3] = b"\0\0\0"
        inside += pixels
        if pixels < 40 or ink < pixels * 0.03 or ink > pixels * 0.7:
            sys.exit("%s: highlight %d does not lie on text: %d pixels, %d of them with ink" % (name, number + 1, pixels, ink))
    if wrong:
        sys.exit("%s: %d of the %d pixels inside the highlights are not the page with the colour multiplied into it"
                 % (name, wrong, inside))
    if old != new:
        different = sum(1 for at in range(0, len(old), 3) if old[at:at + 3] != new[at:at + 3])
        sys.exit("%s: %d pixels outside the highlights are not what they were" % (name, different))
    print("mkpdf %s, page %d: %d highlighted stretches, %d pixels inside them at %d dots per inch"
          % (" ".join(arguments), page, len(quads), inside, DPI))


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    minipdf, mkpdf = sys.argv[1], sys.argv[2]
    folder = os.path.join(os.path.dirname(os.path.abspath(minipdf)), "highlight-ghostscript")
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    try:
        for sample in SAMPLES:
            check(minipdf, mkpdf, folder, *sample)
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    print("highlights show in Ghostscript where they were made")


if __name__ == "__main__":
    main()
