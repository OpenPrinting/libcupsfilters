#!/usr/bin/env python3
#
# Copyright © 2026 by OpenPrinting.
#
# Licensed under Apache License v2.0.  See the file "LICENSE" for more
# information.
#
# Generate the PNG files for test-image-png-alpha.sh and
# test-image-png-gray-transparency.sh.  See "TEST IMAGES" in README.md.
#
# Every pixel is written here from numbers, nothing is taken from another
# image.  Needs only the Python standard library:
#
#   python3 cupsfilters/test_files/gen-png-transparency.py \
#           cupsfilters/test_files
#

import os
import struct
import sys
import zlib


def chunk(kind, data):
    return (struct.pack(">I", len(data)) + kind + data +
            struct.pack(">I", zlib.crc32(kind + data)))


def write_png(path, width, height, depth, color_type, rows, trns=None):
    # Every row starts with filter type 0 (none).
    raw = b"".join(b"\0" + row for row in rows)
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, depth,
                                      color_type, 0, 0, 0))
    if trns is not None:
        png += chunk(b"tRNS", trns)
    png += chunk(b"IDAT", zlib.compress(raw, 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: gen-png-transparency.py <output directory>")
    out = sys.argv[1]

    # 2x1 RGBA, 8 bits: a black pixel at alpha 128, then a fully
    # transparent pixel.
    row = bytes([0, 0, 0, 128, 0, 0, 0, 0])
    write_png(os.path.join(out, "png-rgba-semitransparent.png"),
              2, 1, 8, 6, [row])

    # The same in 16 bits: alpha 32768 is 50%.
    row = struct.pack(">8H", 0, 0, 0, 32768, 0, 0, 0, 0)
    write_png(os.path.join(out, "png-rgba16-semitransparent.png"),
              2, 1, 16, 6, [row])

    # 8x2 gray+alpha, 8 bits: three opaque black pixels, a black pixel
    # at alpha 128, then four fully transparent pixels.
    row = bytes([0, 255] * 3 + [0, 128] + [0, 0] * 4)
    write_png(os.path.join(out, "png-gray-alpha-transparent.png"),
              8, 2, 8, 4, [row, row])

    # 8x2 gray, 8 bits: four opaque pixels of 128, then four pixels of 0,
    # which the tRNS chunk makes fully transparent.
    row = bytes([128] * 4 + [0] * 4)
    write_png(os.path.join(out, "png-gray-trns-transparent.png"),
              8, 2, 8, 0, [row, row], trns=struct.pack(">H", 0))

    # 8x2 gray+alpha, 16 bits: four opaque black pixels, then four fully
    # transparent pixels.
    row = struct.pack(">16H", *([0, 65535] * 4 + [0, 0] * 4))
    write_png(os.path.join(out, "png-gray16-alpha-transparent.png"),
              8, 2, 16, 4, [row, row])


if __name__ == "__main__":
    main()
