#!/usr/bin/env bash
#
# Regression test: media-*-margin options sent on their own, outside
# "media-col", must set the margins of the page.
#
# The QPDF-based pdftopdf read them, the PDFio pdftopdf only took the
# margins from "media-col", so a page fitted into the printable area
# ignored them.
#
# A Letter page is fitted on Letter paper with margins of 2" left and
# bottom and 1" right and top.  The printable area is then 144,144-540,720
# (396x576 points), the page is scaled by 396/612 and centered vertically,
# so it must land on 144,175.765-540,688.235, like with 2.1.1.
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

# The checker of the landscape-centered test measures where the input page
# got placed, reuse it...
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

WORKDIR="$(mktemp -d ./media-margins.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

"${CHECKER}" make "${WORKDIR}/input.pdf" 612 792

MARGINS="media-left-margin=5080 media-right-margin=2540 media-top-margin=2540 media-bottom-margin=5080"

CASES="${WORKDIR}/cases.txt"
printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tmedia-margins-user\tmedia-margins\t1\tPageSize=Letter print-scaling=fit %s\tpdftopdf\n' \
  "${WORKDIR}/input.pdf" "${WORKDIR}/output.pdf" "${MARGINS}" > "${CASES}"

"${TESTFILTERS}" "${CASES}"

if [[ ! -s "${WORKDIR}/output.pdf" ]]; then
  echo "pdftopdf produced no output" >&2
  exit 1
fi

box="$("${CHECKER}" box "${WORKDIR}/output.pdf" 612 792)"
echo "page placed on: ${box}, want 144.000 175.765 540.000 688.235"

awk -v b="${box}" 'BEGIN {
  split(b, a, " "); split("144 175.765 540 688.235", w, " ");
  for (i = 1; i <= 4; i ++) {
    d = a[i] - w[i]; if (d < 0) d = -d;
    if (d > 0.5) { print "margins outside media-col are not used" > "/dev/stderr"; exit 1 }
  }
}'
