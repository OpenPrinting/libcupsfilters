#!/usr/bin/env bash
#
# Regression test: pdftopdf must accept a page MediaBox whose corners are
# given in any order, and must not lose the page content when the MediaBox
# is empty.
#
# A PDF rectangle may be given by any two diagonally opposite corners
# (ISO 32000-1, 7.9.5), so "[842 595 0 0]" is the same landscape A4 page
# as "[0 0 842 595]".  pdftopdf took the corners as written, got a
# negative page size, and placed the content off the sheet: the page came
# out blank.  An empty MediaBox like "[0 0 0 595]" made the scaling divide
# by zero, and that page came out blank as well.
#
# Both pages are printed on Letter with print-scaling=auto.  The page with
# the swapped corners must be placed exactly like the normal one, and the
# page with the empty MediaBox must be treated like a page without one
# (sized like the output page) and land on the sheet.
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

CHECKER_SRC="cupsfilters/test-pdftopdf-page-box.c"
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

WORKDIR="$(mktemp -d ./page-box.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

"${CHECKER}" make "${WORKDIR}/normal.pdf" 0 0 842 595
"${CHECKER}" make "${WORKDIR}/swapped.pdf" 842 595 0 0
"${CHECKER}" make "${WORKDIR}/empty.pdf" 0 0 0 595
"${CHECKER}" make "${WORKDIR}/offset.pdf" 100 200 942 795

CASES="${WORKDIR}/cases.txt"
: > "${CASES}"
for kind in normal swapped empty offset; do
  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tpage-box-user\t%s\t1\tmedia-size=letter print-scaling=auto\tpdftopdf\n' \
    "${WORKDIR}/${kind}.pdf" "${WORKDIR}/${kind}.out.pdf" "${kind}" >> "${CASES}"
done

"${TESTFILTERS}" "${CASES}"

for kind in normal swapped empty offset; do
  if [[ ! -s "${WORKDIR}/${kind}.out.pdf" ]]; then
    echo "${kind}: pdftopdf produced no output" >&2
    exit 1
  fi
done

normal="$("${CHECKER}" box "${WORKDIR}/normal.out.pdf" 842 595)"
swapped="$("${CHECKER}" box "${WORKDIR}/swapped.out.pdf" 842 595)"
empty="$("${CHECKER}" box "${WORKDIR}/empty.out.pdf" 612 792)"
offset="$("${CHECKER}" box "${WORKDIR}/offset.out.pdf" 842 595 100 200)"

echo "normal page placed on:  ${normal}"
echo "swapped page placed on: ${swapped}"
echo "empty page placed on:   ${empty}"
echo "offset page placed on:  ${offset}"

# The swapped page must land on the same rectangle as the normal one, to
# within half a point.
awk -v p="${normal}" -v s="${swapped}" 'BEGIN {
  split(p, a, " "); split(s, b, " ");
  for (i = 1; i <= 4; i ++) {
    d = a[i] - b[i]; if (d < 0) d = -d;
    if (d > 0.5) { print "page with swapped MediaBox corners is not placed like the normal page" > "/dev/stderr"; exit 1 }
  }
}'

# So must the page whose boxes do not start at (0,0).
awk -v p="${normal}" -v o="${offset}" 'BEGIN {
  split(p, a, " "); split(o, b, " ");
  for (i = 1; i <= 4; i ++) {
    d = a[i] - b[i]; if (d < 0) d = -d;
    if (d > 0.5) { print "page with a MediaBox away from the origin is not placed like the normal page" > "/dev/stderr"; exit 1 }
  }
}'

# The page with the empty MediaBox must lie on the Letter sheet and must
# not have been shrunk to nothing.
awk -v e="${empty}" 'BEGIN {
  split(e, a, " ");
  if (a[1] < -1 || a[2] < -1 || a[3] > 613 || a[4] > 793 ||
      a[3] - a[1] < 300 || a[4] - a[2] < 300) {
    print "page with empty MediaBox is not placed on the sheet" > "/dev/stderr"; exit 1
  }
}'
