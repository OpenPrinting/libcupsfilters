#!/usr/bin/env bash
#
# Regression test: cfFilterPDFToPDF() must honor inherited /Resources.
#
# /Resources may be defined on an ancestor /Pages node instead of on the
# /Page itself (ISO 32000-1, 7.7.3.4).  The PDFio-based pdftopdf used to
# read /Resources only from the page dictionary, so the fonts of such a
# page were dropped from the output.
#
# This builds one-page PDFs whose /Font resource is only defined on an
# ancestor /Pages node, runs them through pdftopdf via the testfilters
# harness and checks that the output still references the font.  One case
# puts the font two levels up; the other has an annotation, so that the
# page goes through the flattening path.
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

CONTENT='BT /F1 36 Tf 72 680 Td (Inherited resources) Tj ET'
FONT='<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>'

# build_pdf FILE OBJ...: write a PDF whose objects are numbered 1..N in the
# order given, recording the byte offset of every object so that the xref
# table is exact.  Object 1 must be the catalog.
build_pdf() {
  local file="$1" offset xref num=0 obj header=$'%PDF-1.4\n'
  shift
  printf '%s' "${header}" > "${file}"
  offset=${#header}
  xref=$'xref\n0 '"$(($# + 1))"$'\n0000000000 65535 f \n'
  for obj in "$@"; do
    num=$((num + 1))
    obj="${num} 0 obj"$'\n'"${obj}"$'\nendobj\n'
    xref+="$(printf '%010d 00000 n ' "${offset}")"$'\n'
    printf '%s' "${obj}" >> "${file}"
    offset=$((offset + ${#obj}))
  done
  {
    printf '%s' "${xref}"
    printf 'trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n' \
      "$(($# + 1))" "${offset}"
  } >> "${file}"
}

# check_case NAME INPUT: run INPUT through pdftopdf (testfilters harness,
# Letter PDF output) and check that the inherited font survives.
check_case() {
  local name="$1" input="$2"
  local cases="${WORKDIR}/${name}.txt" output="${WORKDIR}/${name}-out.pdf"

  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tinherited-user\tinherited-resources\t1\tmedia-size=letter\tpdftopdf\n' \
    "${input}" "${output}" > "${cases}"

  "${TESTFILTERS}" "${cases}"

  if [[ ! -s "${output}" ]]; then
    echo "FAIL (${name}): pdftopdf produced no output" >&2
    exit 1
  fi

  for needle in '/F1' '/Helvetica'; do
    if ! grep -aq -- "${needle}" "${output}"; then
      echo "FAIL (${name}): ${needle} missing from pdftopdf output" >&2
      exit 1
    fi
  done
}

# Case 1: /Resources two levels up (page -> intermediate /Pages -> root
# /Pages), so a lookup that only checks the direct parent fails.
build_pdf "${WORKDIR}/two-levels.pdf" \
  '<< /Type /Catalog /Pages 2 0 R >>' \
  '<< /Type /Pages /Kids [3 0 R] /Count 1 /MediaBox [0 0 612 792] /Resources << /Font << /F1 6 0 R >> >> >>' \
  '<< /Type /Pages /Parent 2 0 R /Kids [4 0 R] /Count 1 >>' \
  '<< /Type /Page /Parent 3 0 R /Contents 5 0 R >>' \
  "<< /Length ${#CONTENT} >>"$'\nstream\n'"${CONTENT}"$'\nendstream' \
  "${FONT}"
check_case two-levels "${WORKDIR}/two-levels.pdf"

# Case 2: a page with an annotation.  Pages with /Annots go through the
# flattening step, which collects resources separately (page_ext_dict_cb).
build_pdf "${WORKDIR}/annots.pdf" \
  '<< /Type /Catalog /Pages 2 0 R >>' \
  '<< /Type /Pages /Kids [3 0 R] /Count 1 /MediaBox [0 0 612 792] /Resources << /Font << /F1 5 0 R >> >> >>' \
  '<< /Type /Page /Parent 2 0 R /Contents 4 0 R /Annots [6 0 R] >>' \
  "<< /Length ${#CONTENT} >>"$'\nstream\n'"${CONTENT}"$'\nendstream' \
  "${FONT}" \
  '<< /Type /Annot /Subtype /Link /Rect [72 600 200 620] /Border [0 0 0] /A << /S /URI /URI (http://example.com) >> >>'
check_case annots "${WORKDIR}/annots.pdf"

echo "PASS: inherited /Resources preserved"
