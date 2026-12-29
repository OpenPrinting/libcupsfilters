#!/usr/bin/env bash
#
# Regression test for pdftopdf merge_resources() during form flattening (#481).
#
# Generates a minimal 1-page AcroForm PDF with an indirect /AP /N /Resources
# dictionary (/Font /F1) and /AcroForm /DR (/Font /F2), runs cfFilterPDFToPDF(),
# and verifies both fonts are preserved in the flattened page's /Resources/Font
# and the drawing commands of the appearance stream in the flattened content.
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

WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/pdftopdf-merge-resources.XXXXXX")"
cleanup() {
  rm -rf "${WORKDIR}"
}
trap cleanup EXIT

INPUT_PDF="${WORKDIR}/input.pdf"
OUTPUT_PDF="${WORKDIR}/output.pdf"
HARNESS_SRC="${WORKDIR}/test-merge.c"
HARNESS_OBJ="${WORKDIR}/test-merge.o"
HARNESS_BIN="${WORKDIR}/test-merge"
RUN_LOG="${WORKDIR}/run.log"

cat > "${HARNESS_SRC}" <<'EOF'
#include <cups/cups.h>
#include <pdfio.h>
#include "cupsfilters/filter.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void write_form_pdf(const char *path) {
  FILE *f = fopen(path, "wb");
  const char *objs[] = {
    "1 0 obj\n<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [ 4 0 R ] /DR << /Font << /F2 5 0 R >> >> >> >>\nendobj\n",
    "2 0 obj\n<< /Type /Pages /Kids [ 3 0 R ] /Count 1 >>\nendobj\n",
    "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 612 792 ] /Annots [ 4 0 R ] >>\nendobj\n",
    "4 0 obj\n<< /Type /Annot /Subtype /Widget /FT /Tx /T (f1) /Rect [ 0 0 100 20 ] /F 4 /AP << /N 6 0 R >> >>\nendobj\n",
    "5 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>\nendobj\n",
    "6 0 obj\n<< /Type /XObject /Subtype /Form /BBox [ 0 0 100 20 ] /Resources 7 0 R /Length 16 >>\nstream\n0 0 100 20 re f\n\nendstream\nendobj\n",
    "7 0 obj\n<< /Font << /F1 5 0 R >> >>\nendobj\n"
  };
  long offsets[7];
  fprintf(f, "%%PDF-1.7\n");
  for (int i = 0; i < 7; i++) {
    offsets[i] = ftell(f);
    fputs(objs[i], f);
  }
  long xref_pos = ftell(f);
  fprintf(f, "xref\n0 8\n0000000000 65535 f \n");
  for (int i = 0; i < 7; i++) {
    fprintf(f, "%010ld 00000 n \n", offsets[i]);
  }
  fprintf(f, "trailer\n<< /Size 8 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n", xref_pos);
  fclose(f);
}

static void write_inline_img_pdf(const char *path) {
  FILE *f = fopen(path, "wb");
  const char *s1 = "BT /F1 12 Tf 72 720 Td (Page 1) Tj ET\n";
  const char *s2 = "BT /F1 12 Tf 72 720 Td (Page 2) Tj ET\nBI\n/W 4 /H 1 /CS /RGB /BPC 8\nID\n /F1 /F1 /F1\nEI\n";
  char obj4[512], obj6[512];
  snprintf(obj4, sizeof(obj4), "4 0 obj\n<< /Length %zu >>\nstream\n%s\nendstream\nendobj\n", strlen(s1), s1);
  snprintf(obj6, sizeof(obj6), "6 0 obj\n<< /Length %zu >>\nstream\n%s\nendstream\nendobj\n", strlen(s2), s2);
  const char *objs[] = {
    "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n",
    "2 0 obj\n<< /Type /Pages /Kids [ 3 0 R 5 0 R ] /Count 2 >>\nendobj\n",
    "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 612 792 ] /Resources << /Font << /F1 7 0 R >> >> /Contents 4 0 R >>\nendobj\n",
    obj4,
    "5 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 612 792 ] /Resources << /Font << /F1 8 0 R >> >> /Contents 6 0 R >>\nendobj\n",
    obj6,
    "7 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>\nendobj\n",
    "8 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Courier >>\nendobj\n"
  };
  long offsets[8];
  fprintf(f, "%%PDF-1.4\n");
  for (int i = 0; i < 8; i++) {
    offsets[i] = ftell(f);
    fputs(objs[i], f);
  }
  long xref = ftell(f);
  fprintf(f, "xref\n0 9\n0000000000 65535 f \n");
  for (int i = 0; i < 8; i++)
    fprintf(f, "%010ld 00000 n \n", offsets[i]);
  fprintf(f, "trailer\n<< /Size 9 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n", xref);
  fclose(f);
}

