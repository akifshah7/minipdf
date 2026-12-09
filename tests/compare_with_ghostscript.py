#!/usr/bin/env python3
"""Compares where minipdf puts every glyph of a PDF file, how far each one
advances and what text it stands for with what Ghostscript makes of the same
file. Ghostscript has the real metrics of the standard fonts and its own
reading of the text operators, so agreement here is agreement with something
that is not minipdf.

  python3 tests/compare_with_ghostscript.py build/minipdf FILE.pdf

Prints one line for each difference and a summary; the exit status is 1 when
anything differs that should not. Two differences are expected and only
counted: Ghostscript gives ZapfDingbats text as the bare codes, and names
three Greek letters of the Symbol font by the signs that look like them.
Text that does not run left to right on an unturned page is left out of the
comparison.

Ghostscript 10.02 has a fault of its own in this output for composite fonts:
where a code stands for several UTF-16 units (a ligature's letters, or a
character beyond U+FFFF), the widths it reports for the units after the first
are whatever was in its memory, and every later place in the same string is
off by them. Such a glyph is compared by where it starts and by its text, and
what follows it in the string by text only; both are counted. Where the next
string starts is right again, which checks the advance after all.

For vertical writing Ghostscript reports only where each string starts and
how far it runs down the page. So there the start of the string and the sum
of its glyphs' advances are compared, and the text glyph by glyph. Where the
glyph is drawn relative to that point (the position vector of /DW2 and /W2)
is not in this output; tests/vertical_with_ghostscript.py checks it against
what Ghostscript draws.

For bytes that are no code of the font's CMap Ghostscript reports a
character U+0000 that takes no room. minipdf shows nothing for them, so
those entries are passed over, and counted.
"""
import html
import os
import re
import subprocess
import sys
import unicodedata

TOLERANCE = 0.02  # points; Ghostscript's numbers are rounded to 0.01


def characters(attribute):
    """The text of a c="..." attribute. Ghostscript writes a character beyond
    U+FFFF as its two UTF-16 halves, each a reference of its own, which
    html.unescape would not let through."""
    units = re.sub(r"&#x([0-9a-fA-F]+);", lambda m: chr(int(m[1], 16)), attribute)
    return html.unescape(units)


def joined(halves):
    """Text in which UTF-16 halves that follow each other become one character."""
    return halves.encode("utf-16-le", "surrogatepass").decode("utf-16-le", "replace")


