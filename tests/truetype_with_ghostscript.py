#!/usr/bin/env python3
"""Checks the reading of TrueType fonts against Ghostscript, three ways.

  python3 tests/truetype_with_ghostscript.py build/minipdf build/mkpdf

There are no font files on the machine the reader was written on, so the
fonts it is tried on come from the project's own writer (tools/ttfwriter),
and a misreading of the format that the writer shares with the reader would
go round unnoticed. Ghostscript settles it: it has two TrueType readers of
its own, and both read the same font file.

1. `mkpdf font` writes the sample font as a file, and `mkpdf truetype` a PDF
   that embeds it. Ghostscript loads the file and prints the outline of every
   glyph (charpath, pathforall), once with its own TrueType code
   (-dDisableFAPI) and once with FreeType, which it uses by default. minipdf
   prints the outlines it reads from the PDF (`outlines`). Every point must
   agree. Ghostscript gives curves as cubic ones, so minipdf's quadratic
   curves are converted for the comparison, and where a contour starts is
   not compared. Through FreeType, Ghostscript scales a glyph by a factor
   that is up to one percent off, the same for all glyphs of a font; that
   factor is worked out from all points together and taken away.

2. The PDF embeds the same glyphs in five more programs, laid out in other
   ways (four-byte loca, points written in full, no code maps): minipdf must
   read the same outlines from each.

3. Ghostscript writes a PDF of its own that uses the font (pdfwrite). The
   program in that file has Ghostscript's tables around the glyph data, and
   Ghostscript's choice of codes. For every character on the page, the
   glyph minipdf finds for its code must have the outline that character
   has in the sample font, and the text must read as it was written.

The files are written next to the minipdf program and removed again.
"""
import os
import re
import subprocess
import sys

FONT = "SampleBlock-Regular"
LINES = ["THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG. 0123456789",
         "Sphinx of black quartz, judge my vow: (1+2=3) <A/B>; A-Z!?"]
NAMED = ["Aacute", "eacute", "Aring", "aring", "odieresis", "exclamdown", "questiondown", "ordfeminine", "ordmasculine"]

# Prints, for the glyphs 0 to COUNT-1 by number, the advance and the path.
# The glyphs are reached through fonts made of the loaded one, each with 256
# glyphs named by their numbers under the codes 0 to 255.
OUTLINES = r"""
/base /%(font)s findfont def
/count %(count)d def
/size %(size)d def
/numbered {   %% first glyph -> font
  /first exch def
  base dup length dict begin { 1 index /FID ne { def } { pop pop } ifelse } forall
  /Encoding 256 array def
  /CharStrings 257 dict def
  CharStrings /.notdef 0 put
  0 1 255 {
    /i exch def
    first i add count lt {
      /digits first i add 10 string cvs def
      /name digits length 1 add string def
      name 0 103 put
      name 1 digits putinterval
      name cvn dup CharStrings exch first i add put
      Encoding exch i exch put
    } { Encoding i /.notdef put } ifelse
  } for
  currentdict end /Numbered exch definefont
} def
/one 1 string def
0 256 count 1 sub {
  /start exch def
  start numbered size scalefont setfont
  0 1 255 {
    /i exch def
    start i add count lt {
      one 0 i put
      (glyph ) print start i add =
      mark {
        newpath 0 0 moveto one false charpath
        (advance ) print one stringwidth pop =
        { exch =only ( ) print =only ( M) = }
        { exch =only ( ) print =only ( L) = }
        { 6 array astore { =only ( ) print } forall (C) = }
        { (Z) = } pathforall
      } stopped { (REFUSED) = } if cleartomark
    } if
  } for
} for
"""


def run(command, folder=None):
    # Ghostscript keeps its temporary files where TMPDIR says: next to the others.
    env = dict(os.environ, TMPDIR=folder) if folder else None
    done = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    out = done.stdout.decode("utf-8", "replace")
    if done.returncode != 0:
        sys.exit("%s failed:\n%s" % (" ".join(command), out))
    return out


def cubic(start, control, end):
    """A quadratic curve as the cubic curve of the same shape."""
    return ("C", start[0] + 2 / 3 * (control[0] - start[0]), start[1] + 2 / 3 * (control[1] - start[1]),
            end[0] + 2 / 3 * (control[0] - end[0]), end[1] + 2 / 3 * (control[1] - end[1]), end[0], end[1])


