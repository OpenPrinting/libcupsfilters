#!/usr/bin/env bash
#
# Regression test for PostScript from the Adobe Reader
# (application/vnd.adobe-reader-postscript, OpenPrinting/cups-filters#621).
#
# This PostScript must not be converted to PDF directly (that fails when
# the PDF displayed by the Adobe Reader was encrypted), so
# cfFilterUniversal() rasterizes it with Ghostscript and turns the raster
# into PDF.  Ghostscript got called with -dNOMEDIAATTRS there, which made
# the Adobe Reader's page setup shrink the content of the first page to a
# small fraction of its size.  Also the raster header code did not know
# that this PostScript defines its page sizes and fell back to US Letter.
#
# A two-page A4 PostScript file is converted to PDF and to PWG Raster.
# It must still be rasterized (never go through pdfwrite), Ghostscript must
# be called without -dNOMEDIAATTRS, the page size must not fall back to
# US Letter, and the PDF pages must be A4.  For comparison the same file as
# application/postscript must still get -dNOMEDIAATTRS.
#
# Like testfilters.sh, this runs from the top-level build directory.
# Skips (exit 77) without Ghostscript or a Ghostscript-enabled build.
#
set -euo pipefail

GS="${GS:-gs}"

TESTFILTERS="./testfilters"
if [[ ! -x "${TESTFILTERS}" ]]; then
  echo "testfilters harness not found at ${TESTFILTERS}" >&2
  exit 99
fi

if ! command -v "${GS}" >/dev/null 2>&1; then
  echo "${GS} not found; skipping." >&2
  exit 77
fi
if ! grep -q "^#define HAVE_GHOSTSCRIPT" config.h 2>/dev/null; then
  echo "libcupsfilters built without Ghostscript support; skipping." >&2
  exit 77
fi

WORKDIR="$(mktemp -d ./adobe-reader-ps.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

cat > "${WORKDIR}/in.ps" <<'EOF'
%!PS-Adobe-3.0
%%Creator: Adobe Acrobat 24.5
%%Pages: 2
%%DocumentMedia: A4 595 842 0 () ()
%%EndComments
%%BeginSetup
<< /PageSize [595 842] >> setpagedevice
%%EndSetup
%%Page: 1 1
/Helvetica findfont 24 scalefont setfont
72 750 moveto (FIRST ADOBE PAGE) show
showpage
%%Page: 2 2
/Helvetica findfont 24 scalefont setfont
72 750 moveto (SECOND ADOBE PAGE) show
showpage
%%EOF
EOF

fail=0

# run NAME INPUT_TYPE OUTPUT_TYPE: one testfilters run, log in NAME.log
run() {
  printf '%s\t%s\t%s\t%s\tGeneric\tPDF Color 2\t1\t1\t%s\t42\tadobe-user\tadobe\t1\t\tuniversal\n' \
    "${WORKDIR}/in.ps" "$2" "${WORKDIR}/$1.out" "$3" "$3" > "${WORKDIR}/$1.txt"
  if ! "${TESTFILTERS}" "${WORKDIR}/$1.txt" > "${WORKDIR}/$1.log" 2>&1 ||
     [[ ! -s "${WORKDIR}/$1.out" ]]; then
    cat "${WORKDIR}/$1.log" >&2
    echo "FAIL: $1: conversion failed" >&2
    exit 1
  fi
}

gs_lines() {
  grep -a "Ghostscript command line" "${WORKDIR}/$1.log" || true
}

run adobe-pdf application/vnd.adobe-reader-postscript application/pdf
run adobe-pwg application/vnd.adobe-reader-postscript image/pwg-raster
run ps-pdf application/postscript application/pdf

for name in adobe-pdf adobe-pwg; do
  # Still rasterized, never converted to PDF by Ghostscript
  if gs_lines "${name}" | grep -q -- "-sDEVICE=pdfwrite"; then
    echo "FAIL: ${name}: Adobe Reader PostScript went through pdfwrite" >&2
    fail=1
  fi
  if ! gs_lines "${name}" | grep -q -- "-sDEVICE=cups"; then
    echo "FAIL: ${name}: Adobe Reader PostScript was not rasterized" >&2
    fail=1
  fi
  if gs_lines "${name}" | grep -q -- "-dNOMEDIAATTRS"; then
    echo "FAIL: ${name}: Ghostscript called with -dNOMEDIAATTRS" >&2
    fail=1
  fi
  if grep -a -q "does not provide absolute size dimensions" \
       "${WORKDIR}/${name}.log"; then
    echo "FAIL: ${name}: page size of the PostScript ignored, US Letter used" >&2
    fail=1
  fi
done

# PDF output: 2 A4 pages
OUT="${WORKDIR}/adobe-pdf.out"
# (cfFilterPWGToPDF() gives every page its own MediaBox)
pages="$(grep -a -o "/MediaBox" "${OUT}" | wc -l | tr -d ' ')"
if [[ "${pages}" != "2" ]]; then
  echo "FAIL: PDF output has ${pages} pages, expected 2" >&2
  fail=1
fi
if ! grep -a -o "/MediaBox *\[[^]]*\]" "${OUT}" | sed 's/[^0-9. ]//g' |
     awk 'NF == 4 { n ++; w = $3 - $1; h = $4 - $2;
                    if (w < 594 || w > 596 || h < 841 || h > 843) bad = 1 }
          END { exit (n == 0 || bad) }'; then
  echo "FAIL: PDF pages are not A4:" >&2
  grep -a -o "/MediaBox *\[[^]]*\]" "${OUT}" | sort | uniq -c >&2 || true
  fail=1
fi

# Other PostScript is not affected
if ! gs_lines ps-pdf | grep -q -- "-dNOMEDIAATTRS"; then
  echo "FAIL: application/postscript: -dNOMEDIAATTRS missing" >&2
  fail=1
fi

if [[ "${fail}" != 0 ]]; then
  exit 1
fi

echo "PASS: Adobe Reader PostScript rasterized without -dNOMEDIAATTRS"
exit 0
