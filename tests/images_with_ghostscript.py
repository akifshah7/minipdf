#!/usr/bin/env python3
"""Checks the drawing of images against Ghostscript's.

  python3 tests/images_with_ghostscript.py build/minipdf build/mkpdf

Both programs draw the page of `mkpdf images`, at 100 and at 172 dots per
inch (the page is a whole number of pixels high at those sizes), and the
pictures are compared image by image. Where the images are and how many
pixels each has comes from `minipdf -e dump`, which lists the box of every
image. Each is compared in a rectangle a pixel wider than its box, so that
its edges are in it, in one of two ways:

- An image that has no more pixels than it is shown with is drawn by both
  from the pixel of the image under the middle of each pixel of the
  picture, with nothing smoothed. The two pictures are then the same but
  for the pixels whose middle lies on the line between two pixels of the
  image to within rounding, and for a level of 255 here and there in how
  the colours are rounded. So: how many pixels differ by more than a tenth
  of full in any colour, as a share of all, and the mean of what they
  differ by. A picture that is upside down, mirrored, a pixel out of place
  or wrong in its colours is far outside both.
- An image that has more pixels than it is shown with: minipdf gives each
  pixel of the picture the mean of the pixels of the image it covers.
  Ghostscript takes the one under its middle, which is another picture
  (the fine lines of the sample come out as they fall). So Ghostscript
  draws these at four times the size and scales that down
  (-dDownScaleFactor), which is the mean again, and the two are held to
  the mean difference and to the mean colour of the whole image.

Left out are the images with text across them or clipped by text, since
Ghostscript draws its letters in another font. Ghostscript is told to turn
CMYK into RGB by the plain formula (-dUseFastColor), not through a colour
profile, as in the other comparisons; the page has none.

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

# For images drawn pixel by pixel: the share of pixels that may differ by
# more than 25 of 255 in a colour, and the mean difference there may be.
SHARE, MEAN = 0.01, 1.6
# For images shown smaller: the mean difference, and that of the colour of
# the whole image.
SMALLER_MEAN, SMALLER_COLOUR = 4.5, 1.0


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


def read_dump(dump):
    """The height of the page, the images (box in points, pixels across and down) and roughly the boxes of the
    text runs."""
    images, runs, part = [], [], None
    height = float(re.search(r"^  shown at   [\d.]+ x ([\d.]+) pt", dump, re.M)[1])
    for line in dump.split("\n"):
        if line.startswith("  runs "):
            part = "runs"
        elif line.startswith("  images ") and " x0 " in line:
            part = "images"
        elif line.startswith("  shapes ") and " x0 " in line:
            part = "shapes"
        elif part == "runs":
            run = re.match(r'\s+(-?[\d.]+)\s+(-?[\d.]+)\s+([\d.]+)\s+[\d.]+\s+/\S+\s+#\w+\s+"(.*)"', line)
            if run:
                x, y, size = float(run[1]), float(run[2]), float(run[3])
                runs.append((x, y - 0.25 * size, x + 0.6 * size * len(run[4]), y + 0.8 * size))
        elif part == "images":
            image = re.match(r"\s+(-?[\d.]+)\s+(-?[\d.]+)\s+(-?[\d.]+)\s+(-?[\d.]+)\s+(\d+) x (\d+) pixels, (.*)", line)
            if image:
                images.append(([float(image[i]) for i in range(1, 5)], int(image[5]), int(image[6]), image[7]))
    return height, images, runs


def touch(a, b):
    return a[0] <= b[2] and b[0] <= a[2] and a[1] <= b[3] and b[1] <= a[3]


def compare(minipdf, mkpdf, folder):
    page = os.path.join(folder, "images.pdf")
    subprocess.check_call([mkpdf, "images", page], stdout=subprocess.DEVNULL)
    dump = subprocess.run([minipdf, "--no-window", page, "-e", "dump"], stdout=subprocess.PIPE, check=True).stdout.decode()
    if "not drawn  nothing: everything on the page was drawn" not in dump:
        print("minipdf leaves something of the page out:\n" + dump)
        return False
    height, images, runs = read_dump(dump)
    kept = [image for image in images if not any(touch(image[0], run) for run in runs)]
    print("mkpdf images: %d images, of which %d have text across them or are clipped by text and are left out"
          % (len(images), len(images) - len(kept)))
    ok = len(kept) >= 15

    for dpi in (100, 172):
        scale = dpi / 72.0
        ours_file = os.path.join(folder, "ours-%d.ppm" % dpi)
        subprocess.check_call([minipdf, "--no-window", page, "-e", "save %s %d" % (ours_file, dpi)], stdout=subprocess.DEVNULL)
        w, h, ours = picture(ours_file)
        theirs = {}
        for name, device, extra in (("as it is", "ppmraw", ["-r%d" % dpi]),
                                    ("its mean", "png16m", ["-r%d" % (4 * dpi), "-dDownScaleFactor=4"])):
            theirs_file = os.path.join(folder, "theirs-%d.%s" % (dpi, "ppm" if device == "ppmraw" else "png"))
            done = subprocess.run(["gs", "-q", "-dNOPAUSE", "-dBATCH", "-dSAFER", "-sDEVICE=" + device, "-dUseFastColor=true",
                                   "-sOutputFile=" + theirs_file] + extra + ["-f", page],
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(os.environ, TMPDIR=folder))
            if done.returncode != 0 or done.stdout.strip():
                print("Ghostscript could not draw the page, or complained about it:\n" + done.stdout.decode())
                return False
            theirs[name] = (picture if device == "ppmraw" else png)(theirs_file)
            if theirs[name][:2] != (w, h):
                print("the pictures differ in size at %d dots per inch: %d x %d and %d x %d" % ((dpi, w, h) + theirs[name][:2]))
                return False

        counts = {"as it is": 0, "its mean": 0}
        for box, across, down, what in kept:
            # More pixels than it is shown with, either way?
            smaller = across > (box[2] - box[0]) * scale * 1.05 or down > (box[3] - box[1]) * scale * 1.05
            name = "its mean" if smaller else "as it is"
            them = theirs[name][2]
            x0, x1 = max(0, int(box[0] * scale) - 1), min(w, int(box[2] * scale) + 2)
            y0, y1 = max(0, int((height - box[3]) * scale) - 1), min(h, int((height - box[1]) * scale) + 2)
            total, far, pixels, colour = 0, 0, 0, [0, 0, 0]
            for y in range(y0, y1):
                a, b = ours[(y * w + x0) * 3:(y * w + x1) * 3], them[(y * w + x0) * 3:(y * w + x1) * 3]
                for i in range(0, len(a), 3):
                    d = max(abs(a[i] - b[i]), abs(a[i + 1] - b[i + 1]), abs(a[i + 2] - b[i + 2]))
                    total += d
                    far += d > 25
                    pixels += 1
                    for c in range(3):
                        colour[c] += a[i + c] - b[i + c]
            mean, share = total / pixels, far / pixels
            tint = max(abs(c) / pixels for c in colour)
            good = (mean <= SMALLER_MEAN and tint <= SMALLER_COLOUR) if smaller else (mean <= MEAN and share <= SHARE)
            counts[name] += 1
            if not good:
                ok = False
                print("  at %d dots per inch the image at %.0f %.0f (%d x %d pixels, %s), compared with Ghostscript's %s: "
                      "the pixels differ by %.2f on average, %.2f%% of them by more than a tenth, and the colour of the whole by %.2f"
                      % (dpi, box[0], box[1], across, down, what, name, mean, 100 * share, tint))
        print("  %d images drawn pixel by pixel and %d shown smaller at %d dots per inch" % (counts["as it is"], counts["its mean"], dpi))
    return ok


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    minipdf, mkpdf = sys.argv[1], sys.argv[2]
    folder = os.path.join(os.path.dirname(os.path.abspath(minipdf)), "images-with-ghostscript")
    shutil.rmtree(folder, ignore_errors=True)
    os.mkdir(folder)
    try:
        ok = compare(minipdf, mkpdf, folder)
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    print("images are drawn as Ghostscript draws them" if ok else "FAILED")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
