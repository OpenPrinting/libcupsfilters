#!/usr/bin/env bash
#
# texttotext must print every copy of a job with several uncollated copies.
#
# With "Collate=false" and copies > 1 the pages were written only once while
# "PAGE: n copies" was logged, so a three copy job gave one copy.  Collated
# copies, uncollated copies and reverse output order must all give
# copies x pages form feeds.
#
set -euo pipefail

if [[ ! -x ./testfilters ]]; then
  echo "testfilters harness not found at ./testfilters" >&2
  exit 99
fi

WORKDIR="$(mktemp -d ./texttotext-copies.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

INPUT="${WORKDIR}/input.txt"
OUTPUT="${WORKDIR}/output.txt"
CASES="${WORKDIR}/cases.txt"

printf 'p1\fp2\fp3\n' > "${INPUT}"

# Run texttotext with the given copies and options and compare the output
check() {
  local copies="$1" options="$2" expected="$3"

  rm -f "${OUTPUT}"
  printf "%s\ttext/plain\t%s\ttext/plain\tGeneric\tPDF Color 2\t1\t1\ttext/plain\t1\tuser\ttitle\t%s\tnewline-characters=lf %s\ttexttotext\n" \
    "${INPUT}" "${OUTPUT}" "${copies}" "${options}" > "${CASES}"
  ./testfilters "${CASES}" > "${WORKDIR}/log.txt" 2>&1 ||
    { cat "${WORKDIR}/log.txt" >&2; exit 1; }

  # One form feed ends each page, readable as "p1 p2 p3" per copy
  local got
  got="$(tr -d '\n' < "${OUTPUT}" | tr '\f' ' ' | sed 's/ $//')"
  if [[ "${got}" != "${expected}" ]]; then
    echo "copies=${copies} ${options}: got '${got}', expected '${expected}'" >&2
    exit 1
  fi
}

check 1 ''                          'p1 p2 p3'
check 3 'Collate=true'              'p1 p2 p3 p1 p2 p3 p1 p2 p3'
check 3 'Collate=false'             'p1 p1 p1 p2 p2 p2 p3 p3 p3'
check 2 'Collate=false output-order=reverse' 'p3 p3 p2 p2 p1 p1'

echo "texttotext prints all copies"
