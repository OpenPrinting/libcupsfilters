#!/usr/bin/env bash
#
# Regression test: booklet=shuffle-only, booklet=on and booklet-signature
# must give the same page order as libcupsfilters 2.1.x.
#
# The expected orders below are the output of libcupsfilters 2.1.1.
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

WORKDIR="$(mktemp -d ./booklet-order.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

MAKER="${WORKDIR}/make"
CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${MAKER_SRC}" ${PKG_LIBS} -lm -o "${MAKER}"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

"${MAKER}" make "${WORKDIR}/in8.pdf" 8
"${MAKER}" make "${WORKDIR}/in12.pdf" 12

# input|options|expected order
CASES_LIST=(
  "in8|booklet=shuffle-only|8 1 2 7 6 3 4 5"
  "in8|booklet=shuffle-only booklet-signature=4|4 1 2 3 8 5 6 7"
  "in12|booklet=shuffle-only|12 1 2 11 10 3 4 9 8 5 6 7"
  "in8|booklet=on|8,1 2,7 6,3 4,5"
  "in8|booklet=yes|8,1 2,7 6,3 4,5"
  "in8|booklet=yes booklet-signature=4|4,1 2,3 8,5 6,7"
  "in12|booklet=yes booklet-signature=4|4,1 2,3 8,5 6,7 12,9 10,11"
)

CASES="${WORKDIR}/cases.txt"
: > "${CASES}"
n=0
for c in "${CASES_LIST[@]}"; do
  IFS='|' read -r input options expected <<< "${c}"
  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tbooklet-user\tbooklet-%d\t1\tmedia-size=letter output-order=normal %s\tpdftopdf\n' \
    "${WORKDIR}/${input}.pdf" "${WORKDIR}/${n}.out.pdf" "${n}" "${options}" >> "${CASES}"
  n=$((n + 1))
done

"${TESTFILTERS}" "${CASES}"

status=0
n=0
for c in "${CASES_LIST[@]}"; do
  IFS='|' read -r input options expected <<< "${c}"
  output="${WORKDIR}/${n}.out.pdf"
  if [[ ! -s "${output}" ]]; then
    echo "${input} ${options}: pdftopdf produced no output" >&2
    status=1
  else
    got="$("${CHECKER}" order "${output}")"
    if [[ "${got}" != "${expected}" ]]; then
      echo "${input} ${options}: got '${got}', expected '${expected}'" >&2
      status=1
    fi
  fi
  n=$((n + 1))
done

exit "${status}"
