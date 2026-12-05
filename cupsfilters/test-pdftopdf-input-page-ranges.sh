#!/usr/bin/env bash
#
# Regression test: "input-page-ranges" must select pages of the input
# document before number-up, booklet, ..., and "page-ranges" and
# "page-set" the output pages after them, like libcupsfilters 2.1.x did.
#
# The expected values below are the output of libcupsfilters 2.1.1.
# output-order=normal keeps the test printer from reversing the sheets.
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

# The maker of the single-document-new-sheet test writes a numbered
# document, and the checker of the booklet-order test prints the input
# pages of every output sheet, reuse both...
MAKER_SRC="cupsfilters/test-pdftopdf-single-document-new-sheet.c"
CHECKER_SRC="cupsfilters/test-pdftopdf-booklet-order.c"
for src in "${MAKER_SRC}" "${CHECKER_SRC}"; do
  if [[ ! -f "${src}" ]]; then
    echo "test file not found: ${src}" >&2
    exit 99
  fi
done

PKG_CFLAGS="$(pkg-config --cflags pdfio 2>/dev/null || true)"
PKG_LIBS="$(pkg-config --libs pdfio 2>/dev/null || true)"
if [[ -z "${PKG_LIBS}" ]]; then
  echo "pkg-config cannot find pdfio; skipping." >&2
  exit 77
fi

WORKDIR="$(mktemp -d ./input-page-ranges.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

MAKER="${WORKDIR}/make"
CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${MAKER_SRC}" ${PKG_LIBS} -lm -o "${MAKER}"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

for pages in 5 8 24 1112; do
  "${MAKER}" make "${WORKDIR}/in${pages}.pdf" "${pages}"
done

# 112 ranges "1-2,11-12,...,1111-1112", 2.1.1 had no limit on their number
MANY=""
MANY_PAGES=""
for ((first = 1; first < 1112; first += 10)); do
  MANY+="${MANY:+,}${first}-$((first + 1))"
  MANY_PAGES+="${MANY_PAGES:+ }${first} $((first + 1))"
done

# input pages|options|expected input pages of each output page, a blank
# page shows as nothing (the trailing space of the "page-set=even" case)
CASES_LIST=(
  "8|input-page-ranges=3-4|3 4"
  "8|input-page-ranges=3-4 number-up=2|3,4"
  "8|input-page-ranges=2,5-6|2 5 6"
  "8|input-page-ranges=-2|1 2"
  "8|input-page-ranges=6-|6 7 8"
  "8|input-page-ranges=1-4 booklet=yes|4,1 2,3"
  "8|number-up=2 page-ranges=2|3,4"
  "8|number-up=4 page-ranges=2|5,6,7,8"
  "8|booklet=yes page-ranges=1|8,1"
  "8|number-up=2 page-set=odd|1,2 5,6"
  "8|number-up=2 page-set=even|3,4 7,8"
  "8|page-ranges=2-7 page-set=even|3 5 7"
  "8|input-page-ranges=3-4 page-ranges=1|3"
  "5|page-set=even|2 4 "
  "24|input-page-ranges=3-6,10-11,23-24 number-up=2 page-ranges=2-3|5,6 10,11"
  "24|page-ranges=2-3 number-up=2 input-page-ranges=3-6,10-11,23-24|5,6 10,11"
  "1112|input-page-ranges=${MANY}|${MANY_PAGES}"
  "1112|page-ranges=${MANY}|${MANY_PAGES}"
)

CASES="${WORKDIR}/cases.txt"
: > "${CASES}"
n=0
for c in "${CASES_LIST[@]}"; do
  IFS='|' read -r pages options expected <<< "${c}"
  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tinput-page-ranges-user\tinput-page-ranges-%d\t1\tmedia-size=letter output-order=normal %s\tpdftopdf\n' \
    "${WORKDIR}/in${pages}.pdf" "${WORKDIR}/${n}.out.pdf" "${n}" "${options}" >> "${CASES}"
  n=$((n + 1))
done

"${TESTFILTERS}" "${CASES}"

status=0
n=0
for c in "${CASES_LIST[@]}"; do
  IFS='|' read -r pages options expected <<< "${c}"
  output="${WORKDIR}/${n}.out.pdf"
  if [[ ! -s "${output}" ]]; then
    echo "${options}: pdftopdf produced no output" >&2
    status=1
  else
    got="$("${CHECKER}" order "${output}")"
    if [[ "${got}" != "${expected}" ]]; then
      echo "${options}: got '${got}', expected '${expected}'" >&2
      status=1
    fi
  fi
  n=$((n + 1))
done

exit "${status}"
