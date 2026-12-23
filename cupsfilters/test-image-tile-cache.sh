#!/bin/sh
set -eu

BUILD_ROOT="${abs_top_builddir:-$(pwd)}"
SRC_ROOT="${abs_top_srcdir:-$(pwd)}"
WORKDIR=$(mktemp -d)
trap 'rm -rf "$WORKDIR"' EXIT

cat > "$WORKDIR/test_tile_cache.c" << 'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include <cupsfilters/image.h>
#include "cupsfilters/image-private.h"

static void write_u32_be(unsigned char *p, unsigned int v)
{
  p[0] = (unsigned char)((v >> 24) & 0xff);
  p[1] = (unsigned char)((v >> 16) & 0xff);
  p[2] = (unsigned char)((v >> 8) & 0xff);
  p[3] = (unsigned char)(v & 0xff);
}

static void write_chunk(FILE *fp, const char tag[4],
                        const unsigned char *data, size_t len)
{
  unsigned char len_be[4], crc_be[4];
  uLong crc;

  write_u32_be(len_be, (unsigned int)len);
  fwrite(len_be, 1, 4, fp);
  fwrite(tag, 1, 4, fp);
  if (len > 0)
    fwrite(data, 1, len, fp);

  crc = crc32(0L, Z_NULL, 0);
  crc = crc32(crc, (const Bytef *)tag, 4);
  if (len > 0)
    crc = crc32(crc, (const Bytef *)data, (uInt)len);
  write_u32_be(crc_be, (unsigned int)crc);
  fwrite(crc_be, 1, 4, fp);
}

static int create_test_png(const char *path, int w, int h)
{
  FILE *fp = fopen(path, "wb");
  unsigned char ihdr[13];
  size_t raw_len = (size_t)(w + 1) * (size_t)h;
  unsigned char *raw = calloc(raw_len, 1);
  uLongf comp_len = compressBound((uLong)raw_len);
  unsigned char *comp = malloc(comp_len);

  if (!fp || !raw || !comp)
  {
    if (fp) fclose(fp);
    free(raw);
    free(comp);
    return -1;
  }

  if (compress(comp, &comp_len, raw, (uLong)raw_len) != Z_OK)
  {
    fclose(fp);
    free(raw);
    free(comp);
    return -1;
  }

  fwrite("\x89PNG\r\n\x1a\n", 1, 8, fp);
  write_u32_be(ihdr, (unsigned int)w);
  write_u32_be(ihdr + 4, (unsigned int)h);
  ihdr[8] = 8;
  ihdr[9] = 0;
  ihdr[10] = 0;
  ihdr[11] = 0;
  ihdr[12] = 0;
  write_chunk(fp, "IHDR", ihdr, sizeof(ihdr));
  write_chunk(fp, "IDAT", comp, (size_t)comp_len);
  write_chunk(fp, "IEND", NULL, 0);

  fclose(fp);
  free(raw);
  free(comp);
  return 0;
}

/* Every cached tile must be reachable from img->first, or
   cfImageClose() cannot free it */
static int check_tile_list(cf_image_t *img, const char *what)
{
  cf_ic_t *ic, *prev = NULL;
  unsigned count = 0;

  for (ic = img->first; ic != NULL && count <= img->num_ics; ic = ic->next)
  {
    if (ic->prev != prev)
      break;
    prev = ic;
    count ++;
  }

  if (ic != NULL || prev != img->last || count != img->num_ics)
  {
    fprintf(stderr,
            "FAIL: %s: tile cache list reaches %u of %u tiles "
            "(first=%p, last=%p)\n",
            what, count, img->num_ics, (void *)img->first,
            (void *)img->last);
    return -1;
  }

  return 0;
}

