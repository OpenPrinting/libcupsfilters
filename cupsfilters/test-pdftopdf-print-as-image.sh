#!/usr/bin/env bash
#
# Regression tests for "print-as-image" support in cfFilterPDFToPDF() and
# cfFilterUniversal() (Issue #279).
#
# Skipped (exit 77) without poppler-utils (pdfinfo, pdftotext, pdfimages).
#

set -euo pipefail
export LC_ALL=C

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_ROOT="$(cd "${ROOT}/.." && pwd)"
LIBTOOL="${BUILD_ROOT}/libtool"
CC="${CC:-cc}"

skip() {
  echo "$*; skipping." >&2
  exit 77
}

fail() {
  echo "FAIL: $*" >&2
  exit 1
}

for tool in pdfinfo pdftotext pdfimages; do
  command -v "${tool}" >/dev/null 2>&1 || skip "${tool} not found"
done

[[ -x "${LIBTOOL}" ]] || { echo "libtool helper not found at ${LIBTOOL}" >&2; exit 99; }

HAVE_GS=0
if [[ -f "${BUILD_ROOT}/config.h" ]] && grep -q '#define HAVE_GHOSTSCRIPT 1' "${BUILD_ROOT}/config.h"; then
  HAVE_GS=1
fi

if pkg-config --exists cups 2>/dev/null; then
  CUPS_CFLAGS="$(pkg-config --cflags cups)"
  CUPS_LIBS="$(pkg-config --libs cups)"
elif pkg-config --exists cups3 2>/dev/null; then
  CUPS_CFLAGS="$(pkg-config --cflags cups3)"
  CUPS_LIBS="$(pkg-config --libs cups3)"
else
  CUPS_CFLAGS=""
  CUPS_LIBS="-lcups"
fi

BUILD_CFLAGS="$(sed -n 's/^CFLAGS = //p' "${BUILD_ROOT}/Makefile")"
BUILD_LDFLAGS="$(sed -n 's/^LDFLAGS = //p' "${BUILD_ROOT}/Makefile")"

WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/pdftopdf-print-as-image.XXXXXX")"
cleanup() {
  rm -rf "${WORKDIR}"
}
trap cleanup EXIT

HARNESS_SRC="${ROOT}/test-pdftopdf-print-as-image.c"
HARNESS_OBJ="${WORKDIR}/test-pdftopdf-print-as-image.lo"
HARNESS_BIN="${WORKDIR}/test-pdftopdf-print-as-image"

"${LIBTOOL}" --quiet --mode=compile --tag=CC "${CC}" -std=c11 ${BUILD_CFLAGS} \
  -I"${BUILD_ROOT}" -I"${BUILD_ROOT}/cupsfilters" ${CUPS_CFLAGS} \
  -c "${HARNESS_SRC}" -o "${HARNESS_OBJ}"
"${LIBTOOL}" --quiet --mode=link --tag=CC "${CC}" ${BUILD_LDFLAGS} "${HARNESS_OBJ}" \
  "${BUILD_ROOT}/libcupsfilters.la" ${CUPS_LIBS} \
  -o "${HARNESS_BIN}"

run_harness() {
  "${LIBTOOL}" --quiet --mode=execute "${HARNESS_BIN}" "$@"
}

# Build a 2-page color vector PDF using default-testpage.pdf or Ghostscript
INPUT="${WORKDIR}/vector.pdf"
if [[ "${HAVE_GS}" -eq 1 ]] && command -v gs >/dev/null 2>&1; then
  cat > "${WORKDIR}/vector.ps" <<'EOF'
%!PS
<</PageSize [612 792]>> setpagedevice
1 0 0 setrgbcolor
72 500 200 100 rectfill
0 0 0 setrgbcolor
/Helvetica-Bold findfont 28 scalefont setfont
72 650 moveto (PRINT AS IMAGE PAGE ONE) show
showpage
0 0 1 setrgbcolor
72 500 200 100 rectfill
0 0 0 setrgbcolor
/Helvetica-Bold findfont 28 scalefont setfont
72 650 moveto (PRINT AS IMAGE PAGE TWO) show
showpage
EOF
  gs -q -dBATCH -dNOPAUSE -sDEVICE=pdfwrite -sOutputFile="${INPUT}" "${WORKDIR}/vector.ps"
