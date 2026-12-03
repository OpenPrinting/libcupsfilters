#!/usr/bin/env bash
#
# Regression test: pdftopdf must print "page-label", after the CUPS
# server's CLASSIFICATION, at the top and bottom of each input page, like
# libcupsfilters 2.1.x did.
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
CHECKER_SRC="cupsfilters/test-pdftopdf-page-label.c"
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

WORKDIR="$(mktemp -d ./page-label.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

MAKER="${WORKDIR}/make"
CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${MAKER_SRC}" ${PKG_LIBS} -lm -o "${MAKER}"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

"${MAKER}" make "${WORKDIR}/input.pdf" 3

# options|output pages|labels (two per input page)
CASES_LIST=(
  "media-size=letter page-label=SECRET|3|6"
  "media-size=letter page-label=SECRET number-up=2|2|6"
  "page-label=SECRET print-scaling=none|3|6"
)

CASES="${WORKDIR}/cases.txt"
: > "${CASES}"
n=0
for c in "${CASES_LIST[@]}"; do
  IFS='|' read -r options pages labels <<< "${c}"
  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tpage-label-user\tpage-label-%d\t1\t%s\tpdftopdf\n' \
    "${WORKDIR}/input.pdf" "${WORKDIR}/${n}.out.pdf" "${n}" "${options}" >> "${CASES}"
  n=$((n + 1))
done

CLASSIFICATION=confidential "${TESTFILTERS}" "${CASES}"

status=0
n=0
for c in "${CASES_LIST[@]}"; do
  IFS='|' read -r options pages labels <<< "${c}"
  output="${WORKDIR}/${n}.out.pdf"
  if [[ ! -s "${output}" ]]; then
    echo "${options}: pdftopdf produced no output" >&2
    status=1
  elif ! "${CHECKER}" check "${output}" "confidential - SECRET" "${pages}" "${labels}"; then
    echo "${options}: wrong page label" >&2
    status=1
  fi
  n=$((n + 1))
done

exit "${status}"
