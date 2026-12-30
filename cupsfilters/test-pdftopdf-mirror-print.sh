#!/usr/bin/env bash
#
# Regression test: "mirror-print" must mirror the page like "mirror".
#
# 2.1.x accepted both names, the PDFio pdftopdf only read "mirror".
#
# And with number-up the whole sheet must be mirrored: each page moves to
# the mirrored cell, together with the clip of its cell.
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

# The checker of the landscape-centered test follows the "cm" operators
# and the clip rectangles, reuse it...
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

WORKDIR="$(mktemp -d ./mirror-print.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

"${CHECKER}" make "${WORKDIR}/input.pdf" 612 792

# Option, and where the right side of the content must point to
CASES_LIST="none:right mirror=true:left mirror-print=true:left"

CASES="${WORKDIR}/cases.txt"
: > "${CASES}"
i=0
for c in ${CASES_LIST}; do
  i=$((i + 1))
  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tmirror-print-user\tmirror-print-%s\t1\tPageSize=Letter %s\tpdftopdf\n' \
    "${WORKDIR}/input.pdf" "${WORKDIR}/${i}.out.pdf" "${i}" "${c%:*}" >> "${CASES}"
done

"${TESTFILTERS}" "${CASES}"

i=0
for c in ${CASES_LIST}; do
  i=$((i + 1))
  opt="${c%:*}"
  want="${c#*:}"
  if [[ ! -s "${WORKDIR}/${i}.out.pdf" ]]; then
    echo "${opt}: pdftopdf produced no output" >&2
    exit 1
  fi
  got="$("${CHECKER}" up "${WORKDIR}/${i}.out.pdf")"
  echo "${opt}: top and right side of the content point to ${got}, want right side ${want}"
  awk -v g="${got}" -v w="${want}" 'BEGIN {
    split(g, a, " ");
    if ((w == "right" && a[3] <= 0) || (w == "left" && a[3] >= 0)) {
      print "page is not mirrored the right way" > "/dev/stderr"; exit 1
    }
  }'
done

# With number-up each page is clipped to its cell: the first page must
# move from the left to the right half of the sheet, and the clip of its
# cell with it...
printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tmirror-print-user\tmirror-print-4up\t1\tPageSize=Letter number-up=4 mirror=true\tpdftopdf\n' \
  "${WORKDIR}/input.pdf" "${WORKDIR}/4up.out.pdf" > "${CASES}"
"${TESTFILTERS}" "${CASES}"
box="$("${CHECKER}" box "${WORKDIR}/4up.out.pdf" 612 792)"
got="$("${CHECKER}" visible "${WORKDIR}/4up.out.pdf" 612 792)"
echo "number-up=4 mirror=true: page placed on ${box}, visible part ${got}"
awk -v b="${box}" -v g="${got}" 'BEGIN {
  if (split(b, p, " ") != 4 || split(g, v, " ") != 4)
    exit 1;
  for (i = 1; i <= 4; i ++)
    if (v[i] - p[i] > 0.01 || p[i] - v[i] > 0.01)
      exit 1;
}' || { echo "page is cut off by the clip of its cell" >&2; exit 1; }
awk -v b="${box}" 'BEGIN { split(b, p, " "); exit !(p[1] > 305.99) }' ||
  { echo "page is not in the mirrored cell" >&2; exit 1; }