else
  INPUT="${ROOT}/test_files/test_file_1pg.pdf"
fi

EXPECTED_PAGES="$(pdfinfo "${INPUT}" | awk '/^Pages:/ {print $2}')"

image_count() {
  # pdfimages -list prints 2 header lines followed by 1 line per image
  local out
  out="$(pdfimages -list "$1" | tail -n +3 | grep -c '[^[:space:]]' || true)"
  echo "${out}"
}

image_colorspace() {
  pdfimages -list "$1" | tail -n +3 | head -n 1 | awk '{print $6}'
}

image_width() {
  pdfimages -list "$1" | tail -n +3 | head -n 1 | awk '{print $4}'
}

assert_vector_pdf() {
  local pdf="$1" pages="$2"
  local got_pages imgs txt
  got_pages="$(pdfinfo "${pdf}" | awk '/^Pages:/ {print $2}')"
  [[ "${got_pages}" == "${pages}" ]] || fail "${pdf}: expected ${pages} pages, got ${got_pages}"
  imgs="$(image_count "${pdf}")"
  [[ "${imgs}" -eq 0 ]] || fail "${pdf}: expected 0 raster images for vector PDF, got ${imgs}"
  txt="$(pdftotext "${pdf}" - | tr -d '[:space:]')"
  [[ -n "${txt}" ]] || fail "${pdf}: vector PDF unexpectedly has no extractable text"
}

assert_raster_pdf() {
  local pdf="$1" pages="$2" expected_cs="${3:-}"
  local got_pages imgs txt cs
  got_pages="$(pdfinfo "${pdf}" | awk '/^Pages:/ {print $2}')"
  [[ "${got_pages}" == "${pages}" ]] || fail "${pdf}: expected ${pages} pages, got ${got_pages}"
  imgs="$(image_count "${pdf}")"
  [[ "${imgs}" -eq "${pages}" ]] || fail "${pdf}: expected ${pages} raster images, got ${imgs}"
  txt="$(pdftotext "${pdf}" - | tr -d '[:space:]')"
  [[ -z "${txt}" ]] || fail "${pdf}: rasterized PDF still contains extractable text: ${txt}"
  if [[ -n "${expected_cs}" ]]; then
    cs="$(image_colorspace "${pdf}")"
    [[ "${cs}" == "${expected_cs}" ]] || fail "${pdf}: expected colorspace ${expected_cs}, got ${cs}"
  fi
}

COLOR_CS="rgb"
if [[ "${HAVE_GS}" -eq 0 ]]; then
  COLOR_CS="icc"
fi

echo "1. Default and print-as-image=false preserve vector PDF"
run_harness default "${INPUT}" "${WORKDIR}/default.pdf" 2>"${WORKDIR}/log1" ||
  { cat "${WORKDIR}/log1" >&2; fail "default mode failed"; }
assert_vector_pdf "${WORKDIR}/default.pdf" "${EXPECTED_PAGES}"

run_harness false "${INPUT}" "${WORKDIR}/false.pdf" 2>"${WORKDIR}/log1b" ||
  { cat "${WORKDIR}/log1b" >&2; fail "false mode failed"; }
assert_vector_pdf "${WORKDIR}/false.pdf" "${EXPECTED_PAGES}"

echo "2. print-as-image=true produces color raster-only PDF when printer_attrs is NULL"
run_harness image "${INPUT}" "${WORKDIR}/image.pdf" 2>"${WORKDIR}/log2" ||
  { cat "${WORKDIR}/log2" >&2; fail "image mode failed"; }
assert_raster_pdf "${WORKDIR}/image.pdf" "${EXPECTED_PAGES}" "${COLOR_CS}"

