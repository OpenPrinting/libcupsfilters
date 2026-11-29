#!/usr/bin/env bash
#
# Regression test: cfFilterPDFToPDF() must lay out pages on the page size
# the job requests (issue #217).
#
# libcupsfilters 2.2.x did not call cfGetPageDimensions() in pdftopdf, so
# PageSize=... was ignored and every input page kept its own size.  With a
# Brother QL label printer, an A4 document went to the driver as an A4
# page and the printer rejected it with "wrong roll type".
#
# We run an A4 page through pdftopdf for a standard size, a sheet size
# smaller than the input and a custom size, then read the output back with
# PDFio (see test-pdftopdf-requested-pagesize.c): the output MediaBox must
# be the requested size.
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

FIXTURE="cupsfilters/test_files/test_file_1pg.pdf"
CHECKER_SRC="cupsfilters/test-pdftopdf-requested-pagesize.c"
for f in "${FIXTURE}" "${CHECKER_SRC}"; do
  if [[ ! -f "${f}" ]]; then
    echo "test file not found: ${f}" >&2
    exit 99
  fi
done

PKG_CFLAGS="$(pkg-config --cflags pdfio 2>/dev/null || true)"
PKG_LIBS="$(pkg-config --libs pdfio 2>/dev/null || true)"
if [[ -z "${PKG_LIBS}" ]]; then
  echo "pkg-config cannot find pdfio; skipping." >&2
  exit 77
fi

WORKDIR="$(mktemp -d ./requested-pagesize.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

CHECKER="${WORKDIR}/check"

"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

FAILED_CASES=""

run_case() {
  local n="$1" opts="$2" width="$3" height="$4" out

  echo "=== Test case ${n}: ${opts} - expect ${width}x${height}pt ==="

  out="${WORKDIR}/out${n}.pdf"
  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tpagesize-user\tcase%s\t1\t%s\tpdftopdf\n' \
    "${FIXTURE}" "${out}" "${n}" "${opts}" > "${WORKDIR}/case${n}.txt"

  if ! "${TESTFILTERS}" "${WORKDIR}/case${n}.txt" || [[ ! -s "${out}" ]] ||
     ! "${CHECKER}" "${out}" "${width}" "${height}"; then
    echo "ERROR: test case ${n} failed: ${out}" >&2
    FAILED_CASES="${FAILED_CASES} ${n}"
    return
  fi

  echo "PASS: test case ${n}"
}

run_case 1 "PageSize=Letter" 612 792
run_case 2 "PageSize=A6" 297.64 419.53
run_case 3 "PageSize=Custom.4x6in" 288 432

if [[ -n "${FAILED_CASES}" ]]; then
  echo "ERROR: failed test cases:${FAILED_CASES}" >&2
  exit 1
fi

echo "All 3 test cases passed."
