#!/usr/bin/env bash
#
# Regression test for Issue #176: pdftopdf must not write past its fixed
# layout array when "number-up" is larger than XFORM_MAX_LAYOUT (16).
#
# prepare_number_up() took any number-up value as the number of layout
# cells and filled that many entries of layout[16], so number-up=17 or
# more overflowed a structure on the stack.  Such values are now ignored
# and the job is printed 1-up, as is already done for booklets.  The same
# goes for 5, 7, 11, 13 and 14, which no grid of rows and columns fits:
# their pages 2 and up were placed off the sheet and lost.
#
# It also checks that "number-up-layout" is honored (Issue #239), like in
# libcupsfilters 2.1.x.  Portrait pages printed 2-up are turned to fit the
# cells, so there "lrtb" puts the first page at the bottom of the sheet.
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

FIXTURE="cupsfilters/test_files/test_file_4pg.pdf"
CHECKER_SRC="cupsfilters/test-pdftopdf-number-up.c"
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

WORKDIR="$(mktemp -d ./number-up.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

status=0

# check NUMBER-UP PAGES [LAYOUT CELLS]
check() {
  local number_up="$1" pages="$2" layout="${3:-}" cells="${4:-}"
  local cases="${WORKDIR}/cases.txt" output="${WORKDIR}/output.pdf"
  local opts="PageSize=A4 number-up=${number_up}${layout:+ number-up-layout=${layout}}"

  rm -f "${output}"
  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t176\tnumber-up-user\tnumber-up-title\t1\t%s\tpdftopdf\n' \
    "${FIXTURE}" "${output}" "${opts}" > "${cases}"

  "${TESTFILTERS}" "${cases}" > /dev/null

  if [[ -s "${output}" ]] && "${CHECKER}" "${output}" "${pages}" ${cells:+"${cells}"}; then
    echo "PASS: ${opts}"
  else
    echo "FAIL: ${opts}" >&2
    status=1
  fi
}

# 4 pages fit on one 16-up sheet
check 16 1

# Too many cells, printed 1-up
check 17 4
check 32 4

# Counts with no grid of rows and columns, printed 1-up as in 2.1.x
check 5 4
check 7 4
check 11 4
check 13 4
check 14 4

# Cell "column,row" of each page, row 0 at the top
check 4 1 lrtb "0,0 1,0 0,1 1,1"
check 4 1 lrbt "0,1 1,1 0,0 1,0"
check 4 1 rltb "1,0 0,0 1,1 0,1"
check 4 1 rlbt "1,1 0,1 1,0 0,0"
check 4 1 tblr "0,0 0,1 1,0 1,1"
check 4 1 tbrl "1,0 1,1 0,0 0,1"
check 4 1 btlr "0,1 0,0 1,1 1,0"
check 4 1 btrl "1,1 1,0 0,1 0,0"
check 4 1 bogus "0,0 1,0 0,1 1,1"
check 2 2 lrtb "0,1 0,0"
check 2 2 rltb "0,0 0,1"

exit "${status}"