echo "2b. print-as-image=true with the input on fd 0, as a CUPS filter reading from a pipe gets it"
run_harness image "${INPUT}" "${WORKDIR}/image-fd0.pdf" 0<&- 2>"${WORKDIR}/log2b" ||
  { cat "${WORKDIR}/log2b" >&2; fail "image mode with input on fd 0 failed"; }
assert_raster_pdf "${WORKDIR}/image-fd0.pdf" "${EXPECTED_PAGES}" "${COLOR_CS}"

echo "3. PrintAsImage=True PPD alias and IPP job_attrs both work"
run_harness ppd-alias "${INPUT}" "${WORKDIR}/ppd.pdf" 2>"${WORKDIR}/log3" ||
  { cat "${WORKDIR}/log3" >&2; fail "ppd-alias mode failed"; }
assert_raster_pdf "${WORKDIR}/ppd.pdf" "${EXPECTED_PAGES}" "${COLOR_CS}"

run_harness ipp-attr "${INPUT}" "${WORKDIR}/ipp.pdf" 2>"${WORKDIR}/log3b" ||
  { cat "${WORKDIR}/log3b" >&2; fail "ipp-attr mode failed"; }
assert_raster_pdf "${WORKDIR}/ipp.pdf" "${EXPECTED_PAGES}" "${COLOR_CS}"

echo "4. print-color-mode=monochrome produces grayscale raster PDF"
run_harness mono "${INPUT}" "${WORKDIR}/mono.pdf" 2>"${WORKDIR}/log4" ||
  { cat "${WORKDIR}/log4" >&2; fail "mono mode failed"; }
assert_raster_pdf "${WORKDIR}/mono.pdf" "${EXPECTED_PAGES}" "gray"

echo "5. print-as-image-dpi=150 vs print-as-image-resolution=300dpi scales pixel dimensions"
run_harness dpi150 "${INPUT}" "${WORKDIR}/dpi150.pdf" 2>"${WORKDIR}/log5a" ||
  { cat "${WORKDIR}/log5a" >&2; fail "dpi150 mode failed"; }
run_harness dpi300 "${INPUT}" "${WORKDIR}/dpi300.pdf" 2>"${WORKDIR}/log5b" ||
  { cat "${WORKDIR}/log5b" >&2; fail "dpi300 mode failed"; }
w150="$(image_width "${WORKDIR}/dpi150.pdf")"
w300="$(image_width "${WORKDIR}/dpi300.pdf")"
[[ $((w150 * 2)) -eq "${w300}" ]] ||
  fail "expected 300dpi width (${w300}) == 2 * 150dpi width (${w150})"

echo "5b. IPP_PRINT_AS_IMAGE_RESOLUTION_DEFAULT=150dpi matches dpi150"
run_harness env-res-default "${INPUT}" "${WORKDIR}/env150.pdf" 2>"${WORKDIR}/log5c" ||
  { cat "${WORKDIR}/log5c" >&2; fail "env-res-default mode failed"; }
assert_raster_pdf "${WORKDIR}/env150.pdf" "${EXPECTED_PAGES}" "${COLOR_CS}"
wenv="$(image_width "${WORKDIR}/env150.pdf")"
[[ "${wenv}" -eq "${w150}" ]] ||
  fail "expected env-res-default width (${wenv}) == dpi150 width (${w150})"

echo "6. PCLm-capable printer_attrs with application/pdf target still yields PDF, not PCLm"
run_harness pclm-printer "${INPUT}" "${WORKDIR}/pclm.pdf" 2>"${WORKDIR}/log6" ||
  { cat "${WORKDIR}/log6" >&2; fail "pclm-printer mode failed"; }
assert_raster_pdf "${WORKDIR}/pclm.pdf" "${EXPECTED_PAGES}" "${COLOR_CS}"
head -n 1 "${WORKDIR}/pclm.pdf" | grep -q '%PDF-' || fail "pclm-printer output is not standard PDF"
if head -n 1 "${WORKDIR}/pclm.pdf" | grep -q 'PCLm'; then
  fail "pclm-printer output was unexpectedly upgraded to PCLm"
