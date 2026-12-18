#!/bin/sh
set -eu

BUILD_ROOT="${abs_top_builddir:-$(pwd)}"
SRC_ROOT="${abs_top_srcdir:-$(pwd)}"
WORKDIR=$(mktemp -d)
trap 'rm -rf "$WORKDIR"' EXIT

cat > "$WORKDIR/test_dup_page.c" << 'EOF'
#include <stdio.h>
#include <pdfio.h>
#include <cupsfilters/pdf.h>

static int create_one_page_pdf(const char *path)
{
  pdfio_file_t *pdf = pdfioFileCreate(path, "1.4", NULL, NULL, NULL, NULL);
  pdfio_dict_t *pdict;
  pdfio_stream_t *st;

  if (!pdf)
    return -1;
  pdict = pdfioDictCreate(pdf);
  st = pdfioFileCreatePage(pdf, pdict);
  if (!st)
  {
    pdfioFileClose(pdf);
    return -1;
  }
  pdfioStreamClose(st);
  pdfioFileClose(pdf);
  return 0;
}

int main(int argc, char **argv)
{
  const char *workdir = argv[1];
  char ro_path[512];
  char rw_path[512];
  pdfio_file_t *ro;
  pdfio_file_t *rw;
  pdfio_dict_t *pdict;
  pdfio_stream_t *st;
  int rc;
  (void)argc;

  snprintf(ro_path, sizeof(ro_path), "%s/ro.pdf", workdir);
  snprintf(rw_path, sizeof(rw_path), "%s/rw.pdf", workdir);

  if (create_one_page_pdf(ro_path) != 0)
  {
    fprintf(stderr, "Failed to create ro.pdf\n");
    return 1;
  }

  /* Case 1: Read-only pdfio_file_t causes pdfioPageCopy() to fail */
  ro = pdfioFileOpen(ro_path, NULL, NULL, NULL, NULL);
  if (!ro)
  {
    fprintf(stderr, "Failed to open ro.pdf\n");
    return 1;
  }

  rc = cfPDFDuplicatePage((cf_pdf_t *)ro, 1, 2);
  if (rc == 0)
  {
    fprintf(stderr, "FAIL: cfPDFDuplicatePage returned 0 on read-only PDF\n");
    pdfioFileClose(ro);
    return 1;
  }

  /* Case 2: Invalid page_num == 0 must fail */
  rc = cfPDFDuplicatePage((cf_pdf_t *)ro, 0, 1);
  if (rc == 0)
  {
    fprintf(stderr, "FAIL: cfPDFDuplicatePage returned 0 for page_num=0\n");
    pdfioFileClose(ro);
    return 1;
  }
  pdfioFileClose(ro);

  /* Case 3: Writable pdfio_file_t succeeds and duplicates pages */
  rw = pdfioFileCreate(rw_path, "1.4", NULL, NULL, NULL, NULL);
  if (!rw)
  {
    fprintf(stderr, "Failed to create rw.pdf\n");
    return 1;
  }
  pdict = pdfioDictCreate(rw);
  st = pdfioFileCreatePage(rw, pdict);
  if (!st)
  {
    pdfioFileClose(rw);
    return 1;
  }
  pdfioStreamClose(st);

  rc = cfPDFDuplicatePage((cf_pdf_t *)rw, 1, 2);
  if (rc != 0 || pdfioFileGetNumPages(rw) != 3)
  {
    fprintf(stderr,
            "FAIL: cfPDFDuplicatePage on writable PDF failed (rc=%d, pages=%zu)\n",
            rc, pdfioFileGetNumPages(rw));
    pdfioFileClose(rw);
    return 1;
  }
  pdfioFileClose(rw);

  printf("PASS: cfPDFDuplicatePage error propagation\n");
  return 0;
}
EOF

LIBTOOL="${BUILD_ROOT}/libtool"
CC="${CC:-cc}"
SAN_FLAGS="${SAN_FLAGS:--fsanitize=address -fno-omit-frame-pointer}"
SYSROOT="${HOME}/cf-sysroot"
PKG_PATH="${PKG_CONFIG_PATH:-}"
if [ -d "${SYSROOT}/usr/lib/pkgconfig" ]; then
  PKG_PATH="${SYSROOT}/usr/lib/x86_64-linux-gnu/pkgconfig:${SYSROOT}/usr/lib/pkgconfig:${SYSROOT}/usr/local/lib/pkgconfig:${PKG_PATH}"
fi

PKG_CFLAGS="$(PKG_CONFIG_PATH="${PKG_PATH}" pkg-config --cflags pdfio 2>/dev/null || true)"
PKG_LIBS="$(PKG_CONFIG_PATH="${PKG_PATH}" pkg-config --libs pdfio 2>/dev/null || echo "-lpdfio")"

if PKG_CONFIG_PATH="${PKG_PATH}" pkg-config --exists cups 2>/dev/null; then
  PKG_CFLAGS="${PKG_CFLAGS} $(PKG_CONFIG_PATH="${PKG_PATH}" pkg-config --cflags cups)"
  PKG_LIBS="${PKG_LIBS} $(PKG_CONFIG_PATH="${PKG_PATH}" pkg-config --libs cups)"
elif PKG_CONFIG_PATH="${PKG_PATH}" pkg-config --exists cups3 2>/dev/null; then
  PKG_CFLAGS="${PKG_CFLAGS} $(PKG_CONFIG_PATH="${PKG_PATH}" pkg-config --cflags cups3)"
  PKG_LIBS="${PKG_LIBS} $(PKG_CONFIG_PATH="${PKG_PATH}" pkg-config --libs cups3)"
elif command -v "${SYSROOT}/usr/bin/cups-config" >/dev/null 2>&1; then
  PKG_CFLAGS="${PKG_CFLAGS} $("${SYSROOT}/usr/bin/cups-config" --cflags)"
  PKG_LIBS="${PKG_LIBS} $("${SYSROOT}/usr/bin/cups-config" --ldflags --libs)"
elif command -v cups-config >/dev/null 2>&1; then
  PKG_CFLAGS="${PKG_CFLAGS} $(cups-config --cflags)"
  PKG_LIBS="${PKG_LIBS} $(cups-config --ldflags --libs)"
fi

if ! grep -q -- '-fsanitize=address' "${BUILD_ROOT}/Makefile" 2>/dev/null; then
  SAN_FLAGS=""
fi

"${CC}" -Wall -Wextra ${SAN_FLAGS} -I"${SRC_ROOT}" -I"${BUILD_ROOT}" ${PKG_CFLAGS} \
   -c "$WORKDIR/test_dup_page.c" -o "$WORKDIR/test_dup_page.o"

"${LIBTOOL}" --mode=link --tag=CC "${CC}" ${SAN_FLAGS} \
   "$WORKDIR/test_dup_page.o" "${BUILD_ROOT}/libcupsfilters.la" ${PKG_LIBS} \
   -o "$WORKDIR/test_dup_page" >/dev/null

ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}" \
   "${LIBTOOL}" --mode=execute "$WORKDIR/test_dup_page" "$WORKDIR"
