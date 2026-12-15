#!/usr/bin/env bash
#
# Regression test: cfFilterPDFToPDF() must honor inherited /Resources.
#
# /Resources may be defined on an ancestor /Pages node instead of on the
# /Page itself (ISO 32000-1, 7.7.3.4).  The PDFio-based pdftopdf used to
# read /Resources only from the page dictionary, so the fonts of such a
# page were dropped from the output.
#
# This builds a one-page PDF whose /Font resource is only defined on the
# /Pages node, runs it through pdftopdf via the testfilters harness and
# checks that the output still references the font.
#
# Like testfilters.sh, this runs from the top-level build directory and
# passes file names relative to it: testfilters copies the case file names
# into 100-byte buffers, so long absolute paths must be avoided.
#
set -euo pipefail

TESTFILTERS="./testfilters"
if [[ ! -x "${TESTFILTERS}" ]]; then
  echo "testfilters harness not found at ${TESTFILTERS}" >&2
  exit 99
fi

WORKDIR="$(mktemp -d ./inherited-resources.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

INPUT="${WORKDIR}/input.pdf"
CASES="${WORKDIR}/cases.txt"
OUTPUT="${WORKDIR}/output.pdf"

# Build the test PDF, recording the byte offset of every object so that the
# xref table is exact.
CONTENT='BT /F1 36 Tf 72 680 Td (Inherited resources) Tj ET'
OBJS=(
  "1 0 obj
<< /Type /Catalog /Pages 2 0 R >>
endobj
"
  "2 0 obj
<< /Type /Pages /Kids [3 0 R] /Count 1 /MediaBox [0 0 612 792] /Resources << /Font << /F1 5 0 R >> >> >>
endobj
"
  "3 0 obj
<< /Type /Page /Parent 2 0 R /Contents 4 0 R >>
endobj
"
  "4 0 obj
<< /Length ${#CONTENT} >>
stream
${CONTENT}
endstream
endobj
"
  "5 0 obj
<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>
endobj
"
)

HEADER=$'%PDF-1.4\n'
printf '%s' "${HEADER}" > "${INPUT}"
OFFSET=${#HEADER}
XREF=$'xref\n0 6\n0000000000 65535 f \n'
for obj in "${OBJS[@]}"; do
  XREF+="$(printf '%010d 00000 n ' "${OFFSET}")"$'\n'
  printf '%s' "${obj}" >> "${INPUT}"
  OFFSET=$((OFFSET + ${#obj}))
done
{
  printf '%s' "${XREF}"
  printf 'trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n' "${OFFSET}"
} >> "${INPUT}"

# One testfilters case: input -> pdftopdf -> Letter PDF.
printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tinherited-user\tinherited-resources\t1\tmedia-size=letter\tpdftopdf\n' \
  "${INPUT}" "${OUTPUT}" > "${CASES}"

"${TESTFILTERS}" "${CASES}"

if [[ ! -s "${OUTPUT}" ]]; then
  echo "pdftopdf produced no output" >&2
  exit 1
fi

# The inherited font must survive into the output.
for needle in '/F1' '/Helvetica'; do
  if ! grep -aq -- "${needle}" "${OUTPUT}"; then
    echo "FAIL: ${needle} missing from pdftopdf output" >&2
    exit 1
  fi
done

echo "PASS: inherited /Resources preserved"