fi

echo "7. copies=3 for application/pdf delegates hardware copies without duplicating pages"
run_harness copies "${INPUT}" "${WORKDIR}/copies.pdf" 2>"${WORKDIR}/log7" ||
  { cat "${WORKDIR}/log7" >&2; fail "copies mode failed"; }
assert_raster_pdf "${WORKDIR}/copies.pdf" "${EXPECTED_PAGES}" "${COLOR_CS}"

echo "8. application/vnd.cups-pdf and PostScript targets preserve pdftopdf comments in both builds"
run_harness vnd-cups-pdf-copies "${INPUT}" "${WORKDIR}/vnd-copies.pdf" 2>"${WORKDIR}/log8a" ||
  { cat "${WORKDIR}/log8a" >&2; fail "vnd-cups-pdf-copies mode failed"; }
assert_raster_pdf "${WORKDIR}/vnd-copies.pdf" "${EXPECTED_PAGES}" "${COLOR_CS}"
head -n 5 "${WORKDIR}/vnd-copies.pdf" | grep -q '^% This file was generated by pdftopdf$' ||
  fail "vnd-copies.pdf missing pdftopdf header comment"
head -n 5 "${WORKDIR}/vnd-copies.pdf" | grep -q '^%%PDFTOPDFNumCopies : 3$' ||
  fail "vnd-copies.pdf missing %%PDFTOPDFNumCopies : 3"

run_harness vnd-cups-pdf-1copy "${INPUT}" "${WORKDIR}/vnd-1copy.pdf" 2>"${WORKDIR}/log8b" ||
  { cat "${WORKDIR}/log8b" >&2; fail "vnd-cups-pdf-1copy mode failed"; }
assert_raster_pdf "${WORKDIR}/vnd-1copy.pdf" "${EXPECTED_PAGES}" "${COLOR_CS}"
head -n 5 "${WORKDIR}/vnd-1copy.pdf" | grep -q '^% This file was generated by pdftopdf$' ||
  fail "vnd-1copy.pdf missing pdftopdf header comment"
head -n 5 "${WORKDIR}/vnd-1copy.pdf" | grep -q '^%%PDFTOPDFNumCopies : 1$' ||
  fail "vnd-1copy.pdf missing %%PDFTOPDFNumCopies : 1"

run_harness ps-copies "${INPUT}" "${WORKDIR}/ps-copies.pdf" 2>"${WORKDIR}/log8c" ||
  { cat "${WORKDIR}/log8c" >&2; fail "ps-copies mode failed"; }
# get_device_copies() defaults to software copies for vnd.cups-postscript, so
# expect EXPECTED_PAGES * 3 pages and %%PDFTOPDFNumCopies : 1 (preventing
# libppd's pdftops from applying copies a second time).
assert_raster_pdf "${WORKDIR}/ps-copies.pdf" "$((EXPECTED_PAGES * 3))" "${COLOR_CS}"
head -n 5 "${WORKDIR}/ps-copies.pdf" | grep -q '^% This file was generated by pdftopdf$' ||
  fail "ps-copies.pdf missing pdftopdf header comment"
head -n 5 "${WORKDIR}/ps-copies.pdf" | grep -q '^%%PDFTOPDFNumCopies : 1$' ||
  fail "ps-copies.pdf missing %%PDFTOPDFNumCopies : 1"

echo "9. Raster and vendor final_content_type avoid rasterization inside cfFilterPDFToPDF()"
run_harness raster-target "${INPUT}" "${WORKDIR}/raster.pdf" 2>"${WORKDIR}/log9" ||
  { cat "${WORKDIR}/log9" >&2; fail "raster-target mode failed"; }
assert_vector_pdf "${WORKDIR}/raster.pdf" "${EXPECTED_PAGES}"

run_harness vendor-mime "${INPUT}" "${WORKDIR}/vendor.pdf" 2>"${WORKDIR}/log9b" ||
  { cat "${WORKDIR}/log9b" >&2; fail "vendor-mime mode failed"; }