def minipdf_outlines(minipdf, pdf, resource, names=None):
    """{glyph: (advance, [contour, ...])} as `outlines` prints them; a contour
    is its pieces, each ("L", x, y) or ("C", six numbers). `names` gets the
    name of each glyph."""
    glyphs, glyph = {}, None
    out = run([minipdf, "--no-window", pdf, "-e", "outlines " + resource])
    for line in out.split("\n"):
        head = re.match(r'glyph (\d+)(?: "([^"]*)")?: (.*)', line)
        if head:
            if head.group(3).startswith("cannot be read"):
                sys.exit("minipdf: %s of %s: %s" % (resource, pdf, line))
            glyph = int(head.group(1))
            glyphs[glyph] = (float(re.match(r"advance (\d+)", head.group(3)).group(1)), [])
            if names is not None:
                names[glyph] = head.group(2)
        elif line.startswith("  M "):
            words = line.split()
            point = (float(words[1]), float(words[2]))
            start, pieces, at = point, [], 3
            while words[at] != "Z":
                if words[at] == "L":
                    point = (float(words[at + 1]), float(words[at + 2]))
                    pieces.append(("L",) + point)
                    at += 3
                else:
                    control = (float(words[at + 1]), float(words[at + 2]))
                    end = (float(words[at + 3]), float(words[at + 4]))
                    pieces.append(cubic(point, control, end))
                    point = end
                    at += 5
            glyphs[glyph][1].append(closed(start, pieces))
    return glyphs


def closed(start, pieces):
    """The pieces of a contour all the way round: the straight piece that
    closing it draws is added when there is one."""
    end = pieces[-1][-2:] if pieces else start
    if abs(end[0] - start[0]) > 1e-9 or abs(end[1] - start[1]) > 1e-9:
        pieces = pieces + [("L",) + tuple(start)]
    return pieces


def ghostscript_outlines(folder, count, size, units, own_reader):
    program = os.path.join(folder, "truetype-check.ps")
    with open(program, "w") as f:
        f.write(OUTLINES % {"font": FONT, "count": count, "size": size})
    command = ["gs", "-q", "-dNODISPLAY", "-dBATCH", "-dNOPAUSE", "-dNOSAFER", "-sFONTPATH=" + folder]
    if own_reader:
        command.append("-dDisableFAPI")
    out = run(command + [program], folder)
    scale = units / size
    glyphs, glyph, start, pieces = {}, None, None, []
    for line in out.split("\n"):
        words = line.split()
        if not words:
            continue
        if words[0] == "glyph":
            glyph = int(words[1])
            glyphs[glyph] = [0.0, []]
        elif words[0] == "advance":
            glyphs[glyph][0] = float(words[1]) * scale
        elif words[0] == "REFUSED":
            glyphs[glyph] = None
        elif words[-1] == "M":
            start, pieces = (float(words[0]) * scale, float(words[1]) * scale), []
        elif words[-1] == "L":
            pieces.append(("L", float(words[0]) * scale, float(words[1]) * scale))
        elif words[-1] == "C":
            pieces.append(("C",) + tuple(float(w) * scale for w in words[:6]))
        elif words[-1] == "Z":
            # Ghostscript ends a contour with a straight piece back to its
            # start even when that piece has no length.
            if pieces and pieces[-1][0] == "L" and len(pieces) > 1:
                last, before = pieces[-1][-2:], pieces[-2][-2:]
                if abs(last[0] - before[0]) < 1e-9 and abs(last[1] - before[1]) < 1e-9:
                    pieces = pieces[:-1]
            glyphs[glyph][1].append(pieces)
        else:
            sys.exit("Ghostscript: cannot read " + line)
    if len(glyphs) != count:
        sys.exit("Ghostscript printed %d glyphs of %d:\n%s" % (len(glyphs), count, out[:2000]))
    return glyphs


def numbers(contour):
    return [v for piece in contour for v in piece[1:]]


