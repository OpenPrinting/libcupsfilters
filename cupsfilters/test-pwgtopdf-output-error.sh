#!/usr/bin/env bash
#
# Regression test for cfFilterPWGToPDF() output write error propagation (#487).
#
# Verifies that cfFilterPWGToPDF() returns non-zero when writing to outputfd
# fails (tested against /dev/full) and returns 0 when writing to a regular file.
#
set -euo pipefail

if [[ ! -w /dev/full ]]; then
  echo "/dev/full not available; skipping." >&2
  exit 77
fi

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

USE_ASAN=1
asan_probe="$(mktemp "${TMPDIR:-/tmp}/asan-probe.XXXXXX")"
if ! printf 'int main(void){return 0;}\n' \
       | "${CC}" ${SAN_FLAGS} -x c - -o "${asan_probe}" >/dev/null 2>&1 \
   || ! "${asan_probe}" >/dev/null 2>&1; then
  USE_ASAN=0
fi
rm -f "${asan_probe}"

if [[ ${USE_ASAN} -eq 0 ]]; then
  SAN_FLAGS=""
fi

if [[ ! -x "${LIBTOOL}" ]]; then
  echo "libtool helper not found at ${LIBTOOL}" >&2
  exit 99
fi

WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/pwgtopdf-output-err.XXXXXX")"
cleanup() {
  rm -rf "${WORKDIR}"
}
trap cleanup EXIT

INPUT_PWG="${WORKDIR}/input.pwg"
OUTPUT_PDF="${WORKDIR}/output.pdf"
HARNESS_SRC="${WORKDIR}/test-out-err.c"
HARNESS_OBJ="${WORKDIR}/test-out-err.o"
HARNESS_BIN="${WORKDIR}/test-out-err"
RUN_LOG="${WORKDIR}/run.log"

cat > "${HARNESS_SRC}" <<'EOF'
#include <cups/cups.h>
#include <cups/raster.h>
#include "cupsfilters/filter.h"
#include "cupsfilters/libcups2-private.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int write_pwg(const char *path) {
  cups_page_header_t header;
  unsigned char row[16 * 3];
  cups_raster_t *ras;
  int fd;

  memset(row, 0x20, sizeof(row));
  fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, 0644);
  if (fd < 0)
    return 1;

  ras = cupsRasterOpen(fd, CUPS_RASTER_WRITE_PWG);
  if (!ras) {
    close(fd);
    return 1;
  }

  memset(&header, 0, sizeof(header));
  header.HWResolution[0] = header.HWResolution[1] = 150;
  header.PageSize[0] = 8;
  header.PageSize[1] = 8;
  header.cupsPageSize[0] = 8.0f;
  header.cupsPageSize[1] = 8.0f;
  header.cupsImagingBBox[2] = 8.0f;
  header.cupsImagingBBox[3] = 8.0f;
  header.cupsWidth = 16;
  header.cupsHeight = 16;
  header.cupsBitsPerColor = 8;
  header.cupsBitsPerPixel = 24;
  header.cupsNumColors = 3;
  header.cupsBytesPerLine = sizeof(row);
  header.cupsColorOrder = CUPS_ORDER_CHUNKED;
  header.cupsColorSpace = CUPS_CSPACE_SRGB;

  if (!cupsRasterWriteHeader(ras, &header)) {
    cupsRasterClose(ras);
    close(fd);
    return 1;
  }
  for (unsigned y = 0; y < 16; y++) {
    if (cupsRasterWritePixels(ras, row, sizeof(row)) != sizeof(row)) {
      cupsRasterClose(ras);
      close(fd);
      return 1;
    }
  }
  cupsRasterClose(ras);
  close(fd);
  return 0;
}

int main(int argc, char **argv) {
  cf_filter_data_t data;
  cf_filter_out_format_t outformat = CF_FILTER_OUT_FORMAT_PDF;
  int infd, outfd, ret;

  if (argc != 3)
    return 2;

  if (write_pwg(argv[1]) != 0)
    return 2;

  // 1. /dev/full must fail and return non-zero
  infd = open(argv[1], O_RDONLY);
  outfd = open("/dev/full", O_WRONLY);
  if (infd < 0 || outfd < 0)
    return 2;

  memset(&data, 0, sizeof(data));
  data.copies = 1;
  data.logfunc = cfCUPSLogFunc;
  ret = cfFilterPWGToPDF(infd, outfd, 1, &data, &outformat);
  if (ret == 0) {
    fprintf(stderr, "Expected non-zero return on /dev/full write failure, got 0\n");
    return 1;
  }

  // 2. Normal output file must succeed
  infd = open(argv[1], O_RDONLY);
  outfd = open(argv[2], O_CREAT | O_TRUNC | O_WRONLY, 0644);
  if (infd < 0 || outfd < 0)
    return 2;

  memset(&data, 0, sizeof(data));
  data.copies = 1;
  data.logfunc = cfCUPSLogFunc;
  ret = cfFilterPWGToPDF(infd, outfd, 1, &data, &outformat);
  if (ret != 0) {
    fprintf(stderr, "Expected 0 return on normal output file, got %d\n", ret);
    return 1;
  }

  return 0;
}
EOF

"${CC}" -std=gnu11 -O0 -D_GNU_SOURCE ${SAN_FLAGS} \
  -I"${BUILD_ROOT}" -I"${BUILD_ROOT}/cupsfilters" ${PKG_CFLAGS} \
  -c "${HARNESS_SRC}" -o "${HARNESS_OBJ}"

"${LIBTOOL}" --mode=link --tag=CC "${CC}" ${SAN_FLAGS} \
  "${HARNESS_OBJ}" "${BUILD_ROOT}/libcupsfilters.la" ${PKG_LIBS} -lm \
  -o "${HARNESS_BIN}" >/dev/null

set +e
ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0,abort_on_error=1}" \
  "${LIBTOOL}" --mode=execute "${HARNESS_BIN}" "${INPUT_PWG}" "${OUTPUT_PDF}" \
  >"${RUN_LOG}" 2>&1
STATUS=$?
set -e

if [[ ${STATUS} -ne 0 ]] || grep -q "AddressSanitizer" "${RUN_LOG}"; then
  cat "${RUN_LOG}" >&2
  exit 1
fi

exit 0