assert_vector_pdf "${WORKDIR}/vendor.pdf" "${EXPECTED_PAGES}"

echo "10. cfFilterUniversal() runs print-as-image for direct PDF output, skips on JCL PDF path"
run_harness universal-off "${INPUT}" "${WORKDIR}/uni-off.pdf" 2>"${WORKDIR}/log10a" ||
  { cat "${WORKDIR}/log10a" >&2; fail "universal-off mode failed"; }
assert_vector_pdf "${WORKDIR}/uni-off.pdf" "${EXPECTED_PAGES}"

run_harness universal-on "${INPUT}" "${WORKDIR}/uni-on.pdf" 2>"${WORKDIR}/log10b" ||
  { cat "${WORKDIR}/log10b" >&2; fail "universal-on mode failed"; }
assert_raster_pdf "${WORKDIR}/uni-on.pdf" "${EXPECTED_PAGES}" "${COLOR_CS}"

run_harness universal-jcl-pdf "${INPUT}" "${WORKDIR}/uni-jcl.pdf" 2>"${WORKDIR}/log10c" ||
  { cat "${WORKDIR}/log10c" >&2; fail "universal-jcl-pdf mode failed"; }
assert_vector_pdf "${WORKDIR}/uni-jcl.pdf" "${EXPECTED_PAGES}"

if [[ "${HAVE_GS}" -eq 1 ]]; then
  echo "10b. cfFilterGhostscript(PDF_IMAGE) without print-as-image keeps gray default when printer_attrs is NULL"
  run_harness gs-pdf-image-no-opt "${INPUT}" "${WORKDIR}/gs-no-opt.pdf" 2>"${WORKDIR}/log10d" ||
    { cat "${WORKDIR}/log10d" >&2; fail "gs-pdf-image-no-opt mode failed"; }
  assert_raster_pdf "${WORKDIR}/gs-no-opt.pdf" "${EXPECTED_PAGES}" "gray"
fi

A4_INPUT="${WORKDIR}/a4-in.pdf"
o1="1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"
o2="2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n"
o3="3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595.28 841.89] /Resources << >> /Contents 4 0 R >>\nendobj\n"
o4="4 0 obj\n<< /Length 28 >>\nstream\n1 0 0 rg 72 72 200 200 re f\nendstream\nendobj\n"
hdr="%PDF-1.4\n"
p1=$(printf '%b' "${hdr}" | wc -c)
p2=$((p1 + $(printf '%b' "${o1}" | wc -c)))
p3=$((p2 + $(printf '%b' "${o2}" | wc -c)))
p4=$((p3 + $(printf '%b' "${o3}" | wc -c)))
xref=$((p4 + $(printf '%b' "${o4}" | wc -c)))
printf '%b%b%b%b%bxref\n0 5\n0000000000 65535 f \n%010d 00000 n \n%010d 00000 n \n%010d 00000 n \n%010d 00000 n \ntrailer\n<< /Size 5 /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n' \
  "${hdr}" "${o1}" "${o2}" "${o3}" "${o4}" "${p1}" "${p2}" "${p3}" "${p4}" "${xref}" > "${A4_INPUT}"

echo "10c. Mismatched media= options keep input page geometry when printer_attrs is NULL"
run_harness a4-media "${A4_INPUT}" "${WORKDIR}/a4-media.pdf" 2>"${WORKDIR}/log10e" ||
  { cat "${WORKDIR}/log10e" >&2; fail "a4-media mode failed"; }
assert_raster_pdf "${WORKDIR}/a4-media.pdf" 1 "${COLOR_CS}"
a4_size="$(pdfinfo "${WORKDIR}/a4-media.pdf" | awk '/^Page size:/ {printf "%d %d", $3 + 0.5, $5 + 0.5}')"
[[ "${a4_size}" == "595 842" ]] ||
  fail "a4-media.pdf: expected A4 page size (595 842 pts), got (${a4_size})"

