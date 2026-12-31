#!/usr/bin/env bash
#
# Regression test for the polarity of 1-bit pdftoraster output.
#
# pdftoraster renders gray spaces with "pdftoppm -mono", whose PBM rows have
# a set bit for black.  K, GOLD and SILVER want a set bit for ink, W, SW and
# WHITE a set bit for white, so a page that is one quarter black must come
# out with about 25% or 75% of its bits set.  CMYK is rendered from RGB and
# only sets K.  Banded output must hold all bands of a row in one line.  The
# narrow and tall cases render a page smaller than the raster page: the rest
# must be written as white, and ASan (when usable here) catches line
# converters running past the rendered rows.  With margins only the printable
# area of the page must be in the output.
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_ROOT="$(cd "${ROOT}/.." && pwd)"
LIBTOOL="${BUILD_ROOT}/libtool"
CC="${CC:-cc}"
SAN_FLAGS="${SAN_FLAGS:--fsanitize=address -fno-omit-frame-pointer}"
PKG_CFLAGS="$(pkg-config --cflags lcms2 pdfio 2>/dev/null || true)"
PKG_LIBS="$(pkg-config --libs lcms2 pdfio 2>/dev/null || true)"

if pkg-config --exists cups 2>/dev/null; then
  PKG_CFLAGS+=" $(pkg-config --cflags cups)"
  PKG_LIBS+=" $(pkg-config --libs cups)"
elif pkg-config --exists cups3 2>/dev/null; then
  PKG_CFLAGS+=" $(pkg-config --cflags cups3)"
  PKG_LIBS+=" $(pkg-config --libs cups3)"
elif command -v cups-config >/dev/null 2>&1; then
  PKG_CFLAGS+=" $(cups-config --cflags)"
  PKG_LIBS+=" $(cups-config --libs)"
fi

# The polarity check does not need ASan, so run without it where it cannot
# run (qemu-user legs) instead of skipping.
asan_probe="$(mktemp "${TMPDIR:-/tmp}/asan-probe.XXXXXX")"
if ! printf 'int main(void){return 0;}\n' \
       | "${CC}" ${SAN_FLAGS} -x c - -o "${asan_probe}" >/dev/null 2>&1 \
   || ! "${asan_probe}" >/dev/null 2>&1; then
  SAN_FLAGS=""
fi
rm -f "${asan_probe}"

if [[ ! -x "${LIBTOOL}" ]]; then
  echo "libtool helper not found at ${LIBTOOL}" >&2
  exit 99
fi

WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/pdftoraster-1bit-polarity.XXXXXX")"
cleanup() {
  rm -rf "${WORKDIR}"
}
trap cleanup EXIT

HARNESS_SRC="${WORKDIR}/run-filter.c"
HARNESS_OBJ="${WORKDIR}/run-filter.lo"
HARNESS_BIN="${WORKDIR}/run-filter"
RUN_LOG="${WORKDIR}/run.log"

cat > "${HARNESS_SRC}" <<'EOF'
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <pdfio.h>
#include <pdfio-content.h>

// Compile the production implementation with ASan even when the surrounding
// project build is not sanitized.
#include "cupsfilters/pdftoraster.c"

// 72x72 pt page with its left quarter filled black.
static bool
make_pdf(const char *path)
{
  pdfio_rect_t   box = { 0.0, 0.0, 72.0, 72.0 };
  pdfio_file_t   *pdf = pdfioFileCreate(path, NULL, &box, &box, NULL, NULL);
  pdfio_stream_t *st;

  if (!pdf || (st = pdfioFileCreatePage(pdf, pdfioDictCreate(pdf))) == NULL)
    return (false);
  pdfioContentPathRect(st, 0.0, 0.0, 18.0, 72.0);
  pdfioContentFill(st, false);
  pdfioStreamClose(st);
  return (pdfioFileClose(pdf));
}

// Fraction of set bits on the first output page, -1 on error.
static double
set_fraction(const char *pdf, const char *ras, cups_cspace_t cspace,
             unsigned width, unsigned height, unsigned colors,
             cups_order_t order, unsigned margin_x, unsigned margin_y)
{
  cups_page_header_t header, out;
  cf_filter_data_t   data;
  cups_raster_t      *r;
  unsigned char      line[64];
  unsigned long      set = 0;
  int                inputfd, outputfd, status;
  char               media[256];

  memset(&header, 0, sizeof(header));
  header.HWResolution[0] = header.HWResolution[1] = 72;
  header.PageSize[0] = width;
  header.PageSize[1] = height;
  header.cupsPageSize[0] = (float)width;
  header.cupsPageSize[1] = (float)height;
  header.cupsBitsPerColor = 1;
  header.cupsNumColors = colors;
  header.cupsBitsPerPixel = order == CUPS_ORDER_CHUNKED ? colors : 1;
  header.cupsColorOrder = order;
  header.cupsColorSpace = cspace;

  memset(&data, 0, sizeof(data));
  data.header = &header;
  data.content_type = (char *)"application/pdf";
  data.final_content_type = (char *)"application/vnd.cups-raster";
  // Without printer attributes the page size and margins come from the job
  // (hundredths of mm; 72 pt = 2540).
  snprintf(media, sizeof(media),
           "{media-size={x-dimension=%u y-dimension=%u} "
           "media-left-margin=%u media-right-margin=%u "
           "media-top-margin=%u media-bottom-margin=%u}", width * 2540 / 72,
           height * 2540 / 72, margin_x * 2540 / 72, margin_x * 2540 / 72,
           margin_y * 2540 / 72, margin_y * 2540 / 72);
  data.num_options = cupsAddOption("media-col", media, 0, &data.options);

  inputfd = open(pdf, O_RDONLY);
  outputfd = open(ras, O_CREAT | O_TRUNC | O_WRONLY, 0644);
  if (inputfd < 0 || outputfd < 0)
    return (-1.0);
  status = cfFilterPDFToRaster(inputfd, outputfd, 1, &data, NULL);
  cupsFreeOptions(data.num_options, data.options);
  close(inputfd);
  close(outputfd);
  if (status)
    return (-1.0);

  if ((inputfd = open(ras, O_RDONLY)) < 0 ||
      (r = cupsRasterOpen(inputfd, CUPS_RASTER_READ)) == NULL)
    return (-1.0);
  if (!cupsRasterReadHeader(r, &out) || out.cupsBytesPerLine > sizeof(line))
    return (-1.0);
  for (unsigned y = 0; y < out.cupsHeight; y ++)
  {
    if (!cupsRasterReadPixels(r, line, out.cupsBytesPerLine))
      return (-1.0);
    // A row of banded output holds one band per color
    if (order == CUPS_ORDER_BANDED &&
        out.cupsBytesPerLine != (out.cupsWidth + 7) / 8 * colors)
      return (-1.0);
    for (unsigned x = 0; x < out.cupsWidth * colors; x ++)
      set += (line[x / 8] >> (7 - x % 8)) & 1;
  }
  cupsRasterClose(r);
  close(inputfd);
  return ((double)set / ((double)out.cupsWidth * colors * out.cupsHeight));
}