def ghostscript_glyphs(pdf, scratch):
    """Per page, (x, y from the top, x where the advance ends, y there, character, number of the string it is in)."""
    out = os.path.join(scratch, "ghostscript-glyphs.xml")
    try:
        subprocess.check_call(["gs", "-q", "-dNOPAUSE", "-dBATCH", "-sDEVICE=txtwrite", "-dTextFormat=0", "-r7200",
                               "-sOutputFile=" + out, pdf], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        with open(out, encoding="utf-8", errors="replace") as f:
            text = f.read()
    finally:
        if os.path.exists(out):
            os.remove(out)
    pages = []
    passed_over = 0
    for page in text.split("<page>")[1:]:
        glyphs = []
        for string, span in enumerate(page.split("<span ")[1:]):
            for m in re.finditer(r'<char bbox="(-?\d+) (-?\d+) (-?\d+) (-?\d+)" c="(.*?)"/>', span):
                if characters(m[5]) == "\0" and m[1] == m[3]:
                    passed_over += 1   # bytes that were no code
                    continue
                glyphs.append((int(m[1]) / 100, int(m[2]) / 100, int(m[3]) / 100, int(m[4]) / 100, characters(m[5]),
                               string))
        pages.append(glyphs)
    return pages, passed_over


def minipdf_pages(minipdf, pdf):
    """Per page, its height and (x, y from the bottom, advance, font, code, text, whether it runs down the page)."""
    info = subprocess.check_output([minipdf, "--no-window", pdf, "-e", "info"]).decode()
    count = int(re.search(r"^pages\s+(\d+)", info, re.M)[1])
    pages = []
    for number in range(1, count + 1):
        out = subprocess.run([minipdf, "--no-window", pdf, "-e", "page %d; dump; glyphs" % number],
                             stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout.decode("utf-8", "replace")
        box = re.search(r"crop box\s+(-?[\d.]+) (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)", out)
        rotate = re.search(r"rotate\s+(\d+)", out)
        composite = set(re.findall(r"^\s+(?:fonts\s+)?(/\S+)  .*, Type0 ", out, re.M))
        glyphs = []
        for line in out.split("\n"):
            m = re.match(r'\s*(-?[\d.]+)\s+(-?[\d.]+)\s+(-?[\d.]+)\s+([\d.]+)\s+(/\S+)\s+(\d+)  "(.*)"(  down)?$', line)
            if m:
                text = m[7].replace('\\"', '"').replace("\\\\", "\\")
                glyphs.append((float(m[1]), float(m[2]), float(m[3]), m[5], int(m[6]), text, m[8] is not None))
        pages.append({"top": float(box[4]) if box else 0, "left": float(box[1]) if box else 0,
                      "rotate": int(rotate[1]) if rotate else 0, "glyphs": glyphs, "composite": composite})
    return pages


def same_text(ours, theirs, code):
    if ours == theirs:
        return True, False
    # Expected: the bare code for a dingbat, and a sign for the Greek letter it looks like.
    if theirs == chr(code):
        return True, True
    fold = lambda s: unicodedata.normalize("NFKC", s).replace("\u2206", "\u0394")
    return fold(ours) == fold(theirs), True


def main():
    minipdf, pdf = sys.argv[1], sys.argv[2]
    scratch = os.path.dirname(os.path.abspath(minipdf))
    theirs, passed_over = ghostscript_glyphs(pdf, scratch)
    ours = minipdf_pages(minipdf, pdf)
    compared = expected = wrong = skipped = unplaced = columns = 0
    worst_place = worst_advance = 0.0
    if len(theirs) != len(ours):
        print("minipdf reads %d pages, Ghostscript %d" % (len(ours), len(theirs)))
        sys.exit(1)
    for number, (page, gs) in enumerate(zip(ours, theirs), 1):
        if page["rotate"] != 0:
            skipped += len(page["glyphs"])
            continue
        j = 0
        lost = None   # the string in which Ghostscript's places can no longer be used
        column = None  # the string of vertical writing being added up

        def close_column():
            # A string that runs down the page: where it starts, and how far it runs.
            nonlocal compared, wrong, columns, worst_place, worst_advance, column
            if column is None:
                return
            gx, gy, gy1 = column["theirs"]
            place = max(abs(gx - (column["x"] - page["left"])), abs(gy - (page["top"] - column["y"])))
            # From where the first glyph is to where the last one ends, by where minipdf put them.
            column["advance"] = column["y"] - column["last_y"] + column["last_advance"]
            length = abs((gy1 - gy) - column["advance"])
            worst_place, worst_advance = max(worst_place, place), max(worst_advance, length)
            compared += column["glyphs"]
            columns += 1
            if place > TOLERANCE or length > TOLERANCE:
                wrong += 1
                print("page %d: %s a string of %d glyphs running down from %.2f %.2f for %.2f; Ghostscript has it from "
                      "%.2f %.2f for %.2f" % (number, column["font"], column["glyphs"], column["x"], column["y"],
                                              column["advance"], gx + page["left"], page["top"] - gy, gy1 - gy))
            column = None

        for x, y, advance, font, code, text, down in page["glyphs"]:
            n = max(1, len(text.encode("utf-16-le")) // 2)   # Ghostscript counts UTF-16 units
            group = gs[j:j + n]
            j += n
            if len(group) < n:
                print("page %d: Ghostscript has no more glyphs at %s %d %r" % (number, font, code, text))
                wrong += 1
                break
            gx, gy, gx1, gy1 = group[0][0], group[0][1], group[-1][2], group[-1][3]
            theirs_text = joined("".join(g[4] for g in group))
            if not down or (column is not None and column["string"] != group[0][5]):
                close_column()
            if down:
                if column is None:
                    column = {"string": group[0][5], "x": x, "y": y, "advance": 0.0, "glyphs": 0, "font": font,
                              "theirs": (gx, gy, gy1)}
                column["last_y"], column["last_advance"] = y, advance
                column["glyphs"] += 1
                if not same_text(text, theirs_text, code)[0]:
                    wrong += 1
                    print("page %d: %s code %d %r at %.2f %.2f; Ghostscript has %r" % (number, font, code, text, x, y, theirs_text))
                continue
            several = n > 1 and font in page["composite"]
            if group[0][5] == lost or several:
                # Ghostscript's fault (see the top of the file): the text, and the start if that is still good.
                unplaced += 1
                place = 0 if group[0][5] == lost else max(abs(gx - (x - page["left"])), abs(gy - (page["top"] - y)))
                if several:
                    lost = group[0][5]
                if place > TOLERANCE or not same_text(text, theirs_text, code)[0]:
                    wrong += 1
                    print("page %d: %s code %d %r at %.2f %.2f; Ghostscript has %r at %.2f %.2f"
                          % (number, font, code, text, x, y, theirs_text, gx + page["left"], page["top"] - gy))
                continue
            if abs(gy1 - gy) > TOLERANCE or gx1 < gx:
                skipped += 1   # turned text: Ghostscript gives a box, not a baseline
                continue
            compared += 1
            place = max(abs(gx - (x - page["left"])), abs(gy - (page["top"] - y)))
            length = abs((gx1 - gx) - advance)
            worst_place, worst_advance = max(worst_place, place), max(worst_advance, length)
            same, known = same_text(text, theirs_text, code)
            expected += 1 if same and known else 0
            if place > TOLERANCE or length > TOLERANCE or not same:
                wrong += 1
                if wrong <= 20:
                    print("page %d: %s code %d %r at %.2f %.2f advancing %.2f; Ghostscript has %r at %.2f %.2f advancing %.2f"
                          % (number, font, code, text, x, y, advance, theirs_text, gx + page["left"],
                             page["top"] - gy, gx1 - gx))
        close_column()
        if j < len(gs) and page["rotate"] == 0:
            print("page %d: Ghostscript has %d glyphs more than minipdf" % (number, len(gs) - j))
            wrong += 1
    print("%d glyphs compared with Ghostscript: %d differ; furthest apart %.3f pt in place, %.3f pt in advance; "
          "%d with text Ghostscript names differently, as expected; %d not compared (turned text)"
          % (compared, wrong, worst_place, worst_advance, expected, skipped)
          + ("; %d compared by text and start only (several UTF-16 units to a code, where Ghostscript's widths are "
             "not to be trusted)" % unplaced if unplaced else "")
          + ("; %d strings of vertical writing compared by their start, their length and their text" % columns if columns else "")
          + ("; %d places where both pass over bytes that are no code" % passed_over if passed_over else ""))
    sys.exit(1 if wrong or compared == 0 else 0)


if __name__ == "__main__":
    main()
