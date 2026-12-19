#!/bin/sh
set -eu

BUILD_ROOT="${abs_top_builddir:-$(pwd)}"
SRC_ROOT="${abs_top_srcdir:-$(pwd)}"
WORKDIR=$(mktemp -d)
trap 'rm -rf "$WORKDIR"' EXIT

cat > "$WORKDIR/test_cmap_bounds.c" << 'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cupsfilters/fontembed-private.h"

static void put_u16(unsigned char *p, unsigned short v)
{
  p[0] = (unsigned char)((v >> 8) & 0xff);
  p[1] = (unsigned char)(v & 0xff);
}

static void put_u32(unsigned char *p, unsigned int v)
{
  p[0] = (unsigned char)((v >> 24) & 0xff);
  p[1] = (unsigned char)((v >> 16) & 0xff);
  p[2] = (unsigned char)((v >> 8) & 0xff);
  p[3] = (unsigned char)(v & 0xff);
}

static int write_cmap_ttf(const char *path, unsigned int subtable_offset)
{
  FILE *fp = fopen(path, "wb");
  unsigned char hdr[12 + 16 * 4];
  unsigned char head[56];
  unsigned char maxp[32];
  unsigned char glyf[4];
  unsigned char cmap[16];
  unsigned int off = sizeof(hdr);

  if (!fp)
    return -1;

  memset(hdr, 0, sizeof(hdr));
  memset(head, 0, sizeof(head));
  memset(maxp, 0, sizeof(maxp));
  memset(glyf, 0, sizeof(glyf));
  memset(cmap, 0, sizeof(cmap));

  put_u32(head + 0, 0x00010000);
  put_u32(head + 12, 0x5F0F3CF5);
  put_u16(head + 18, 1000);

  put_u32(maxp + 0, 0x00010000);
  put_u16(maxp + 4, 1);

  put_u16(cmap + 0, 0);
  put_u16(cmap + 2, 1);
  put_u16(cmap + 4, 3);
  put_u16(cmap + 6, 1);
  put_u32(cmap + 8, subtable_offset);

  put_u32(hdr + 0, 0x00010000);
  put_u16(hdr + 4, 4);

  memcpy(hdr + 12, "cmap", 4);
  put_u32(hdr + 12 + 8, off);
  put_u32(hdr + 12 + 12, sizeof(cmap));
  off += sizeof(cmap);

  memcpy(hdr + 28, "glyf", 4);
  put_u32(hdr + 28 + 8, off);
  put_u32(hdr + 28 + 12, 1);
  off += sizeof(glyf);

  memcpy(hdr + 44, "head", 4);
  put_u32(hdr + 44 + 8, off);
  put_u32(hdr + 44 + 12, 54);
  off += sizeof(head);

  memcpy(hdr + 60, "maxp", 4);
  put_u32(hdr + 60 + 8, off);
  put_u32(hdr + 60 + 12, sizeof(maxp));

  fwrite(hdr, 1, sizeof(hdr), fp);
  fwrite(cmap, 1, sizeof(cmap), fp);
  fwrite(glyf, 1, sizeof(glyf), fp);
  fwrite(head, 1, sizeof(head), fp);
  fwrite(maxp, 1, sizeof(maxp), fp);
  fclose(fp);
  return 0;
}

int main(int argc, char **argv)
{
  const char *workdir = argv[1];
  char path[512];
  _cf_fontembed_otf_file_t *otf;
  unsigned short gid;
  (void)argc;

  snprintf(path, sizeof(path), "%s/cmap_oob.ttf", workdir);
  if (write_cmap_ttf(path, 15) != 0)
  {
    fprintf(stderr, "Failed to write cmap_oob.ttf\n");
    return 1;
  }

  otf = _cfFontEmbedOTFLoad(path);
  if (!otf)
  {
    fprintf(stderr, "FAIL: _cfFontEmbedOTFLoad failed\n");
    return 1;
  }

  gid = _cfFontEmbedOTFFromUnicode(otf, 'A');
  if (gid != 0)
  {
    fprintf(stderr, "FAIL: expected fallback gid 0 for truncated cmap, got %u\n", gid);
    _cfFontEmbedOTFClose(otf);
    return 1;
  }

  _cfFontEmbedOTFClose(otf);
  printf("PASS: otf_load_cmap bounds validation\n");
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

PKG_CFLAGS=""
PKG_LIBS=""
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
   -c "$WORKDIR/test_cmap_bounds.c" -o "$WORKDIR/test_cmap_bounds.o"

"${LIBTOOL}" --mode=link --tag=CC "${CC}" ${SAN_FLAGS} \
   "$WORKDIR/test_cmap_bounds.o" "${BUILD_ROOT}/libcupsfilters.la" ${PKG_LIBS} \
   -o "$WORKDIR/test_cmap_bounds" >/dev/null

ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}" \
   "${LIBTOOL}" --mode=execute "$WORKDIR/test_cmap_bounds" "$WORKDIR"
