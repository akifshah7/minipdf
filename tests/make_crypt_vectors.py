#!/usr/bin/env python3
"""Writes tests/crypt_vectors.h: PDF files that Ghostscript wrote and locked, so
that reading encrypted files is not only checked against minipdf's own writer.

  python3 tests/make_crypt_vectors.py        (from the top of the repository)

Ghostscript writes two pages of text from a few lines of PostScript, once as
it is and then locked with RC4 in each form of the standard security handler
that minipdf reads, with an empty user password, and once with a user
password. The whole files are kept, in hexadecimal.
Temporary files go to scratch/ and are removed again.
"""
import os
import subprocess

TITLE = "A locked page, written by Ghostscript"
FIRST = ["The first page of a locked file.", "Every string and stream in it is encrypted."]
SECOND = ["The second page."]

PAGE = """[ /Title (%s) /Author (minipdf tests) /DOCINFO pdfmark
/Helvetica findfont 14 scalefont setfont
72 700 moveto (%s) show
72 680 moveto (%s) show
showpage
/Helvetica findfont 14 scalefont setfont
72 700 moveto (%s) show
showpage
""" % (TITLE, FIRST[0], FIRST[1], SECOND[0])


def hex_lines(data, indent="    "):
    text = data.hex()
    return "\n".join(indent + '"' + text[i:i + 100] + '"' for i in range(0, len(text), 100))


def ghostscript_pdf(options):
    os.makedirs("scratch", exist_ok=True)
    source, pdf = "scratch/vector.ps", "scratch/vector.pdf"
    try:
        with open(source, "w") as f:
            f.write(PAGE)
        subprocess.check_call(["gs", "-q", "-dNOPAUSE", "-dBATCH", "-sDEVICE=pdfwrite", "-dCompatibilityLevel=1.4"] +
                              options + ["-sOutputFile=" + pdf, source])
        with open(pdf, "rb") as f:
            return f.read()
    finally:
        for path in (source, pdf):
            if os.path.exists(path):
                os.remove(path)


def locked(revision, bits, user=""):
    data = ghostscript_pdf(["-sOwnerPassword=owner", "-sUserPassword=" + user, "-dEncryptionR=%d" % revision,
                            "-dKeyLength=%d" % bits, "-dPermissions=-4"])
    assert b"/Encrypt" in data and ("/R %d" % revision).encode() in data
    return data


def main():
    gs_version = subprocess.check_output(["gs", "--version"]).decode().strip()
    plain = ghostscript_pdf([])
    assert b"/Encrypt" not in plain
    out = []
    out.append("// PDF files that Ghostscript wrote and locked, so that reading encrypted files is")
    out.append("// checked against more than minipdf's own writer. Made by tests/make_crypt_vectors.py")
    out.append("// with Ghostscript %s. Each is two pages of text; all in hexadecimal." % gs_version)
    out.append("")
    out.append('static const char* const kLockedTitle = "%s";' % TITLE)
    out.append('static const char* const kLockedFirstPage = "%s\\n%s\\n";' % (FIRST[0], FIRST[1]))
    out.append('static const char* const kLockedSecondPage = "%s\\n";' % SECOND[0])
    out.append("")
    out.append("// The file as Ghostscript writes it without a lock.")
    out.append("static const char* const kGhostscriptPlainPdf =")
    out.append(hex_lines(plain) + ";")
    out.append("")
    out.append("// Locked with RC4 and an empty user password (the owner password is \"owner\").")
    out.append("struct LockedPdf {")
    out.append("    const char* name;")
    out.append("    int revision;   // /R of the standard security handler")
    out.append("    int keyBits;")
    out.append("    const char* pdf;")
    out.append("};")
    out.append("static const LockedPdf kGhostscriptLockedPdfs[] = {")
    for revision, bits in ((2, 40), (3, 40), (3, 128)):
        out.append('    {"revision %d, %d bits", %d, %d,\n%s},' % (revision, bits, revision, bits,
                                                                hex_lines(locked(revision, bits), "     ")))
    out.append("};")
    out.append("")
    out.append("// Revision 3 with 128 bits and the user password \"reader\": it does not open without it.")
    out.append("static const char* const kGhostscriptPasswordPdf =")
    out.append(hex_lines(locked(3, 128, "reader")) + ";")
    with open("tests/crypt_vectors.h", "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
