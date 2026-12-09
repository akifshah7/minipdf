#!/usr/bin/env python3
"""Writes the tables the viewer keeps for the 14 standard PDF fonts, which a
file may use without carrying them:

  src/font/metrics_data.inc     the advance width of every glyph of each font
  src/font/glyphlist_data.inc   the Unicode character of each glyph name
  src/pdf/encoding_data.inc     the glyph name of each code in the named
                                encodings and in Symbol and ZapfDingbats
  src/font/macglyphs_data.inc   the names of the 258 glyphs of the first
                                Macintosh fonts, which the post table of a
                                TrueType font names its glyphs by

  python3 scripts/make_font_tables.py            (from the top of the repository)
  python3 scripts/make_font_tables.py --check    compare instead of writing; exit 1 on a difference

Everything is read out of Ghostscript: the widths from the URW fonts it
carries, which were drawn to have the metrics of the Adobe originals; the
encodings and the glyph list from its resources. Ghostscript is only run
here, to make the tables; the viewer does not use it. Temporary files go to
scratch/ and are removed again.
"""
import os
import subprocess
import sys

# The metric sets, in the order of font::StandardFont after None. Courier has
# one width for everything in all four of its forms.
LATIN = ["Helvetica", "Helvetica-Bold", "Helvetica-Oblique", "Helvetica-BoldOblique",
         "Times-Roman", "Times-Bold", "Times-Italic", "Times-BoldItalic"]
COURIER = ["Courier", "Courier-Bold", "Courier-Oblique", "Courier-BoldOblique"]
ENCODINGS = ["StandardEncoding", "WinAnsiEncoding", "MacRomanEncoding", "MacExpertEncoding", "PDFDocEncoding"]

POSTSCRIPT = r"""
/widths {
  dup =only ( ) print
  findfont 1000 scalefont dup setfont
  /CharStrings get { pop dup =only (=) print 0 0 moveto glyphshow currentpoint pop =only ( ) print } forall
  () =
} def
gsave nulldevice
(FONTS) =
[%s] { widths } forall
grestore
(ENCODINGS) =
[%s] { dup =only ( ) print /Encoding findresource { =only ( ) print } forall () = } forall
[/Symbol /ZapfDingbats] { dup =only ( ) print findfont /Encoding get { =only ( ) print } forall () = } forall
(GLYPHS) =
/Unicode /Decoding findresource { exch =only ( ) print = } forall
(MACGLYPHS) =
(gs_mgl_e.ps) runlibfile /MacGlyphEncoding findencoding { = } forall
"""


def ask_ghostscript():
    os.makedirs("scratch", exist_ok=True)
    path = "scratch/font_tables.ps"
    fonts = " ".join("/" + name for name in LATIN + COURIER + ["Symbol", "ZapfDingbats"])
    try:
        with open(path, "w") as f:
            f.write(POSTSCRIPT % (fonts, " ".join("/" + name for name in ENCODINGS)))
        out = subprocess.check_output(["gs", "-q", "-dNODISPLAY", "-dBATCH", "-dNOPAUSE", "-dNOSAFER", path]).decode()
    finally:
        if os.path.exists(path):
            os.remove(path)
    widths, encodings, glyphs, mac_glyphs = {}, {}, {}, []
    section = None
    for line in out.split("\n"):
        if line in ("FONTS", "ENCODINGS", "GLYPHS", "MACGLYPHS"):
            section = line
            continue
        parts = line.split()
        if not parts:
            continue
        if section == "FONTS":
            table = {}
            for item in parts[1:]:
                name, width = item.rsplit("=", 1)
                if float(width) != int(float(width)) or not 0 <= float(width) < 65535:
                    raise SystemExit("%s: the width of %s is %s" % (parts[0], name, width))
                table[name] = int(float(width))
            widths[parts[0]] = table
        elif section == "ENCODINGS":
            if len(parts) != 257:
                raise SystemExit("%s has %d codes" % (parts[0], len(parts) - 1))
            encodings[parts[0]] = [None if name == ".notdef" else name for name in parts[1:]]
        elif section == "GLYPHS":
            if len(parts) != 2:
                raise SystemExit("glyph list: cannot read " + line)
            glyphs[parts[0]] = int(parts[1])
        elif section == "MACGLYPHS":
            if len(parts) != 1:
                raise SystemExit("Macintosh glyph names: cannot read " + line)
            mac_glyphs.append(parts[0])
    version = subprocess.check_output(["gs", "--version"]).decode().strip()
    return version, widths, encodings, glyphs, mac_glyphs


