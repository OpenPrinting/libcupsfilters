#!/usr/bin/env bash
#
# Regression test: page-ranges with an open end, "-N" (pages 1 to N) and
# "N-" (page N to the last page), must select the right pages.
#
# The page-ranges parser only accepted ranges starting with a digit, so
# "-3" was dropped and all pages got printed, and it read the missing upper
# end of "6-" as 0, so nothing got printed.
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

# The checker of the single-document-new-sheet test makes a numbered
# document and counts the pages of the output, reuse it...
CHECKER_SRC="cupsfilters/test-pdftopdf-single-document-new-sheet.c"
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

WORKDIR="$(mktemp -d ./page-ranges-open.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

"${CHECKER}" make "${WORKDIR}/input.pdf" 8

# page-ranges value and the number of pages it selects of 8
RANGES="-3:3 6-:3 1,6-:4 -2,7-:4 2-3:2"

CASES="${WORKDIR}/cases.txt"
: > "${CASES}"
i=0
for r in ${RANGES}; do
  i=$((i + 1))
  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tpage-ranges-open-user\tpage-ranges-open-%s\t1\tmedia-size=letter page-ranges=%s\tpdftopdf\n' \
    "${WORKDIR}/input.pdf" "${WORKDIR}/${i}.out.pdf" "${i}" "${r%:*}" >> "${CASES}"
done

"${TESTFILTERS}" "${CASES}"

status=0
i=0
for r in ${RANGES}; do
  i=$((i + 1))
  if ! "${CHECKER}" check "${WORKDIR}/${i}.out.pdf" "${r#*:}"; then
    echo "page-ranges=${r%:*}: wrong page count" >&2
    status=1
  fi
done

exit "${status}"