int
main(int argc, char **argv)
{
  static const struct
  {
    cups_cspace_t cspace;
    const char    *name;
    unsigned      width, height, colors;
    double        expected;
    cups_order_t  order;
    unsigned      margin_x, margin_y;
  } tests[] =
  {
    { CUPS_CSPACE_K,     "K",         72,  72,  1, 0.25 },
    { CUPS_CSPACE_SW,    "SW",        72,  72,  1, 0.75 },
    { CUPS_CSPACE_GOLD,  "GOLD",      72,  72,  1, 0.25 },
    { CUPS_CSPACE_WHITE, "WHITE",     72,  72,  1, 0.75 },
    { CUPS_CSPACE_CMYK,  "CMYK",      72,  72,  4, 0.0625 },
    { CUPS_CSPACE_K,     "K narrow",  144, 72,  1, 0.125 },
    { CUPS_CSPACE_SW,    "SW narrow", 144, 72,  1, 0.875 },
    { CUPS_CSPACE_K,     "K tall",    72,  144, 1, 0.125 },
    { CUPS_CSPACE_W,     "W tall",    72,  144, 1, 0.875 },
    { CUPS_CSPACE_RGB,   "RGB band",  72,  144, 3, 0.875, CUPS_ORDER_BANDED },
    { CUPS_CSPACE_CMYK,  "CMYK band", 72,  72,  4, 0.0625, CUPS_ORDER_BANDED },
    { CUPS_CSPACE_K,     "K x margin", 72, 72,  1, 0.185, CUPS_ORDER_CHUNKED, 9, 0 },
    { CUPS_CSPACE_K,     "K y margin", 72, 72,  1, 0.25, CUPS_ORDER_CHUNKED, 0, 18 }
  };
  char pdf[1024], ras[1024];
  int  failed = 0;

  if (argc != 2)
    return (1);
  snprintf(pdf, sizeof(pdf), "%s/quarter.pdf", argv[1]);
  snprintf(ras, sizeof(ras), "%s/out.ras", argv[1]);
  if (!make_pdf(pdf))
    return (1);

  for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i ++)
  {
    double f = set_fraction(pdf, ras, tests[i].cspace, tests[i].width,
                            tests[i].height, tests[i].colors, tests[i].order,
                            tests[i].margin_x, tests[i].margin_y);

    printf("%-10s set=%.3f expected=%.3f\n", tests[i].name, f,
           tests[i].expected);
    if (f < tests[i].expected - 0.03 || f > tests[i].expected + 0.03)
      failed = 1;
  }
  return (failed);
}
EOF

"${LIBTOOL}" --mode=compile --tag=CC "${CC}" -std=gnu11 -O0 \
  -D_GNU_SOURCE ${SAN_FLAGS} \
  -I"${BUILD_ROOT}" -I"${BUILD_ROOT}/cupsfilters" ${PKG_CFLAGS} \
  -c "${HARNESS_SRC}" -o "${HARNESS_OBJ}" >/dev/null

"${LIBTOOL}" --mode=link --tag=CC "${CC}" ${SAN_FLAGS} "${HARNESS_OBJ}" \
  "${BUILD_ROOT}/libcupsfilters.la" ${PKG_LIBS} -lm \
  -o "${HARNESS_BIN}" >/dev/null

ASAN_OPTS="${ASAN_OPTIONS:-detect_leaks=0,abort_on_error=0}"
set +e
"${LIBTOOL}" --mode=execute env \
  DYLD_LIBRARY_PATH="${BUILD_ROOT}/.libs${DYLD_LIBRARY_PATH:+:${DYLD_LIBRARY_PATH}}" \
  ASAN_OPTIONS="${ASAN_OPTS}" \
  "${HARNESS_BIN}" "${WORKDIR}" >"${RUN_LOG}" 2>&1
STATUS=$?
set -e

cat "${RUN_LOG}"

if grep -q "AddressSanitizer" "${RUN_LOG}"; then
  echo "AddressSanitizer reported a memory error" >&2
  exit 1
fi

if [[ ${STATUS} -ne 0 ]]; then
  echo "1-bit pdftoraster output is wrong (status ${STATUS})" >&2
  exit 1
fi

exit 0
