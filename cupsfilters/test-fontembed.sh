#!/bin/sh
set -eu

BUILD_ROOT="${abs_top_builddir:-$(pwd)}"
SRC_ROOT="${abs_top_srcdir:-$(pwd)}"
WORKDIR=$(mktemp -d)
trap 'rm -rf "$WORKDIR"' EXIT

cat > "$WORKDIR/test_fontembed.c" << 'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cupsfilters/fontembed-private.h"

static void dummy_out(const char *buf, int len, void *ctx)
{
  (void)buf;
  (void)len;
  (void)ctx;
}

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

static int test_cmap_bounds(const char *workdir)
{
  char path[512];
  FILE *fp;
  unsigned char hdr[12 + 16 * 4];
  unsigned char head[56];
  unsigned char maxp[32];
  unsigned char glyf[4];
  unsigned char cmap[16];
  unsigned int off = sizeof(hdr);
  _cf_fontembed_otf_file_t *otf;
  unsigned short gid;

  snprintf(path, sizeof(path), "%s/cmap_oob.ttf", workdir);
  fp = fopen(path, "wb");
  if (!fp)
    return 1;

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
  put_u32(cmap + 8, 15); /* offset=15 inside 16-byte cmap -> header OOB if unchecked */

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

  otf = _cfFontEmbedOTFLoad(path);
  if (!otf)
  {
    fprintf(stderr, "FAIL[cmap_bounds]: _cfFontEmbedOTFLoad failed\n");
    return 1;
  }

  gid = _cfFontEmbedOTFFromUnicode(otf, 'A');
  _cfFontEmbedOTFClose(otf);
  if (gid != 0)
  {
    fprintf(stderr, "FAIL[cmap_bounds]: expected fallback gid 0, got %u\n", gid);
    return 1;
  }
  return 0;
}

static int test_post_length(const char *workdir)
{
  char path[512];
  FILE *fp;
  unsigned char hdr[12 + 16 * 7];
  unsigned char head[56];
  unsigned char hhea[36];
  unsigned char hmtx[4];
  unsigned char maxp[32];
  unsigned char name[8];
  unsigned char post[4];
  unsigned char glyf[4];
  unsigned int off = sizeof(hdr);
  _cf_fontembed_otf_file_t *otf;
  _cf_fontembed_fontfile_t *ff;
  _cf_fontembed_emb_params_t *emb;
  int rc;

  snprintf(path, sizeof(path), "%s/post_short.ttf", workdir);
  fp = fopen(path, "wb");
  if (!fp)
    return 1;

  memset(hdr, 0, sizeof(hdr));
  memset(head, 0, sizeof(head));
  memset(hhea, 0, sizeof(hhea));
  memset(hmtx, 0, sizeof(hmtx));
  memset(maxp, 0, sizeof(maxp));
  memset(name, 0, sizeof(name));
  memset(post, 0, sizeof(post));
  memset(glyf, 0, sizeof(glyf));

  put_u32(head + 0, 0x00010000);
  put_u32(head + 12, 0x5F0F3CF5);
  put_u16(head + 18, 1000);

  put_u32(hhea + 0, 0x00010000);
  put_u16(hhea + 34, 1);

  put_u16(hmtx + 0, 500);

  put_u32(maxp + 0, 0x00010000);
  put_u16(maxp + 4, 1);

  put_u16(name + 4, 6);
  put_u32(post + 0, 0x00030000);

  put_u32(hdr + 0, 0x00010000);
  put_u16(hdr + 4, 7);

  memcpy(hdr + 12, "glyf", 4);
  put_u32(hdr + 12 + 8, off);
  put_u32(hdr + 12 + 12, 1);
  off += sizeof(glyf);

  memcpy(hdr + 28, "head", 4);
  put_u32(hdr + 28 + 8, off);
  put_u32(hdr + 28 + 12, 54);
  off += sizeof(head);

  memcpy(hdr + 44, "hhea", 4);
  put_u32(hdr + 44 + 8, off);
  put_u32(hdr + 44 + 12, sizeof(hhea));
  off += sizeof(hhea);

  memcpy(hdr + 60, "hmtx", 4);
  put_u32(hdr + 60 + 8, off);
  put_u32(hdr + 60 + 12, sizeof(hmtx));
  off += sizeof(hmtx);

  memcpy(hdr + 76, "maxp", 4);
  put_u32(hdr + 76 + 8, off);
  put_u32(hdr + 76 + 12, sizeof(maxp));
  off += sizeof(maxp);

  memcpy(hdr + 92, "name", 4);
  put_u32(hdr + 92 + 8, off);
  put_u32(hdr + 92 + 12, 7);
  off += sizeof(name);

  memcpy(hdr + 108, "post", 4);
  put_u32(hdr + 108 + 8, off);
  put_u32(hdr + 108 + 12, sizeof(post));

  fwrite(hdr, 1, sizeof(hdr), fp);
  fwrite(glyf, 1, sizeof(glyf), fp);
  fwrite(head, 1, sizeof(head), fp);
  fwrite(hhea, 1, sizeof(hhea), fp);
  fwrite(hmtx, 1, sizeof(hmtx), fp);
  fwrite(maxp, 1, sizeof(maxp), fp);
  fwrite(name, 1, sizeof(name), fp);
  fwrite(post, 1, sizeof(post), fp);
  fclose(fp);

  otf = _cfFontEmbedOTFLoad(path);
  if (!otf)
  {
    fprintf(stderr, "FAIL[post_length]: _cfFontEmbedOTFLoad failed\n");
    return 1;
  }

  ff = _cfFontEmbedFontFileOpenSFNT(otf);
  emb = _cfFontEmbedEmbNew(ff, _CF_FONTEMBED_EMB_DEST_PS, 0);
  if (!emb)
  {
    fprintf(stderr, "FAIL[post_length]: _cfFontEmbedEmbNew failed\n");
    _cfFontEmbedFontFileClose(ff);
    return 1;
  }

  rc = _cfFontEmbedEmbEmbed(emb, dummy_out, NULL);
  _cfFontEmbedEmbClose(emb);
  if (rc >= 0)
  {
    fprintf(stderr, "FAIL[post_length]: expected negative rc, got %d\n", rc);
    return 1;
  }
  return 0;
}

