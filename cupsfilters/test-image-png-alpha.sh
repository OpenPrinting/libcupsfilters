#!/usr/bin/env bash
#
# Regression test: partly transparent pixels of 8-bit and 16-bit RGBA PNGs
# must be composited onto white.  _cfImageReadPNG() used to pass 65535 to
# png_set_background(), so on 8-bit images they came out as if drawn on
# black, and transparent pixels of 16-bit images came out 254.
#
# Runs from the top-level build directory; the fixtures are read from $srcdir.
#
set -euo pipefail

TESTIMAGE="./testimage"
if [[ ! -x "${TESTIMAGE}" ]]; then
  echo "testimage program not found at ${TESTIMAGE}" >&2
  exit 99
fi

OUT="$(mktemp --suffix=.pgm)"
trap 'rm -f "${OUT}"' EXIT

# 2x1 images, 8-bit and 16-bit: a black pixel at 50% alpha, then a fully
# transparent one.  On white they must come out mid gray (about 127) and
# white.
for fixture in png-rgba-semitransparent.png png-rgba16-semitransparent.png; do
  "${TESTIMAGE}" "${srcdir:-.}/cupsfilters/test_files/${fixture}" "${OUT}" \
    >/dev/null
  # Binary PGM, one byte per pixel at the end of the file.
  read -r p0 p1 < <(tail -c 2 "${OUT}" | od -An -tu1)
  if (( p0 < 120 || p0 > 135 || p1 != 255 )); then
    echo "FAIL: ${fixture}: pixels ${p0} ${p1}, expected about 127 and 255" >&2
    exit 1
  fi
done

echo "PASS: partly transparent PNG pixels are composited on white"
