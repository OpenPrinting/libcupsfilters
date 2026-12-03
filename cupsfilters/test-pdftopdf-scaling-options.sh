#!/usr/bin/env bash
#
# Regression test: the legacy CUPS scaling options must work like the
# "print-scaling" values they stand for, as in libcupsfilters 2.1.x:
#
#   fit-to-page=true  = print-scaling=fit
#   fitplot=false     = the default (no fitplot)
#   crop-to-fit=true  = print-scaling=none
#   fill=false        = the default (no fill)
#
# Each pair must put the input page at the same place on the output page.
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

CHECKER_SRC="cupsfilters/test-pdftopdf-landscape-centered.c"
if [[ ! -f "${CHECKER_SRC}" ]]; then
  echo "test file not found: ${CHECKER_SRC}" >&2
  exit 99
fi

PKG_CFLAGS="$(pkg-config --cflags pdfio 2>/dev/null || true)"
PKG_LIBS="$(pkg-config --libs pdfio 2>/dev/null || true)"
if [[ -z "${PKG_LIBS}" ]]; then
  echo "pkg-config cannot find pdfio; skipping." >&2
  exit 77
fi

WORKDIR="$(mktemp -d ./scaling-options.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

CHECKER="${WORKDIR}/check"
"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

# A page smaller and a page larger than Letter.
"${CHECKER}" make "${WORKDIR}/small.pdf" 300 400
"${CHECKER}" make "${WORKDIR}/big.pdf" 900 1200

# input|legacy option|equivalent option
PAIRS=(
  "small|fit-to-page=true|print-scaling=fit"
  "small|fitplot=false|"
  "big|crop-to-fit=true|print-scaling=none"
  "big|fill=false|"
)

CASES="${WORKDIR}/cases.txt"
: > "${CASES}"
n=0
for p in "${PAIRS[@]}"; do
  IFS='|' read -r input legacy ipp <<< "${p}"
  for opt in "${legacy}" "${ipp}"; do
    printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tscaling-user\tscaling-%d\t1\tmedia-size=letter %s\tpdftopdf\n' \
      "${WORKDIR}/${input}.pdf" "${WORKDIR}/${n}.out.pdf" "${n}" "${opt}" >> "${CASES}"
    n=$((n + 1))
  done
done

"${TESTFILTERS}" "${CASES}"

status=0
n=0
for p in "${PAIRS[@]}"; do
  IFS='|' read -r input legacy ipp <<< "${p}"
  if [[ "${input}" == small ]]; then size="300 400"; else size="900 1200"; fi
  if [[ ! -s "${WORKDIR}/${n}.out.pdf" || ! -s "${WORKDIR}/$((n + 1)).out.pdf" ]]; then
    echo "${legacy}: pdftopdf produced no output" >&2
    status=1
  else
    got="$("${CHECKER}" box "${WORKDIR}/${n}.out.pdf" ${size})"
    want="$("${CHECKER}" box "${WORKDIR}/$((n + 1)).out.pdf" ${size})"
    if [[ "${got}" != "${want}" ]]; then
      echo "${legacy}: page at '${got}', with '${ipp:-no option}' at '${want}'" >&2
      status=1
    fi
  fi
  n=$((n + 2))
done

exit "${status}"