int main(int argc, char **argv)
{
  const char *workdir = argv[1];
  (void)argc;
  char png_path[512];
  char bad_tmp[512];
  int w = 4096, h = 512;
  unsigned char *row;
  unsigned char *out;
  cf_image_t *img;
  int rc;

  snprintf(png_path, sizeof(png_path), "%s/test.png", workdir);
  snprintf(bad_tmp, sizeof(bad_tmp), "%s/missing_tmp_dir", workdir);

  if (create_test_png(png_path, w, h) != 0)
  {
    fprintf(stderr, "Failed to create test PNG\n");
    return 1;
  }

  row = malloc((size_t)w);
  out = malloc((size_t)w);
  if (!row || !out)
    return 1;
  memset(row, 0xA5, (size_t)w);

  /* Case 1: Cache-file creation fails during tile eviction */
  setenv("RIP_MAX_CACHE", "1", 1);
  setenv("TMPDIR", bad_tmp, 1);

  img = cfImageOpen(png_path, CF_IMAGE_WHITE, CF_IMAGE_WHITE, 100, 0, NULL);
  if (!img)
  {
    fprintf(stderr, "cfImageOpen failed\n");
    free(row);
    free(out);
    return 1;
  }

  if (_cfImagePutRow(img, 0, 0, w, row) != 0)
  {
    fprintf(stderr, "FAIL: initial _cfImagePutRow failed\n");
    cfImageClose(img);
    free(row);
    free(out);
    return 1;
  }

  /* Row 256 requires evicting dirty tile (0,0), which must fail */
  if (_cfImagePutRow(img, 0, 256, w, row) == 0)
  {
    fprintf(stderr, "FAIL: _cfImagePutRow succeeded despite swap creation failure\n");
    cfImageClose(img);
    free(row);
    free(out);
    return 1;
  }

  /* Dirty tile (0,0) must still be preserved in memory */
  memset(out, 0, (size_t)w);
  rc = cfImageGetRow(img, 0, 0, w, out);
  if (rc != 0 || out[0] != 0xA5 || out[w - 1] != 0xA5)
  {
    fprintf(stderr,
            "FAIL: dirty tile (0,0) was lost (rc=%d, bytes=%02x %02x)\n",
            rc, out[0], out[w - 1]);
    cfImageClose(img);
    free(row);
    free(out);
    return 1;
  }

  /* Loading uncached tile (0,256) must also fail rather than silently evicting */
  if (cfImageGetRow(img, 0, 256, w, out) == 0)
  {
    fprintf(stderr, "FAIL: cfImageGetRow(256) succeeded despite swap failure\n");
    cfImageClose(img);
    free(row);
    free(out);
    return 1;
  }
  cfImageClose(img);

  /* Case 2: Valid TMPDIR preserves dirty tiles across eviction */
  setenv("TMPDIR", workdir, 1);
  img = cfImageOpen(png_path, CF_IMAGE_WHITE, CF_IMAGE_WHITE, 100, 0, NULL);
  if (!img)
  {
    fprintf(stderr, "cfImageOpen failed in Case 2\n");
    free(row);
    free(out);
    return 1;
  }

  _cfImagePutRow(img, 0, 0, w, row);
  _cfImagePutRow(img, 0, 256, w, row);

  memset(out, 0, (size_t)w);
  rc = cfImageGetRow(img, 0, 0, w, out);
  if (rc != 0 || out[0] != 0xA5 || out[w - 1] != 0xA5)
  {
    fprintf(stderr,
            "FAIL: valid tile eviction/reload corrupted pixels (rc=%d, out[0]=%02x)\n",
            rc, out[0]);
    cfImageClose(img);
    free(row);
    free(out);
    return 1;
  }

  cfImageClose(img);

  /* Case 3: The tile list stays whole when one tile is both first and
     last, so cfImageClose() frees every tile */
  unsetenv("RIP_MAX_CACHE");
  {
    static const int sizes[][2] = { { 100, 100 }, { 200, 5000 } };
    char what[64];
    int i, j, y;

    for (i = 0; i < 2; i ++)
    {
      snprintf(png_path, sizeof(png_path), "%s/test%d.png", workdir, i);
      if (create_test_png(png_path, sizes[i][0], sizes[i][1]) != 0 ||
          (img = cfImageOpen(png_path, CF_IMAGE_WHITE, CF_IMAGE_WHITE, 100,
                             0, NULL)) == NULL)
      {
        fprintf(stderr, "Failed to open %dx%d test PNG\n",
                sizes[i][0], sizes[i][1]);
        free(row);
        free(out);
        return 1;
      }

      snprintf(what, sizeof(what), "%dx%d", sizes[i][0], sizes[i][1]);
      rc = check_tile_list(img, what);

      for (y = 0; rc == 0 && y < sizes[i][1]; y ++)
        rc = cfImageGetRow(img, 0, y, sizes[i][0], out);
      if (rc == 0)
        rc = check_tile_list(img, what);

      /* Touching the same tile twice in a row must keep it in the list
         as the most recently used one */
      for (j = 0; rc == 0 && j < 2; j ++)
      {
        if ((rc = cfImageGetRow(img, 0, 0, sizes[i][0], out)) == 0 &&
            (rc = check_tile_list(img, what)) == 0 &&
            (img->last == NULL || img->last->tile != img->tiles[0]))
        {
          fprintf(stderr, "FAIL: %s: tile (0,0) is not the last used tile\n",
                  what);
          rc = -1;
        }
      }

      cfImageClose(img);
      if (rc != 0)
      {
        free(row);
        free(out);
        return 1;
      }
    }
  }

  free(row);
  free(out);
  printf("PASS: image tile cache error handling\n");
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
PKG_LIBS="-lz"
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
   -c "$WORKDIR/test_tile_cache.c" -o "$WORKDIR/test_tile_cache.o"

"${LIBTOOL}" --mode=link --tag=CC "${CC}" ${SAN_FLAGS} \
   "$WORKDIR/test_tile_cache.o" "${BUILD_ROOT}/libcupsfilters.la" ${PKG_LIBS} \
   -o "$WORKDIR/test_tile_cache" >/dev/null

ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}" \
   "${LIBTOOL}" --mode=execute "$WORKDIR/test_tile_cache" "$WORKDIR"