static int test_zero_hmetrics(const char *workdir)
{
  char path[512];
  FILE *fp;
  unsigned char hdr[12 + 16 * 7];
  unsigned char head[56];
  unsigned char hhea[36];
  unsigned char hmtx[4];
  unsigned char loca[4];
  unsigned char maxp[32];
  unsigned char name[8];
  unsigned char glyf[4];
  unsigned int off = sizeof(hdr);
  _cf_fontembed_otf_file_t *otf;
  int width;

  snprintf(path, sizeof(path), "%s/zero_hmetrics.ttf", workdir);
  fp = fopen(path, "wb");
  if (!fp)
    return 1;

  memset(hdr, 0, sizeof(hdr));
  memset(head, 0, sizeof(head));
  memset(hhea, 0, sizeof(hhea));
  memset(hmtx, 0, sizeof(hmtx));
  memset(loca, 0, sizeof(loca));
  memset(maxp, 0, sizeof(maxp));
  memset(name, 0, sizeof(name));
  memset(glyf, 0, sizeof(glyf));

  put_u32(head + 0, 0x00010000);
  put_u32(head + 12, 0x5F0F3CF5);
  put_u16(head + 18, 1000);

  put_u32(hhea + 0, 0x00010000);
  put_u16(hhea + 34, 0); /* numberOfHMetrics == 0 */

  put_u32(maxp + 0, 0x00010000);
  put_u16(maxp + 4, 1);

  put_u16(name + 4, 6);

  put_u32(hdr + 0, 0x00010000);
  put_u16(hdr + 4, 7);

  memcpy(hdr + 12, "glyf", 4);
  put_u32(hdr + 12 + 8, off);
  put_u32(hdr + 12 + 12, 1);
  off += sizeof(glyf);

  memcpy(hdr + 28, "head", 4);
  put_u32(hdr + 28 + 8, off);
  put_u32(hdr + 28 + 12, 54);
  off += sizeof(head);

  memcpy(hdr + 44, "hhea", 4);
  put_u32(hdr + 44 + 8, off);
  put_u32(hdr + 44 + 12, sizeof(hhea));
  off += sizeof(hhea);

  memcpy(hdr + 60, "hmtx", 4);
  put_u32(hdr + 60 + 8, off);
  put_u32(hdr + 60 + 12, 2); /* 0*2 + 1*2 */
  off += sizeof(hmtx);

  memcpy(hdr + 76, "loca", 4);
  put_u32(hdr + 76 + 8, off);
  put_u32(hdr + 76 + 12, sizeof(loca));
  off += sizeof(loca);

  memcpy(hdr + 92, "maxp", 4);
  put_u32(hdr + 92 + 8, off);
  put_u32(hdr + 92 + 12, sizeof(maxp));
  off += sizeof(maxp);

  memcpy(hdr + 108, "name", 4);
  put_u32(hdr + 108 + 8, off);
  put_u32(hdr + 108 + 12, 7);

  fwrite(hdr, 1, sizeof(hdr), fp);
  fwrite(glyf, 1, sizeof(glyf), fp);
  fwrite(head, 1, sizeof(head), fp);
  fwrite(hhea, 1, sizeof(hhea), fp);
  fwrite(hmtx, 1, sizeof(hmtx), fp);
  fwrite(loca, 1, sizeof(loca), fp);
  fwrite(maxp, 1, sizeof(maxp), fp);
  fwrite(name, 1, sizeof(name), fp);
  fclose(fp);

  otf = _cfFontEmbedOTFLoad(path);
  if (!otf)
  {
    fprintf(stderr, "FAIL[zero_hmetrics]: _cfFontEmbedOTFLoad failed\n");
    return 1;
  }

  width = _cfFontEmbedOTFGetWidth(otf, 0);
  _cfFontEmbedOTFClose(otf);
  if (width != -1)
  {
    fprintf(stderr, "FAIL[zero_hmetrics]: expected -1, got %d\n", width);
    return 1;
  }
  return 0;
}

