#!/usr/bin/env bash
#
# Regression test: "input-page-ranges" must select pages of the input
# document, like libcupsfilters 2.1.x did, also together with number-up
# and booklet.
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

"${MAKER}" make "${WORKDIR}/in8.pdf" 8

# options|expected pages of each sheet
CASES_LIST=(
  "input-page-ranges=3-4|3 4"
  "input-page-ranges=3-4 number-up=2|3,4"
  "input-page-ranges=2,5-6|2 5 6"
  "input-page-ranges=-2|1 2"
  "input-page-ranges=6-|6 7 8"
  "input-page-ranges=1-4 booklet=yes|4,1 2,3"
)

CASES="${WORKDIR}/cases.txt"
: > "${CASES}"
n=0
for c in "${CASES_LIST[@]}"; do
  IFS='|' read -r options expected <<< "${c}"
  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tinput-page-ranges-user\tinput-page-ranges-%d\t1\tmedia-size=letter output-order=normal %s\tpdftopdf\n' \
    "${WORKDIR}/in8.pdf" "${WORKDIR}/${n}.out.pdf" "${n}" "${options}" >> "${CASES}"
  n=$((n + 1))
done

"${TESTFILTERS}" "${CASES}"

status=0
n=0
for c in "${CASES_LIST[@]}"; do
  IFS='|' read -r options expected <<< "${c}"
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
