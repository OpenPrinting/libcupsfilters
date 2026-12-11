#!/usr/bin/env bash
#
# Regression test: cfFilterPDFToPDF() must keep producing the same output
# for a range of jobs (copies and collating, duplex, job sheets, page
# sizes, margins, scaling, number-up, booklets, page selection, labels,
# mirroring and orientation, with options from the job, the printer
# defaults and the environment).
#
# test-pdftopdf-job-matrix runs the jobs and prints the pages of each
# output; this compares that with test-pdftopdf-job-matrix.expected.
#
# Like testfilters.sh, this runs from the top-level build directory.
#
set -euo pipefail

MATRIX="./test-pdftopdf-job-matrix"
EXPECTED="${srcdir:-.}/cupsfilters/test-pdftopdf-job-matrix.expected"

for f in "${MATRIX}" "${EXPECTED}"; do
  if [[ ! -e "${f}" ]]; then
    echo "test file not found: ${f}" >&2
    exit 99
  fi
done

OUTPUT="$(mktemp ./job-matrix.XXXXXX)"
cleanup() { rm -f "${OUTPUT}"; }
trap cleanup EXIT

status=0
"${MATRIX}" > "${OUTPUT}" || status=1

if ! diff -u "${EXPECTED}" "${OUTPUT}"; then
  echo "pdftopdf output differs from ${EXPECTED}" >&2
  status=1
fi

exit "${status}"