static int test_zero_upem(const char *workdir)
{
  char path[512];
  FILE *fp;
  unsigned char hdr[12 + 16 * 3];
  unsigned char head[56];
  unsigned char maxp[32];
  unsigned char glyf[4];
  unsigned int off = sizeof(hdr);
  _cf_fontembed_otf_file_t *otf;

  snprintf(path, sizeof(path), "%s/zero_upem.ttf", workdir);
  fp = fopen(path, "wb");
  if (!fp)
    return 1;

  memset(hdr, 0, sizeof(hdr));
  memset(head, 0, sizeof(head));
  memset(maxp, 0, sizeof(maxp));
  memset(glyf, 0, sizeof(glyf));

  put_u32(head + 0, 0x00010000);
  put_u32(head + 12, 0x5F0F3CF5);
  put_u16(head + 18, 0); /* unitsPerEm == 0 */

  put_u32(maxp + 0, 0x00010000);
  put_u16(maxp + 4, 1);

  put_u32(hdr + 0, 0x00010000);
  put_u16(hdr + 4, 3);

  memcpy(hdr + 12, "glyf", 4);
  put_u32(hdr + 12 + 8, off);
  put_u32(hdr + 12 + 12, 1);
  off += sizeof(glyf);

  memcpy(hdr + 28, "head", 4);
  put_u32(hdr + 28 + 8, off);
  put_u32(hdr + 28 + 12, 54);
  off += sizeof(head);

  memcpy(hdr + 44, "maxp", 4);
  put_u32(hdr + 44 + 8, off);
  put_u32(hdr + 44 + 12, sizeof(maxp));

  fwrite(hdr, 1, sizeof(hdr), fp);
  fwrite(glyf, 1, sizeof(glyf), fp);
  fwrite(head, 1, sizeof(head), fp);
  fwrite(maxp, 1, sizeof(maxp), fp);
  fclose(fp);

  otf = _cfFontEmbedOTFLoad(path);
  if (otf != NULL)
  {
    fprintf(stderr, "FAIL[zero_upem]: accepted unitsPerEm == 0\n");
    _cfFontEmbedOTFClose(otf);
    return 1;
  }
  return 0;
}

int main(int argc, char **argv)
{
  const char *workdir = argv[1];
  (void)argc;

  if (test_cmap_bounds(workdir) != 0)
    return 1;
  if (test_post_length(workdir) != 0)
    return 1;
  if (test_zero_hmetrics(workdir) != 0)
    return 1;
  if (test_zero_upem(workdir) != 0)
    return 1;

  printf("PASS: consolidated fontembed regression tests (4 cases)\n");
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
   -c "$WORKDIR/test_fontembed.c" -o "$WORKDIR/test_fontembed.o"

"${LIBTOOL}" --mode=link --tag=CC "${CC}" ${SAN_FLAGS} \
   "$WORKDIR/test_fontembed.o" "${BUILD_ROOT}/libcupsfilters.la" ${PKG_LIBS} \
   -o "$WORKDIR/test_fontembed" >/dev/null

ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}" \
   "${LIBTOOL}" --mode=execute "$WORKDIR/test_fontembed" "$WORKDIR"