/* Form with /NeedAppearances: a check box, a text field without value, and a
 * text field with type and value in its parent and the font in the form.
 */
static void write_fields_pdf(const char *path) {
  FILE *f = fopen(path, "wb");
  const char *objs[] = {
    "1 0 obj\n<< /Type /Catalog /Pages 2 0 R /AcroForm << /NeedAppearances true /DA (/F1 12 Tf 0 g) /DR << /Font << /F1 10 0 R >> >> /Fields [ 4 0 R 5 0 R 6 0 R ] >> >>\nendobj\n",
    "2 0 obj\n<< /Type /Pages /Kids [ 3 0 R ] /Count 1 >>\nendobj\n",
    "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 612 792 ] /Annots [ 4 0 R 5 0 R 7 0 R ] >>\nendobj\n",
    "4 0 obj\n<< /Type /Annot /Subtype /Widget /FT /Btn /T (check) /V /Yes /AS /Yes /Rect [ 0 0 20 20 ] /F 4 /AP << /N << /Yes 8 0 R >> >> >>\nendobj\n",
    "5 0 obj\n<< /Type /Annot /Subtype /Widget /FT /Tx /T (empty) /Rect [ 0 30 100 50 ] /F 4 /AP << /N 9 0 R >> >>\nendobj\n",
    "6 0 obj\n<< /FT /Tx /T (parent) /V (Inherited) /Kids [ 7 0 R ] >>\nendobj\n",
    "7 0 obj\n<< /Type /Annot /Subtype /Widget /Parent 6 0 R /Rect [ 0 60 100 80 ] /F 4 >>\nendobj\n",
    "8 0 obj\n<< /Type /XObject /Subtype /Form /BBox [ 0 0 20 20 ] /Length 15 >>\nstream\n0 0 20 20 re f\n\nendstream\nendobj\n",
    "9 0 obj\n<< /Type /XObject /Subtype /Form /BBox [ 0 0 100 20 ] /Length 16 >>\nstream\n0 0 100 20 re S\n\nendstream\nendobj\n",
    "10 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>\nendobj\n"
  };
  long offsets[10];
  fprintf(f, "%%PDF-1.7\n");
  for (int i = 0; i < 10; i++) {
    offsets[i] = ftell(f);
    fputs(objs[i], f);
  }
  long xref = ftell(f);
  fprintf(f, "xref\n0 11\n0000000000 65535 f \n");
  for (int i = 0; i < 10; i++)
    fprintf(f, "%010ld 00000 n \n", offsets[i]);
  fprintf(f, "trailer\n<< /Size 11 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n", xref);
  fclose(f);
}

/* Is there an appearance with these drawing commands on the page? */
static int has_appearance(pdfio_obj_t *page, const char *commands) {
  pdfio_dict_t *res = pdfioDictGetDict(pdfioObjGetDict(page), "Resources");
  pdfio_dict_t *xobj = pdfioDictGetDict(res, "XObject");
  for (size_t i = 0; i < pdfioDictGetNumPairs(xobj); i++) {
    pdfio_stream_t *st = pdfioObjOpenStream(pdfioDictGetObj(xobj, pdfioDictGetKey(xobj, i)), true);
    char buf[1024];
    ssize_t n = st ? pdfioStreamRead(st, buf, sizeof(buf) - 1) : 0;
    pdfioStreamClose(st);
    buf[n > 0 ? n : 0] = '\0';
    if (strstr(buf, commands))
      return 1;
  }
  fprintf(stderr, "Missing appearance on the page: %s\n", commands);
  return 0;
}

