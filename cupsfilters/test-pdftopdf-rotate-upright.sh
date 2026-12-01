#!/usr/bin/env bash
#
# Regression test: a page with /Rotate 90 must come out upright.
#
# /Rotate turns the page clockwise, but pdftopdf turned it counter-clockwise,
# so the page got printed upside down when it was turned onto the paper.
#
# A portrait US Letter page with /Rotate 90 shows its content turned right
# (its top points to the right).  On portrait Letter paper pdftopdf turns
# it back to upright for 1 and 4 pages per sheet, and keeps it as it is for
# 2 pages per sheet (landscape cells).
#
# Like testfilters.sh, this runs from the top-level build directory.
#

set -euo pipefail

CC="${CC:-cc}"
TESTFILTERS="./testfilters"
if [[ ! -x "${TESTFILTERS}" ]]; then
  echo "testfilters harness not found at ${TESTFILTERS}" >&2
  exit 99
fi

# The checker of the landscape-centered test follows the "cm" operators,
# reuse it...
CHECKER_SRC="cupsfilters/test-pdftopdf-landscape-centered.c"
if [[ ! -f "${CHECKER_SRC}" ]]; then
  echo "test file not found: ${CHECKER_SRC}" >&2
  exit 99
fi

PKG_CFLAGS="$(pkg-config --cflags pdfio 2>/dev/null || true)"
PKG_LIBS="$(pkg-config --libs pdfio 2>/dev/null || true)"
if [[ -z "${PKG_LIBS}" ]]; then
  echo "pkg-config cannot find pdfio; skipping." >&2
  exit 77
fi

WORKDIR="$(mktemp -d ./rotate-upright.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

"${CHECKER}" make "${WORKDIR}/rotate.pdf" 612 792 90

CASES="${WORKDIR}/cases.txt"
: > "${CASES}"
for n in 1 2 4; do
  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\trotate-upright-user\tn%s\t1\tPageSize=Letter number-up=%s\tpdftopdf\n' \
    "${WORKDIR}/rotate.pdf" "${WORKDIR}/n${n}.out.pdf" "${n}" "${n}" >> "${CASES}"
done

"${TESTFILTERS}" "${CASES}"

# Where the top of the content must point to: up, or to the right
for want in "1 up" "2 right" "4 up"; do
  n="${want% *}"
  dir="${want#* }"
  if [[ ! -s "${WORKDIR}/n${n}.out.pdf" ]]; then
    echo "number-up=${n}: pdftopdf produced no output" >&2
    exit 1
  fi
  got="$("${CHECKER}" up "${WORKDIR}/n${n}.out.pdf")"
  echo "number-up=${n}: top of the content points to ${got}, want ${dir}"
  awk -v g="${got}" -v d="${dir}" 'BEGIN {
    split(g, a, " ");
    if ((d == "up" && a[2] <= 0) || (d == "right" && a[1] <= 0)) {
      print "page with /Rotate 90 is not turned the right way" > "/dev/stderr"; exit 1
    }
  }'
done
