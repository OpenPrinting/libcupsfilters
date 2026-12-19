#!/usr/bin/env bash
#
# Regression test: partly transparent pixels of an 8-bit RGBA PNG must be
# composited onto white.  _cfImageReadPNG() used to pass a 16-bit white
# (65535) to png_set_background() for every image, so on 8-bit images they
# came out as if drawn on black.
#
# Runs from the top-level build directory; the fixture is read from $srcdir.
#
set -euo pipefail

TESTIMAGE="./testimage"
if [[ ! -x "${TESTIMAGE}" ]]; then
  echo "testimage program not found at ${TESTIMAGE}" >&2
  exit 99
fi

OUT="$(mktemp --suffix=.pgm)"
trap 'rm -f "${OUT}"' EXIT

# 2x1 image: a black pixel at 50% alpha, then a fully transparent one.
# On white they must come out mid gray (about 127) and white.
"${TESTIMAGE}" "${srcdir:-.}/cupsfilters/test_files/png-rgba-semitransparent.png" "${OUT}" >/dev/null
# Binary PGM, one byte per pixel at the end of the file.
read -r p0 p1 < <(tail -c 2 "${OUT}" | od -An -tu1)
if (( p0 < 120 || p0 > 135 || p1 != 255 )); then
  echo "FAIL: pixels ${p0} ${p1}, expected about 127 and 255" >&2
  exit 1
fi

echo "PASS: partly transparent 8-bit PNG pixels are composited on white"