run_harness letter-media "${A4_INPUT}" "${WORKDIR}/a4-letter-opt.pdf" 2>"${WORKDIR}/log10g" ||
  { cat "${WORKDIR}/log10g" >&2; fail "letter-media on A4 PDF failed"; }
assert_raster_pdf "${WORKDIR}/a4-letter-opt.pdf" 1 "${COLOR_CS}"
a4_letter_size="$(pdfinfo "${WORKDIR}/a4-letter-opt.pdf" | awk '/^Page size:/ {printf "%d %d", $3 + 0.5, $5 + 0.5}')"
[[ "${a4_letter_size}" == "595 842" ]] ||
  fail "a4-letter-opt.pdf: expected A4 page size (595 842 pts), got (${a4_letter_size})"

LETTER_INPUT="${WORKDIR}/letter-in.pdf"
sed 's/595.28 841.89/612.00 792.00/' "${A4_INPUT}" > "${LETTER_INPUT}"
run_harness a4-media "${LETTER_INPUT}" "${WORKDIR}/letter-a4-opt.pdf" 2>"${WORKDIR}/log10h" ||
  { cat "${WORKDIR}/log10h" >&2; fail "a4-media on Letter PDF failed"; }
assert_raster_pdf "${WORKDIR}/letter-a4-opt.pdf" 1 "${COLOR_CS}"
letter_a4_size="$(pdfinfo "${WORKDIR}/letter-a4-opt.pdf" | awk '/^Page size:/ {printf "%d %d", $3 + 0.5, $5 + 0.5}')"
[[ "${letter_a4_size}" == "612 792" ]] ||
  fail "letter-a4-opt.pdf: expected Letter page size (612 792 pts), got (${letter_a4_size})"

A4_LAND_INPUT="${WORKDIR}/a4-land-in.pdf"
sed 's/595.28 841.89/841.89 595.28/' "${A4_INPUT}" > "${A4_LAND_INPUT}"
run_harness a4-media "${A4_LAND_INPUT}" "${WORKDIR}/a4-land-opt.pdf" 2>"${WORKDIR}/log10i" ||
  { cat "${WORKDIR}/log10i" >&2; fail "a4-media on A4 landscape PDF failed"; }
assert_raster_pdf "${WORKDIR}/a4-land-opt.pdf" 1 "${COLOR_CS}"
a4_land_size="$(pdfinfo "${WORKDIR}/a4-land-opt.pdf" | awk '/^Page size:/ {printf "%d %d", $3 + 0.5, $5 + 0.5}')"
[[ "${a4_land_size}" == "842 595" ]] ||
  fail "a4-land-opt.pdf: expected A4 landscape page size (842 595 pts), got (${a4_land_size})"

echo "10d. A4 PDF without explicit media keeps A4 page size when printer_attrs is NULL"
run_harness image "${A4_INPUT}" "${WORKDIR}/a4-auto.pdf" 2>"${WORKDIR}/log10f" ||
  { cat "${WORKDIR}/log10f" >&2; fail "a4-auto mode failed"; }
assert_raster_pdf "${WORKDIR}/a4-auto.pdf" 1 "${COLOR_CS}"
a4_auto_size="$(pdfinfo "${WORKDIR}/a4-auto.pdf" | awk '/^Page size:/ {printf "%d %d", $3 + 0.5, $5 + 0.5}')"
[[ "${a4_auto_size}" == "595 842" ]] ||
  fail "a4-auto.pdf: expected A4 page size (595 842 pts), got (${a4_auto_size})"

echo "11. Invalid PDF with print-as-image=true fails cleanly without emitting fallback PDF"
printf 'not a valid pdf\n' > "${WORKDIR}/bad.pdf"
if run_harness fail "${WORKDIR}/bad.pdf" "${WORKDIR}/bad-out.pdf" 2>"${WORKDIR}/log11"; then
  fail "invalid PDF unexpectedly succeeded"
fi
[[ ! -s "${WORKDIR}/bad-out.pdf" ]] || fail "invalid PDF wrote non-empty output"

echo "PASS: all print-as-image tests passed."
