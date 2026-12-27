#!/usr/bin/env bash
#
# Regression test: pdftopdf must not add a blank back side after the last
# page of a two-sided job.
#
# Commit 0dd6b157 ("pdftopdf: start every copy of a two-sided job on a new
# sheet") padded every two-sided job to an even number of output pages, so
# a single copy of an odd-page document got a blank page scheduled after
# its last page and the printer printed the empty back side of the sheet.
# The QPDF-based pdftopdf of libcupsfilters 2.1.x only inserted filler
# pages when the job asked for "even-duplex", for reverse output order, or
# when the copies were collated in software, and a single copy never got
# padded.
#
# The padding is still correct when something follows the last document
# page that has to start on a new sheet: the next copy when pdftopdf
# generates the copies itself (raster output, software copies), an end job
# sheet, or in reverse output order the pages before it.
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

CHECKER_SRC="cupsfilters/test-pdftopdf-duplex-blank-page.c"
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

WORKDIR="$(mktemp -d ./duplex-blank-page.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

# Test documents: an odd number of pages, one page being the reported case
"${CHECKER}" make "${WORKDIR}/input-1pg.pdf" 1
"${CHECKER}" make "${WORKDIR}/input-3pg.pdf" 3
"${CHECKER}" make "${WORKDIR}/input-5pg.pdf" 5

status=0

# check INPUT COPIES OUTPUT-TYPE OPTIONS PAGES
check() {
  local input="$1" copies="$2" type="$3" options="$4" pages="$5"
  local cases="${WORKDIR}/cases.txt" output="${WORKDIR}/output.pdf"

  rm -f "${output}"
  printf '%s\tapplication/pdf\t%s\t%s\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tduplex-blank-page-user\tduplex-blank-page\t%s\t%s\tpdftopdf\n' \
    "${input}" "${output}" "${type}" "${copies}" "${options}" > "${cases}"

  "${TESTFILTERS}" "${cases}" > /dev/null

  if "${CHECKER}" check "${output}" "${pages}"; then
    echo "PASS: $(basename "${input}"), ${copies} copies, ${options:-(no options)}"
  else
    echo "FAIL: $(basename "${input}"), ${copies} copies, ${options:-(no options)}" >&2
    status=1
  fi
}

# Single copy of an odd-page two-sided job: no blank back side, on both
# the fast-copy and the layout path
check "${WORKDIR}/input-1pg.pdf" 1 application/pdf "sides=two-sided-long-edge print-scaling=none" 1
check "${WORKDIR}/input-1pg.pdf" 1 application/pdf "sides=two-sided-long-edge media-size=letter print-scaling=auto" 1
check "${WORKDIR}/input-3pg.pdf" 1 application/pdf "sides=two-sided-long-edge media-size=letter print-scaling=auto outputorder=normal" 3

# Reverse output order: the last page comes first and must not take the
# page before it as its back side, a one-page job needs no blank page
check "${WORKDIR}/input-1pg.pdf" 1 application/pdf "sides=two-sided-long-edge media-size=letter outputorder=reverse" 1
check "${WORKDIR}/input-3pg.pdf" 1 application/pdf "sides=two-sided-long-edge media-size=letter outputorder=reverse" 4

# Also if the last side of a booklet has nothing in its first cell
check "${WORKDIR}/input-5pg.pdf" 1 application/pdf "sides=two-sided-long-edge media-size=letter outputorder=reverse booklet=on page-ranges=1-3" 4

# Software copies have to start on a new sheet, so each copy is padded
check "${WORKDIR}/input-1pg.pdf" 3 application/vnd.cups-raster "sides=two-sided-long-edge" 6
check "${WORKDIR}/input-3pg.pdf" 2 application/vnd.cups-raster "sides=two-sided-long-edge" 8

# An end job sheet has to start on a new sheet: 1 document page, 1 padding
# page, 2 banner sides
check "${WORKDIR}/input-1pg.pdf" 1 application/pdf "sides=two-sided-long-edge media-size=letter job-sheets=none,standard" 4

exit "${status}"
