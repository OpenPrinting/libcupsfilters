#!/usr/bin/env bash
#
# Regression test for short writes when staging non-seekable input (#486).
#
# Builds an LD_PRELOAD wrapper that caps write(fd, buf, count) to 64 bytes
# for fd > 2 and feeds cupsfilters/image.ppm via a non-seekable pipe to
# cfFilterImageToPDF() and cfFilterImageToRaster().
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_ROOT="$(cd "${ROOT}/.." && pwd)"
LIBTOOL="${BUILD_ROOT}/libtool"
CC="${CC:-cc}"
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

if [[ ! -x "${LIBTOOL}" ]]; then
  echo "libtool helper not found at ${LIBTOOL}" >&2
  exit 99
fi

INPUT_IMG="${ROOT}/test_files/jpeg-no-app-marker.jpg"
if [[ ! -f "${INPUT_IMG}" ]]; then
  echo "Test image not found: ${INPUT_IMG}" >&2
  exit 77
fi

WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/staging-short-writes.XXXXXX")"
cleanup() {
  rm -rf "${WORKDIR}"
}
trap cleanup EXIT

PRELOAD_SRC="${WORKDIR}/short_write.c"
PRELOAD_SO="${WORKDIR}/short_write.so"
HARNESS_SRC="${WORKDIR}/run-staging.c"
HARNESS_OBJ="${WORKDIR}/run-staging.o"
HARNESS_BIN="${WORKDIR}/run-staging"
RUN_LOG="${WORKDIR}/run.log"

cat > "${PRELOAD_SRC}" <<'EOF'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <unistd.h>

ssize_t write(int fd, const void *buf, size_t count) {
  static ssize_t (*real_write)(int, const void *, size_t) = NULL;
  if (!real_write)
    real_write = dlsym(RTLD_NEXT, "write");
  if (fd > 2 && count > 64)
    count = 64;
  return real_write(fd, buf, count);
}
EOF

if ! "${CC}" -shared -fPIC "${PRELOAD_SRC}" -o "${PRELOAD_SO}" -ldl >/dev/null 2>&1; then
  echo "Unable to build LD_PRELOAD helper; skipping." >&2
  exit 77
fi

cat > "${HARNESS_SRC}" <<'EOF'
#include <cups/cups.h>
#include "cupsfilters/filter.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int feed_via_pipe(const char *path, pid_t *child_out) {
  int pfd[2];
  if (pipe(pfd) < 0)
    return -1;
  pid_t pid = fork();
  if (pid < 0) {
    close(pfd[0]);
    close(pfd[1]);
    return -1;
  }
  if (pid == 0) {
    close(pfd[0]);
    FILE *f = fopen(path, "rb");
    char buf[4096];
    size_t n;
    while (f && (n = fread(buf, 1, sizeof(buf), f)) > 0) {
      size_t off = 0;
      while (off < n) {
        ssize_t w = write(pfd[1], buf + off, n - off);
        if (w <= 0) break;
        off += (size_t)w;
      }
    }
    if (f) fclose(f);
    close(pfd[1]);
    _exit(0);
  }
  close(pfd[1]);
  *child_out = pid;
  return pfd[0];
}

int main(int argc, char **argv) {
  cf_filter_data_t data;
  pid_t pid;
  int infd, outfd, ret;

  if (argc != 4)
    return 2;

  infd = feed_via_pipe(argv[1], &pid);
  outfd = open(argv[2], O_CREAT | O_TRUNC | O_WRONLY, 0644);
  if (infd < 0 || outfd < 0)
    return 2;

  memset(&data, 0, sizeof(data));
  data.copies = 1;
  data.logfunc = cfCUPSLogFunc;
  ret = cfFilterImageToPDF(infd, outfd, 0, &data, NULL);
  waitpid(pid, NULL, 0);
  if (ret != 0) {
    fprintf(stderr, "cfFilterImageToPDF failed with %d\n", ret);
    return 1;
  }

  infd = feed_via_pipe(argv[1], &pid);
  outfd = open(argv[3], O_CREAT | O_TRUNC | O_WRONLY, 0644);
  if (infd < 0 || outfd < 0)
    return 2;

  memset(&data, 0, sizeof(data));
  data.copies = 1;
  data.logfunc = cfCUPSLogFunc;
  ret = cfFilterImageToRaster(infd, outfd, 0, &data, NULL);
  waitpid(pid, NULL, 0);
  if (ret != 0) {
    fprintf(stderr, "cfFilterImageToRaster failed with %d\n", ret);
    return 1;
  }

  return 0;
}
EOF

"${CC}" -std=gnu11 -O0 -D_GNU_SOURCE \
  -I"${BUILD_ROOT}" -I"${BUILD_ROOT}/cupsfilters" ${PKG_CFLAGS} \
  -c "${HARNESS_SRC}" -o "${HARNESS_OBJ}"

"${LIBTOOL}" --mode=link --tag=CC "${CC}" \
  "${HARNESS_OBJ}" "${BUILD_ROOT}/libcupsfilters.la" ${PKG_LIBS} -lm \
  -o "${HARNESS_BIN}" >/dev/null

PRELOAD_ENV="${PRELOAD_SO}"
ASAN_LIB=""
if [[ -f "${BUILD_ROOT}/.libs/libcupsfilters.so" ]]; then
  ASAN_LIB="$(ldd "${BUILD_ROOT}/.libs/libcupsfilters.so" 2>/dev/null | awk '/libasan/{print $3; exit}' || true)"
fi
if [[ -n "${ASAN_LIB}" ]]; then
  PRELOAD_ENV="${ASAN_LIB}:${PRELOAD_SO}"
fi

set +e
"${LIBTOOL}" --mode=execute env LD_PRELOAD="${PRELOAD_ENV}" \
  "${HARNESS_BIN}" "${INPUT_IMG}" "${WORKDIR}/out.pdf" "${WORKDIR}/out.ras" \
  >"${RUN_LOG}" 2>&1
STATUS=$?
set -e

if [[ ${STATUS} -ne 0 ]]; then
  cat "${RUN_LOG}" >&2
  exit 1
fi

exit 0
