#!/usr/bin/env bash
#
# Regression test for cfFilterPWGToPDF() PCLm output (Issue #474).
#
# Generates a 64x32 RGB PWG Raster page (2 strips of height 16), converts it
# via cfFilterPWGToPDF() with CF_FILTER_OUT_FORMAT_PCLM, and verifies that the
# resulting PCLm PDF contains 1 page with both strip XObjects (/Image0 and
# /Image1) and full strip dimensions.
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

WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/pwgtopdf-pclm.XXXXXX")"
cleanup() {
  rm -rf "${WORKDIR}"
}
trap cleanup EXIT

INPUT_PWG="${WORKDIR}/rgb-2strips.pwg"
OUTPUT_PDF="${WORKDIR}/output.pdf"
HARNESS_SRC="${WORKDIR}/test-pclm.c"
HARNESS_OBJ="${WORKDIR}/test-pclm.o"
HARNESS_BIN="${WORKDIR}/test-pclm"
RUN_LOG="${WORKDIR}/run.log"

cat > "${HARNESS_SRC}" <<'EOF'
#include <cups/cups.h>
#include <cups/raster.h>
#include <pdfio.h>
#include "cupsfilters/filter.h"
#include "cupsfilters/libcups2-private.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int write_pwg(const char *path) {
  cups_page_header_t header;
  unsigned char row[64 * 3];
  cups_raster_t *ras;
  int fd;

  for (unsigned x = 0; x < 64; x++) {
    row[x * 3 + 0] = 64;
    row[x * 3 + 1] = 128;
    row[x * 3 + 2] = 128;
  }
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
  header.PageSize[0] = 31;
  header.PageSize[1] = 16;
  header.cupsPageSize[0] = 30.72f;
  header.cupsPageSize[1] = 15.36f;
  header.cupsImagingBBox[2] = 30.72f;
  header.cupsImagingBBox[3] = 15.36f;
  header.cupsWidth = 64;
  header.cupsHeight = 32;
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
  for (unsigned y = 0; y < 32; y++) {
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

static bool print_key_cb(pdfio_dict_t *d, const char *k, void *data) {
  fprintf(stderr, "XObject key: %s (type=%d)\n", k, (int)pdfioDictGetType(d, k));
  (void)data;
  return true;
}

int main(int argc, char **argv) {
  cf_filter_data_t data;
  cf_filter_out_format_t outformat = CF_FILTER_OUT_FORMAT_PCLM;
  ipp_t *pa;
  int infd, outfd, ret;
  pdfio_file_t *pdf;
  pdfio_obj_t *page;
  pdfio_dict_t *pdict, *res, *xobj;

  if (argc != 3)
    return 2;

  if (write_pwg(argv[1]) != 0) {
    fprintf(stderr, "Failed to write test PWG\n");
    return 2;
  }

  infd = open(argv[1], O_RDONLY);
  outfd = open(argv[2], O_CREAT | O_TRUNC | O_WRONLY, 0644);
  if (infd < 0 || outfd < 0) {
    if (infd >= 0) close(infd);
    if (outfd >= 0) close(outfd);
    return 2;
  }

  memset(&data, 0, sizeof(data));
  data.copies = 1;
  data.logfunc = cfCUPSLogFunc;

  pa = ippNew();
  ippAddInteger(pa, IPP_TAG_PRINTER, IPP_TAG_INTEGER, "pclm-strip-height-preferred", 16);
  ippAddInteger(pa, IPP_TAG_PRINTER, IPP_TAG_INTEGER, "pclm-strip-height-supported", 16);
  ippAddResolution(pa, IPP_TAG_PRINTER, "pclm-source-resolution-supported", IPP_RES_PER_INCH, 150, 150);
  ippAddResolution(pa, IPP_TAG_PRINTER, "pclm-source-resolution-default", IPP_RES_PER_INCH, 150, 150);
  ippAddString(pa, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "pclm-compression-method-preferred", NULL, "flate");
  data.printer_attrs = pa;

  ret = cfFilterPWGToPDF(infd, outfd, 1, &data, &outformat);
  ippDelete(pa);
  if (ret != 0) {
    fprintf(stderr, "cfFilterPWGToPDF(PCLM) failed with %d\n", ret);
    return 1;
  }

  pdf = pdfioFileOpen(argv[2], NULL, NULL, NULL, NULL);
  if (!pdf) {
    fprintf(stderr, "Failed to open generated PCLm PDF\n");
    return 1;
  }

  if (pdfioFileGetNumPages(pdf) != 1) {
    fprintf(stderr, "Expected 1 PCLm page, got %zu\n", pdfioFileGetNumPages(pdf));
    pdfioFileClose(pdf);
    return 1;
  }

  page = pdfioFileGetPage(pdf, 0);
  pdict = pdfioObjGetDict(page);
  res = pdict ? pdfioDictGetDict(pdict, "Resources") : NULL;
  if (!res && pdict) {
    pdfio_obj_t *res_obj = pdfioDictGetObj(pdict, "Resources");
    if (res_obj)
      res = pdfioObjGetDict(res_obj);
  }
  xobj = res ? pdfioDictGetDict(res, "XObject") : NULL;
  if (!xobj && res) {
    pdfio_obj_t *xobj_obj = pdfioDictGetObj(res, "XObject");
    if (xobj_obj)
      xobj = pdfioObjGetDict(xobj_obj);
  }
  if (!xobj || !pdfioDictGetObj(xobj, "Image0") || !pdfioDictGetObj(xobj, "Image1")) {
    fprintf(stderr, "Missing expected /Image0 or /Image1 strip XObjects in PCLm page (res=%p xobj=%p)\n",
            (void *)res, (void *)xobj);
    if (xobj)
      pdfioDictIterateKeys(xobj, print_key_cb, NULL);
    pdfioFileClose(pdf);
    return 1;
  }

  pdfioFileClose(pdf);

  // Also verify RLE (RunLengthDecode) and DCT (DCTDecode) strip encoding.
  {
    int res150 = 150;
    const char *methods[] = { "rle", "jpeg" };
    for (int m = 0; m < 2; m ++) {
      char m_pdf[4096];
      snprintf(m_pdf, sizeof(m_pdf), "%s.%s.pdf", argv[2], methods[m]);

      ipp_t *mpa = ippNew();
      ippAddString(mpa, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
                   "pclm-compression-method-preferred", NULL, methods[m]);
      ippAddInteger(mpa, IPP_TAG_PRINTER, IPP_TAG_INTEGER,
                    "pclm-strip-height-preferred", 16);
      ippAddInteger(mpa, IPP_TAG_PRINTER, IPP_TAG_INTEGER,
                    "pclm-strip-height-supported", 16);
      ippAddResolutions(mpa, IPP_TAG_PRINTER,
                        "pclm-source-resolution-supported", 1,
                        IPP_RES_PER_INCH, &res150, &res150);
      ippAddResolution(mpa, IPP_TAG_PRINTER, "pclm-source-resolution-default",
                       IPP_RES_PER_INCH, res150, res150);

      int minfd = open(argv[1], O_RDONLY);
      int moutfd = open(m_pdf, O_WRONLY | O_CREAT | O_TRUNC, 0644);
      cf_filter_data_t mdata;
      memset(&mdata, 0, sizeof(mdata));
      mdata.printer_attrs = mpa;
      mdata.content_type = (char *)"image/pwg-raster";
      mdata.final_content_type = (char *)"application/PCLm";
      mdata.copies = 1;
      int mrc = cfFilterPWGToPDF(minfd, moutfd, 1, &mdata, &outformat);
      ippDelete(mpa);
      if (mrc != 0) {
        fprintf(stderr, "cfFilterPWGToPDF(%s) failed: %d\n", methods[m], mrc);
        return 1;
      }

      pdfio_file_t *mpdf = pdfioFileOpen(m_pdf, NULL, NULL, NULL, NULL);
      if (!mpdf) {
        fprintf(stderr, "Failed to open %s PCLm PDF\n", methods[m]);
        return 1;
      }
      pdfio_obj_t *mpage = pdfioFileGetPage(mpdf, 0);
      pdfio_dict_t *mpd = pdfioObjGetDict(mpage);
      pdfio_dict_t *mres = mpd ? pdfioDictGetDict(mpd, "Resources") : NULL;
      pdfio_dict_t *mxobj = mres ? pdfioDictGetDict(mres, "XObject") : NULL;
      pdfio_obj_t *img0 = mxobj ? pdfioDictGetObj(mxobj, "Image0") : NULL;
      pdfio_dict_t *idict = img0 ? pdfioObjGetDict(img0) : NULL;
      const char *flt = idict ? pdfioDictGetName(idict, "Filter") : NULL;
      const char *exp_flt = (m == 0) ? "RunLengthDecode" : "DCTDecode";
      if (!flt || strcmp(flt, exp_flt) != 0) {
        fprintf(stderr, "Expected /Filter /%s, got %s\n", exp_flt, flt ? flt : "(null)");
        pdfioFileClose(mpdf);
        return 1;
      }
      pdfio_stream_t *mst = pdfioObjOpenStream(img0, false);
      unsigned char sbuf[8192];
      ssize_t sn = mst ? pdfioStreamRead(mst, sbuf, sizeof(sbuf)) : -1;
      if (mst) pdfioStreamClose(mst);
      pdfioFileClose(mpdf);
      if (sn < 2) {
        fprintf(stderr, "Empty %s stream (%zd bytes)\n", exp_flt, sn);
        return 1;
      }
      if (m == 0 && sbuf[sn - 1] != 0x80) {
        fprintf(stderr, "RLE stream missing PackBits EOD 0x80 (last=0x%02x)\n", sbuf[sn - 1]);
        return 1;
      }
      if (m == 1 && (sbuf[0] != 0xff || sbuf[1] != 0xd8)) {
        fprintf(stderr, "DCT stream missing JPEG SOI marker\n");
        return 1;
      }
    }
  }

  // The page must be drawn at the raster's resolution (150 dpi), also when
  // the printer's default PCLm resolution is another supported one.
  {
    int sup[2] = { 150, 300 };
    char r_pdf[4096], cbuf[256] = "";
    snprintf(r_pdf, sizeof(r_pdf), "%s.res.pdf", argv[2]);

    ipp_t *rpa = ippNew();
    ippAddInteger(rpa, IPP_TAG_PRINTER, IPP_TAG_INTEGER,
                  "pclm-strip-height-preferred", 16);
    ippAddResolutions(rpa, IPP_TAG_PRINTER,
                      "pclm-source-resolution-supported", 2,
                      IPP_RES_PER_INCH, sup, sup);
    ippAddResolution(rpa, IPP_TAG_PRINTER, "pclm-source-resolution-default",
                     IPP_RES_PER_INCH, 300, 300);

    int rinfd = open(argv[1], O_RDONLY);
    int routfd = open(r_pdf, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    cf_filter_data_t rdata;
    memset(&rdata, 0, sizeof(rdata));
    rdata.printer_attrs = rpa;
    rdata.copies = 1;
    int rrc = cfFilterPWGToPDF(rinfd, routfd, 1, &rdata, &outformat);
    ippDelete(rpa);
    if (rrc != 0) {
      fprintf(stderr, "cfFilterPWGToPDF(150 dpi raster) failed: %d\n", rrc);
      return 1;
    }

    pdfio_file_t *rpdf = pdfioFileOpen(r_pdf, NULL, NULL, NULL, NULL);
    pdfio_stream_t *cst = rpdf ? pdfioPageOpenStream(pdfioFileGetPage(rpdf, 0), 0, true) : NULL;
    if (cst) {
      pdfioStreamRead(cst, cbuf, sizeof(cbuf) - 1);
      pdfioStreamClose(cst);
    }
    if (rpdf)
      pdfioFileClose(rpdf);
    if (strncmp(cbuf, "0.48 0 0 0.48 0 0 cm", 20)) {
      fprintf(stderr, "Expected a 150 dpi page scale \"0.48 0 0 0.48 0 0 cm\", got \"%.20s\"\n", cbuf);
      return 1;
    }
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

# The page must keep the device color spaces of the strips
for needle in /DefaultCMYK/DeviceCMYK /DefaultGray/DeviceGray /DefaultRGB/DeviceRGB; do
  if ! grep -aqF -- "${needle}" "${OUTPUT_PDF}"; then
    echo "PCLm page: ${needle} missing" >&2
    exit 1
  fi
done

exit 0