int main(int argc, char **argv) {
  cf_filter_data_t data;
  int infd, outfd, ret;
  pdfio_file_t *pdf;
  pdfio_obj_t *page;
  pdfio_dict_t *pdict, *res, *font;
  pdfio_stream_t *st;
  char appearance[256];
  ssize_t bytes;

  if (argc < 3)
    return 2;

  write_form_pdf(argv[1]);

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

  ret = cfFilterPDFToPDF(infd, outfd, 1, &data, NULL);
  if (ret != 0) {
    fprintf(stderr, "cfFilterPDFToPDF failed with %d\n", ret);
    return 1;
  }

  pdf = pdfioFileOpen(argv[2], NULL, NULL, NULL, NULL);
  if (!pdf) {
    fprintf(stderr, "Failed to open output PDF\n");
    return 1;
  }

  page = pdfioFileGetPage(pdf, 0);
  pdict = pdfioObjGetDict(page);
  res = pdict ? pdfioDictGetDict(pdict, "Resources") : NULL;
  font = res ? pdfioDictGetDict(res, "Font") : NULL;
  if (!font || !pdfioDictGetObj(font, "F1") || !pdfioDictGetObj(font, "F2")) {
    fprintf(stderr, "Missing expected /F1 or /F2 in output page /Resources/Font (font=%p)\n", (void *)font);
    pdfioFileClose(pdf);
    return 1;
  }

  st = pdfioObjOpenStream(pdfioDictGetObj(pdfioDictGetDict(res, "XObject"), "Fxo1"), true);
  bytes = st ? pdfioStreamRead(st, appearance, sizeof(appearance) - 1) : -1;
  appearance[bytes > 0 ? bytes : 0] = '\0';
  if (strncmp(appearance, "0 0 100 20 re f", 15)) {
    fprintf(stderr, "Appearance stream was not copied correctly: \"%s\"\n", appearance);
    pdfioStreamClose(st);
    pdfioFileClose(pdf);
    return 1;
  }
  pdfioStreamClose(st);

  pdfioFileClose(pdf);

  /* Case 2 (#520): Inline image payload containing /F1 must not be rewritten
   * during 2-up resource-name remapping.
   */
  if (argc >= 5) {
    char content[8192];
    size_t clen = 0;
    write_inline_img_pdf(argv[3]);
    infd = open(argv[3], O_RDONLY);
    outfd = open(argv[4], O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (infd < 0 || outfd < 0)
      return 2;
    memset(&data, 0, sizeof(data));
    data.copies = 1;
    data.num_options = cupsAddOption("number-up", "2", data.num_options, &data.options);
    ret = cfFilterPDFToPDF(infd, outfd, 1, &data, NULL);
    cupsFreeOptions(data.num_options, data.options);
    if (ret != 0) {
      fprintf(stderr, "cfFilterPDFToPDF(number-up=2) failed with %d\n", ret);
      return 1;
    }
    pdf = pdfioFileOpen(argv[4], NULL, NULL, NULL, NULL);
    if (!pdf)
      return 1;
    page = pdfioFileGetPage(pdf, 0);
    for (size_t si = 0; si < pdfioPageGetNumStreams(page); si++) {
      pdfio_stream_t *st = pdfioPageOpenStream(page, si, true);
      ssize_t n;
      while ((n = pdfioStreamRead(st, content + clen, sizeof(content) - 1 - clen)) > 0)
        clen += (size_t)n;
      pdfioStreamClose(st);
    }
    content[clen] = '\0';
    pdfioFileClose(pdf);
    if (!strstr(content, "ID\n /F1 /F1 /F1\nEI")) {
      fprintf(stderr, "Inline image payload was corrupted during resource remapping:\n%s\n", content);
      return 1;
    }
  }

  /* Case 3: No form field must get lost with /NeedAppearances */
  if (argc >= 7) {
    int found;
    write_fields_pdf(argv[5]);
    infd = open(argv[5], O_RDONLY);
    outfd = open(argv[6], O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (infd < 0 || outfd < 0)
      return 2;
    memset(&data, 0, sizeof(data));
    data.copies = 1;
    data.logfunc = cfCUPSLogFunc;
    ret = cfFilterPDFToPDF(infd, outfd, 1, &data, NULL);
    if (ret != 0) {
      fprintf(stderr, "cfFilterPDFToPDF(form fields) failed with %d\n", ret);
      return 1;
    }
    pdf = pdfioFileOpen(argv[6], NULL, NULL, NULL, NULL);
    if (!pdf)
      return 1;
    page = pdfioFileGetPage(pdf, 0);
    found = has_appearance(page, "0 0 20 20 re f") +
            has_appearance(page, "0 0 100 20 re S") +
            has_appearance(page, "(Inherited) Tj");
    pdfioFileClose(pdf);
    if (found != 3)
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
  "${LIBTOOL}" --mode=execute "${HARNESS_BIN}" "${INPUT_PDF}" "${OUTPUT_PDF}" "${WORKDIR}/inline_in.pdf" "${WORKDIR}/inline_out.pdf" \
  "${WORKDIR}/fields_in.pdf" "${WORKDIR}/fields_out.pdf" \
  >"${RUN_LOG}" 2>&1
STATUS=$?
set -e

if [[ ${STATUS} -ne 0 ]] || grep -q "AddressSanitizer" "${RUN_LOG}"; then
  cat "${RUN_LOG}" >&2
  exit 1
fi

exit 0
