#!/usr/bin/env bash
#
# Regression test: "orientation-requested" and "landscape" must turn the
# output pages with /Rotate (270, 90, 180, 270), and "pdfAutoRotate" must
# switch the automatic turning of pages on and off, like libcupsfilters
# 2.1.x did.
#
# Like testfilters.sh, this runs from the top-level build directory.
#
set -euo pipefail

CC="${CC:-cc}"

TESTFILTERS="./testfilters"
if [[ ! -x "${TESTFILTERS}" ]]; then
  echo "testfilters harness not found at ${TESTFILTERS}" >&2
  exit 99
fi

MAKER_SRC="cupsfilters/test-pdftopdf-single-document-new-sheet.c"
UP_SRC="cupsfilters/test-pdftopdf-landscape-centered.c"
CHECKER_SRC="cupsfilters/test-pdftopdf-orientation.c"
for src in "${MAKER_SRC}" "${UP_SRC}" "${CHECKER_SRC}"; do
  if [[ ! -f "${src}" ]]; then
    echo "test file not found: ${src}" >&2
    exit 99
  fi
done

PKG_CFLAGS="$(pkg-config --cflags pdfio 2>/dev/null || true)"
PKG_LIBS="$(pkg-config --libs pdfio 2>/dev/null || true)"
if [[ -z "${PKG_LIBS}" ]]; then
  echo "pkg-config cannot find pdfio; skipping." >&2
  exit 77
fi

WORKDIR="$(mktemp -d ./orientation.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

MAKER="${WORKDIR}/make"
UP="${WORKDIR}/up"
CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${MAKER_SRC}" ${PKG_LIBS} -lm -o "${MAKER}"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${UP_SRC}" ${PKG_LIBS} -lm -o "${UP}"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

"${MAKER}" make "${WORKDIR}/portrait.pdf" 3
"${UP}" make "${WORKDIR}/landscape.pdf" 792 612

# input|options|expected /Rotate|expected "up" directions (empty = skip)
CASES_LIST=(
  "portrait|orientation-requested=3|0|"
  "portrait|orientation-requested=4|270|"
  "portrait|orientation-requested=5|90|"
  "portrait|orientation-requested=6|180|"
  "portrait|landscape=true|270|"
  "portrait|landscape=false|0|"
  "landscape|pdfAutoRotate=false|0|0.000 1.000 1.000 0.000"
  "landscape|pdftopdfAutoRotate=false|0|0.000 1.000 1.000 0.000"
  "landscape||0|-1.000 0.000 0.000 1.000"
)

CASES="${WORKDIR}/cases.txt"
: > "${CASES}"
n=0
for c in "${CASES_LIST[@]}"; do
  IFS='|' read -r input options rotate up <<< "${c}"
  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\torientation-user\torientation-%d\t1\tmedia-size=letter %s\tpdftopdf\n' \
    "${WORKDIR}/${input}.pdf" "${WORKDIR}/${n}.out.pdf" "${n}" "${options}" >> "${CASES}"
  n=$((n + 1))
done

"${TESTFILTERS}" "${CASES}"

status=0
n=0
for c in "${CASES_LIST[@]}"; do
  IFS='|' read -r input options rotate up <<< "${c}"
  output="${WORKDIR}/${n}.out.pdf"
  if [[ ! -s "${output}" ]]; then
    echo "${input} ${options}: pdftopdf produced no output" >&2
    status=1
  else
    got="$( "${CHECKER}" rotate "${output}")"
    if [[ "${got}" != "${rotate}" ]]; then
      echo "${input} ${options}: /Rotate is ${got}, expected ${rotate}" >&2
      status=1
    fi
    if [[ -n "${up}" ]]; then
      got="$("${UP}" up "${output}")"
      if [[ "${got}" != "${up}" ]]; then
        echo "${input} ${options}: page points '${got}', expected '${up}'" >&2
        status=1
      fi
    fi
  fi
  n=$((n + 1))
done

exit "${status}"
