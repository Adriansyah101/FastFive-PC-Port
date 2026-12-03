#!/usr/bin/env python3
import io
import struct
import sys

from PIL import Image

SIZES = (16, 24, 32, 48, 64, 128, 256)
PNG_FROM = 256
ICO_TYPE = 1
BMP_HEADER = 40
BMP_PLANES = 1
BMP_BITS = 32
ENTRY_LEN = 16
DIR_LEN = 6
MASK_ROW_ALIGN = 32


def rendition(path, size):
    icns = Image.open(path)
    have = sorted(w for w, h, scale in icns.info["sizes"] if w == h and scale == 1)
    pick = size if size in have else have[-1]
    icns.size = (pick, pick)
    icns.load()
    im = icns.convert("RGBA")
    return im if im.size == (size, size) else im.resize((size, size), Image.LANCZOS)


def bmp_entry(im):
    w, h = im.size
    px = im.tobytes("raw", "BGRA")
    rows = b"".join(px[(h - 1 - y) * w * 4:(h - y) * w * 4] for y in range(h))
    mask_row = ((w + MASK_ROW_ALIGN - 1) // MASK_ROW_ALIGN) * (MASK_ROW_ALIGN // 8)
    head = struct.pack("<IiiHHIIiiII", BMP_HEADER, w, h * 2, BMP_PLANES, BMP_BITS, 0, len(rows) + mask_row * h, 0, 0, 0, 0)
    return head + rows + bytes(mask_row * h)


def png_entry(im):
    b = io.BytesIO()
    im.save(b, "PNG", optimize=True)
    return b.getvalue()


def main():
    blobs = []
    for s in SIZES:
        im = rendition(sys.argv[1], s)
        blobs.append((s, png_entry(im) if s >= PNG_FROM else bmp_entry(im)))
    off = DIR_LEN + ENTRY_LEN * len(blobs)
    head = struct.pack("<HHH", 0, ICO_TYPE, len(blobs))
    dirs = b""
    for s, d in blobs:
        dim = s % 256
        dirs += struct.pack("<BBBBHHII", dim, dim, 0, 0, BMP_PLANES, BMP_BITS, len(d), off)
        off += len(d)
    with open(sys.argv[2], "wb") as f:
        f.write(head + dirs + b"".join(d for _, d in blobs))
    print("%s: %s" % (sys.argv[2], ", ".join("%dx%d %s" % (s, s, "png" if s >= PNG_FROM else "bmp") for s, _ in blobs)))


if __name__ == "__main__":
    main()