def c_string(name):
    return "nullptr" if name is None else '"%s"' % name


def wrapped(items, indent="    ", width=118):
    lines, line = [], indent
    for item in items:
        if len(line) + len(item) + 2 > width and line.strip():
            lines.append(line.rstrip())
            line = indent
        line += item + ", "
    if line.strip():
        lines.append(line.rstrip())
    return "\n".join(lines)


def build():
    version, widths, encodings, glyphs, mac_glyphs = ask_ghostscript()
    notes = []

    # The list a TrueType font's post table counts in has 258 names, starts
    # with the glyph for what is missing, and has the letters where ASCII
    # has them, 29 further on.
    if len(mac_glyphs) != 258 or mac_glyphs[0] != ".notdef" or len(set(mac_glyphs)) != 258:
        raise SystemExit("the Macintosh glyph names are not 258 different names starting with .notdef")
    for code in list(range(ord("A"), ord("Z") + 1)) + list(range(ord("a"), ord("z") + 1)):
        if mac_glyphs[code - 29] != chr(code):
            raise SystemExit("the Macintosh glyph names have %s where %s should be" % (mac_glyphs[code - 29], chr(code)))

    # The fonts must be what the tables say they are.
    names = sorted(widths[LATIN[0]])
    for font in LATIN + COURIER:
        if sorted(widths[font]) != names:
            raise SystemExit(font + " does not have the glyphs of " + LATIN[0])
    for font in COURIER:
        if set(widths[font].values()) != {600}:
            raise SystemExit(font + " is not 600 wide throughout")

    # The glyphs of the Adobe fonts are those the encodings name. On those, a
    # slanted Helvetica is as wide as the upright one, as in Adobe's metrics;
    # the fonts differ only in glyphs URW added (Greek, Cyrillic).
    adobe = set()
    for name in ENCODINGS:
        if name != "MacExpertEncoding":
            adobe.update(n for n in encodings[name] if n)
    for upright, slanted in (("Helvetica", "Helvetica-Oblique"), ("Helvetica-Bold", "Helvetica-BoldOblique")):
        different = [n for n in sorted(adobe) if widths[upright].get(n) != widths[slanted].get(n)]
        if different:
            raise SystemExit("%s and %s differ in %s" % (upright, slanted, different))
    missing = sorted(n for n in adobe if n not in widths["Helvetica"])
    if missing:
        notes.append("Named by an encoding but not in the fonts: " + " ".join(missing))

    # PDF's MacRomanEncoding leaves out the codes of Mac OS Roman that the
    # Adobe fonts have no glyph for. TrueType fonts do have them, so they are
    # filled in from Python's table of Mac OS Roman, by the glyph list.
    by_unicode = {}
    for name in sorted(glyphs, key=lambda n: (n not in widths["Helvetica"], len(n), n)):
        by_unicode.setdefault(glyphs[name], name)
    mac = list(encodings["MacRomanEncoding"])
    added = []
    for code in range(128, 256):
        character = ord(bytes([code]).decode("mac_roman"))
        if mac[code] is None and character in by_unicode and not 0xE000 <= character <= 0xF8FF:
            mac[code] = by_unicode[character]
            added.append("%d %s" % (code, mac[code]))
    encodings["MacRomanEncoding"] = mac
    notes.append("MacRomanEncoding, added from Mac OS Roman: " + ", ".join(added))

    # Where Ghostscript's encodings and Python's code pages disagree. These
    # are the places PDF defines differently, listed to be looked at.
    for name, codec in (("WinAnsiEncoding", "cp1252"), ("MacRomanEncoding", "mac_roman")):
        differences = []
        for code in range(32, 256):
            try:
                character = ord(bytes([code]).decode(codec))
            except UnicodeDecodeError:
                character = None
            glyph = encodings[name][code]
            ours = glyphs.get(glyph) if glyph else None
            if ours != character and not (character is not None and character < 32) and code != 127:
                differences.append("%d %s (U+%04X) where the code page has %s" % (
                    code, glyph, ours or 0, "nothing" if character is None else "U+%04X" % character))
        notes.append("%s differs from Python's %s at: %s" % (name, codec, "; ".join(differences) or "nothing"))

    head = ("// Made by scripts/make_font_tables.py from Ghostscript %s. Do not edit: run the script again.\n" % version)

    metrics = [head.rstrip(),
               "// Advance widths in thousandths of an em, from the URW fonts Ghostscript uses for the",
               "// 14 standard PDF fonts. They were drawn to the metrics of the Adobe originals.",
               "",
               "static const char* const kLatinGlyphs[] = {", wrapped(['"%s"' % n for n in names]), "};",
               "",
               "// One row for each of: " + ", ".join(LATIN) + ".",
               "static const uint16_t kLatinWidths[%d][%d] = {" % (len(LATIN), len(names))]
    for font in LATIN:
        metrics += ["    {  // " + font, wrapped([str(widths[font][n]) for n in names], "        "), "    },"]
    metrics += ["};",
                "// The width of the glyph each font shows for a code it has nothing for.",
                "static const uint16_t kLatinMissing[%d] = {%s};" % (
                    len(LATIN), ", ".join(str(widths[font][".notdef"]) for font in LATIN))]
    for font, label in (("Symbol", "Symbol"), ("ZapfDingbats", "Dingbat")):
        own = sorted(widths[font])
        metrics += ["",
                    "static const char* const k%sGlyphs[] = {" % label, wrapped(['"%s"' % n for n in own]), "};",
                    "static const uint16_t k%sWidths[] = {" % label, wrapped([str(widths[font][n]) for n in own]), "};",
                    "static const uint16_t k%sMissing = %d;" % (label, widths[font][".notdef"])]

    # Names that stand for a character. Those in the private use area say
    # nothing a reader of the text could use.
    listed = sorted(n for n in glyphs if not 0xE000 <= glyphs[n] <= 0xF8FF)
    glyphlist = [head.rstrip(),
                 "// The character each glyph name stands for (the Adobe Glyph List as Ghostscript has it),",
                 "// in the order of the names.",
                 "",
                 "static const struct { const char* name; uint32_t unicode; } kGlyphList[] = {",
                 wrapped(['{"%s", 0x%04X}' % (n, glyphs[n]) for n in listed]), "};"]

    encoding = [head.rstrip(),
                "// The glyph name of each of the 256 codes; null where the encoding has none."]
    for note in notes:
        text = "// " + note
        while len(text) > 118:
            cut = text.rfind(" ", 0, 118)
            encoding.append(text[:cut])
            text = "//   " + text[cut + 1:]
        encoding.append(text)
    for name in ENCODINGS + ["Symbol", "ZapfDingbats"]:
        label = name.replace("Encoding", "")
        encoding += ["", "static const char* const k%sEncoding[256] = {" % label,
                     wrapped([c_string(n) for n in encodings[name]]), "};"]

    # Ghostscript spells some of these as the Adobe Glyph List does, where
    # Apple's list has another name for the same character; the ones the
    # glyph list does not know are listed, since only those can differ in
    # what they stand for.
    unknown = [n for n in mac_glyphs if n not in glyphs]
    macglyphs = [head.rstrip(),
                 "// The names of the 258 glyphs of the first Macintosh fonts, in their order: a TrueType font's",
                 "// post table names its glyphs by their place in this list. As Ghostscript spells them; all",
                 "// but these are names of the glyph list: " + " ".join(unknown) + ".",
                 "",
                 "static const char* const kMacGlyphNames[%d] = {" % len(mac_glyphs),
                 wrapped(['"%s"' % n for n in mac_glyphs]), "};"]

    return {"src/font/macglyphs_data.inc": "\n".join(macglyphs) + "\n",
            "src/font/metrics_data.inc": "\n".join(metrics) + "\n",
            "src/font/glyphlist_data.inc": "\n".join(glyphlist) + "\n",
            "src/pdf/encoding_data.inc": "\n".join(encoding) + "\n"}


def main():
    files = build()
    if "--check" in sys.argv:
        wrong = [path for path, text in files.items() if not os.path.exists(path) or open(path).read() != text]
        for path in wrong:
            print("%s is not what Ghostscript gives" % path)
        sys.exit(1 if wrong else 0)
    for path, text in files.items():
        with open(path, "w") as f:
            f.write(text)


if __name__ == "__main__":
    main()
