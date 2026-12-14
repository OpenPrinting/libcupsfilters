#!/usr/bin/env bash
#
# Regression test: transparent and half-transparent pixels of grayscale
# PNG images must be composited onto white, like those of color images.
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

# All fixtures are 8x2 grayscale images. In each row the first 4 pixels
# are opaque or half transparent, the last 4 are fully transparent:
#   png-gray-alpha-transparent.png:   8-bit gray+alpha, black, the 4th
#                                     pixel has alpha 128
#   png-gray-trns-transparent.png:    8-bit gray, opaque pixels 128,
#                                     tRNS = 0
#   png-gray16-alpha-transparent.png: 16-bit gray+alpha, black
check() {
  local fixture="${srcdir:-.}/cupsfilters/test_files/$1" expected="$2" pixels

  if [[ ! -f "${fixture}" ]]; then
    echo "test file not found: ${fixture}" >&2
    exit 99
  fi

  if ! "${TESTIMAGE}" "${fixture}" "${OUT}" >/dev/null 2>&1; then
    echo "FAIL: cfImageOpen() could not read ${fixture}" >&2
    exit 1
  fi

  # testimage writes a binary PGM: "P5\n8\n2\n255\n" and 16 pixel bytes.
  pixels="$(tail -c 16 "${OUT}" | od -An -tu1 | tr -s ' \n' ' ' |
            sed 's/^ //;s/ $//')"
  if [[ "${pixels}" != "${expected}" ]]; then
    echo "FAIL: $1: expected pixels '${expected}', got '${pixels}'" >&2
    exit 1
  fi
}

row="0 0 0 127 255 255 255 255"
check png-gray-alpha-transparent.png "${row} ${row}"
row="128 128 128 128 255 255 255 255"
check png-gray-trns-transparent.png "${row} ${row}"
row="0 0 0 0 255 255 255 255"
check png-gray16-alpha-transparent.png "${row} ${row}"

echo "PASS: transparent grayscale PNG pixels are composited onto white"
