#!/usr/bin/env bash
#
# Regression test for the output color space of _cfImageReadJPEGXL().
#
# The C harness (test-image-jxl-icc.c) builds an Adobe RGB like ICC profile
# with lcms2, writes a gray 128 JPEG XL image with it with libjxl (lossy and
# lossless), opens it with cfImageOpen() and checks the pixels.  A lossy
# image used to be read as linear sRGB, mid gray 128 as 56.
#
# Skips (Automake exit 77) when libcupsfilters is built without libjxl or
# the libjxl or lcms2 pkg-config files are missing.
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_ROOT="$(cd "${ROOT}/.." && pwd)"
LIBTOOL="${BUILD_ROOT}/libtool"
CC="${CC:-cc}"
SAN_FLAGS="${SAN_FLAGS:--fsanitize=address -fno-omit-frame-pointer}"

# When libcupsfilters is built with AddressSanitizer the harness must be
# too, so it has to be both linkable and runnable here (it is not under
# qemu-user emulation); without it the pixel checks still run.
asan_probe="$(mktemp "${TMPDIR:-/tmp}/asan-probe.XXXXXX")"
if ! printf 'int main(void){return 0;}\n' \
       | "${CC}" ${SAN_FLAGS} -x c - -o "${asan_probe}" >/dev/null 2>&1 \
   || ! "${asan_probe}" >/dev/null 2>&1; then
  echo "AddressSanitizer not usable in this environment; running without it." >&2
  SAN_FLAGS=""
fi
rm -f "${asan_probe}"

if [[ ! -x "${LIBTOOL}" ]]; then
  echo "libtool helper not found at ${LIBTOOL}" >&2
  exit 99
fi

if ! grep -q '^#define HAVE_LIBJXL 1' "${BUILD_ROOT}/config.h" 2>/dev/null; then
  echo "libcupsfilters built without JPEG XL support; skipping." >&2
  exit 77
fi

if ! pkg-config --exists libjxl lcms2 2>/dev/null; then
  echo "libjxl or lcms2 pkg-config file not found; skipping." >&2
  exit 77
fi

SRC="${ROOT}/test-image-jxl-icc.c"
if [[ ! -f "${SRC}" ]]; then
  echo "test source not found: ${SRC}" >&2
  exit 99
fi

TMP_PARENT="${TMPDIR:-/tmp}"
WORKDIR="$(mktemp -d "${TMP_PARENT%/}/image-jxl-icc.XXXXXX")"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

OBJ="${WORKDIR}/test-image-jxl-icc.o"
BIN="${WORKDIR}/test-image-jxl-icc"

# cupsfilters/image.h includes <cups/raster.h>.
PKG_CFLAGS="$(pkg-config --cflags libjxl lcms2)"
PKG_LIBS="$(pkg-config --libs libjxl lcms2)"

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

"${CC}" -std=gnu11 -O0 -D_GNU_SOURCE ${SAN_FLAGS} -I"${BUILD_ROOT}" \
  ${PKG_CFLAGS} -c "${SRC}" -o "${OBJ}"

"${LIBTOOL}" --mode=link --tag=CC "${CC}" ${SAN_FLAGS} \
  "${OBJ}" "${BUILD_ROOT}/libcupsfilters.la" ${PKG_LIBS} -lm \
  -o "${BIN}" >/dev/null

"${LIBTOOL}" --mode=execute env \
  ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0,abort_on_error=1}" \
  TMPDIR="${WORKDIR}" "${BIN}"