def match(ours, theirs, factor, tolerance):
    """How far apart two contours are at most, in font units, when they are
    the same pieces within the tolerance, starting anywhere; else None."""
    if len(ours) != len(theirs):
        return None
    for turn in range(len(ours)):
        turned = ours[turn:] + ours[:turn]
        if [p[0] for p in turned] != [p[0] for p in theirs]:
            continue
        apart = max([abs(a * factor - b) for a, b in zip(numbers(turned), numbers(theirs))] or [0.0])
        if apart <= tolerance:
            return apart
    return None


def compare(ours, theirs, label, tolerance, fitted, left_out=()):
    """Counts the glyphs whose outlines differ, and says which. The glyphs in
    `left_out` are not compared."""
    factor = 1.0
    if fitted:
        # The one factor that brings all of our points nearest theirs.
        top = bottom = 0.0
        for glyph in ours:
            if theirs[glyph] is None:
                continue
            mine = [v for c in ours[glyph][1] for v in sorted(numbers(c))]
            other = [v for c in theirs[glyph][1] for v in sorted(numbers(c))]
            if len(mine) == len(other):
                top += sum(a * b for a, b in zip(mine, other))
                bottom += sum(a * a for a in mine)
        factor = top / bottom if bottom else 1.0
        if abs(factor - 1) > 0.02:
            sys.exit("%s: its outlines are %.4f times the size of minipdf's" % (label, factor))
    wrong, contours, points, refused, furthest = 0, 0, 0, [], 0.0
    for glyph in sorted(ours):
        advance, mine = ours[glyph]
        if theirs[glyph] is None:
            refused.append(glyph)
            continue
        if glyph in left_out:
            continue
        their_advance, other = theirs[glyph]
        problem = None
        if abs(advance - their_advance) > 0.01:
            problem = "advance %g, not %g" % (advance, their_advance)
        elif len(mine) != len(other):
            problem = "%d contours, not %d" % (len(mine), len(other))
        else:
            for n, (a, b) in enumerate(zip(mine, other)):
                apart = match(a, b, factor, tolerance)
                if apart is None:
                    problem = "contour %d differs:\n    minipdf      %s\n    %s  %s" % (n + 1, a, label, b)
                    break
                furthest = max(furthest, apart)
        contours += len(mine)
        points += sum(len(numbers(c)) // 2 for c in mine)
        if problem:
            wrong += 1
            print("glyph %d: %s" % (glyph, problem))
    print("%d glyphs (%d contours, %d points) compared with %s: %d differ (at most %.3f units apart%s)%s" % (
        len(ours) - len(refused) - len(left_out), contours, points, label, wrong, furthest,
        ", after scaling by %.5f" % factor if fitted else "",
        "; it does not read glyphs %s" % ", ".join(str(g) for g in refused) if refused else ""))
    return wrong, refused


def font_table(minipdf, pdf, resource):
    """{code: glyph} as `font` prints it, and the units to the em."""
    out = run([minipdf, "--no-window", pdf, "-e", "font " + resource])
    codes = {int(m.group(1)): int(m.group(2)) for m in re.finditer(r"^ +(\d+) +(\d+) +\d+  ", out, re.M)}
    return codes, int(re.search(r"(\d+) units to the em", out).group(1)), out


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    minipdf, mkpdf = sys.argv[1], sys.argv[2]
    folder = os.path.dirname(os.path.abspath(minipdf))
    files = ["truetype-check.ttf", "truetype-check.pdf", "truetype-check.ps", "truetype-check-gs.ps",
             "truetype-check-gs.pdf"]
    font, pdf, _, source, written = [os.path.join(folder, name) for name in files]
    wrong = 0
    try:
        run([mkpdf, "font", font])
        run([mkpdf, "truetype", pdf])
        dump = run([minipdf, "--no-window", pdf, "-e", "dump"])
        embedded = re.findall(r"/(F\d+)  .*embedded TrueType program read \(", dump)
        if len(embedded) != 6:
            sys.exit("the sample page should have 6 embedded TrueType fonts:\n" + dump)

        # 1. Against both of Ghostscript's readers.
        codes, units, _ = font_table(minipdf, pdf, embedded[0])
        names = {}
        ours = minipdf_outlines(minipdf, pdf, embedded[0], names)
        # Ghostscript's own reader stops short of FreeType in two places:
        # it does not read a glyph whose parts are fitted point to point
        # (Aring, aring), and where a part's offset is to be scaled with
        # the part it leaves the offset as it is (ordfeminine,
        # ordmasculine). minipdf does what FreeType does, so those four
        # are left to FreeType.
        number = {name: glyph for glyph, name in names.items()}
        fitted = sorted(number[name] for name in ("Aring", "aring"))
        differ, refused = compare(ours, ghostscript_outlines(folder, len(ours), units, units, True),
                                  "Ghostscript's reader", 0.02, False,
                                  {number["ordfeminine"], number["ordmasculine"]})
        wrong += differ
        if refused != fitted:
            wrong += 1
            print("Ghostscript's reader was expected to refuse the glyphs %s and no others" % fitted)
        # At 32 times the em in pixels: Ghostscript rounds the control
        # points it makes of FreeType's by up to a pixel or so, which at
        # that size is 0.03 units.
        differ, refused = compare(ours, ghostscript_outlines(folder, len(ours), 32 * units, units, False),
                                  "FreeType in Ghostscript", 0.04, True)
        wrong += differ + len(refused)

        # 2. The same glyphs in the other layouts.
        same = 0
        for resource in embedded[1:]:
            other = minipdf_outlines(minipdf, pdf, resource)
            if other == ours:
                same += 1
            else:
                wrong += 1
                print("font /%s: its outlines are not those of /%s" % (resource, embedded[0]))
        print("%d other layouts of the font read alike" % same)

        # 3. A PDF from Ghostscript with the font in it.
        with open(source, "w") as f:
            f.write("/%s findfont 14 scalefont setfont\n" % FONT)
            for n, line in enumerate(LINES):
                f.write("72 %d moveto (%s) show\n" % (700 - 30 * n, line.replace("(", r"\(").replace(")", r"\)")))
            f.write("72 600 moveto %s\nshowpage\n" % " ".join("/%s glyphshow" % name for name in NAMED))
        run(["gs", "-q", "-dNOPAUSE", "-dBATCH", "-dNOSAFER", "-sDEVICE=pdfwrite", "-sFONTPATH=" + folder,
             "-sOutputFile=" + written, source], folder)
        dump = run([minipdf, "--no-window", written, "-e", "dump"])
        fonts = re.findall(r"/(\S+)  .*embedded TrueType program read \((\d+) glyphs?\)", dump)
        if not fonts:
            sys.exit("minipdf finds no embedded TrueType font in the PDF Ghostscript wrote:\n" + dump)
        # What each character should look like: by its WinAnsi code in the sample.
        expected = {bytes([code]).decode("cp1252"): ours[glyph] for code, glyph in codes.items() if code not in (160, 173)}
        text = run([minipdf, "--no-window", written, "-e", "text"])
        for line in LINES:
            if line not in text:
                wrong += 1
                print("the text of Ghostscript's PDF does not read %r:\n%s" % (line, text))
        compared = 0
        outlines = {name: minipdf_outlines(minipdf, written, name) for name, _ in fonts}
        tables = {name: font_table(minipdf, written, name)[0] for name, _ in fonts}
        for line in run([minipdf, "--no-window", written, "-e", "glyphs"]).split("\n")[1:]:
            m = re.match(r'\s*[-\d.]+\s+[-\d.]+\s+[-\d.]+\s+[-\d.]+\s+/(\S+)\s+(\d+)\s+"(.*)"', line)
            if not m or m.group(1) not in outlines or len(m.group(3)) != 1 or m.group(3) not in expected:
                continue
            name, code, character = m.group(1), int(m.group(2)), m.group(3)
            glyph = tables[name].get(code, 0)
            compared += 1
            if outlines[name].get(glyph) != expected[character]:
                wrong += 1
                print("Ghostscript's PDF: code %d of /%s (%r) is glyph %d, which is not the outline of %r" % (
                    code, name, character, glyph, character))
        if compared < sum(len(line) for line in LINES) + len(NAMED):
            wrong += 1
            print("only %d characters of Ghostscript's PDF could be compared" % compared)
        print("%d characters of a PDF written by Ghostscript have the outlines of the sample font" % compared)
    finally:
        for name in files:
            path = os.path.join(folder, name)
            if os.path.exists(path):
                os.remove(path)
    if wrong:
        sys.exit(1)
    print("TrueType outlines are read as Ghostscript reads them")


if __name__ == "__main__":
    main()
