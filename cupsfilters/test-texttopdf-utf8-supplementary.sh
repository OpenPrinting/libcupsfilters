#!/usr/bin/env bash
#
# texttopdf must not stop at a character outside the Basic Multilingual Plane.
#
# get_utf8() returned EOF for every four-byte UTF-8 sequence (emoji, ...) and
# for the bytes 0xf0-0xff, which ended the main loop: the rest of the text was
# dropped without any message and the job still succeeded.  A text with one
# emoji in its second line must give as many lines in the PDF as the same text
# with a plain "?" there.
#
set -euo pipefail

if [[ ! -x ./testfilters ]]; then
  echo "testfilters harness not found at ./testfilters" >&2
  exit 99
fi

# texttopdf reads its charset file from CUPS_DATADIR
DATADIR="$(sed -n 's/^#define CUPS_DATADIR "\(.*\)"$/\1/p' config.h)"
if [[ ! -f "${DATADIR}/charsets/pdf.utf-8" ]]; then
  echo "No charset file ${DATADIR}/charsets/pdf.utf-8; skipping." >&2
  exit 77
fi

WORKDIR="$(mktemp -d ./texttopdf-utf8-4byte.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

CASES="${WORKDIR}/cases.txt"

# Number of text lines (BT operators) in the PDF made from an input file
count_lines() {
  local input="$1" output="${WORKDIR}/output.pdf"
  rm -f "${output}"
  printf "%s\ttext/plain\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\ttext/plain,application/pdf\t1\tuser\ttitle\t1\t\ttexttopdf\n" \
    "${input}" "${output}" > "${CASES}"
  ./testfilters "${CASES}" > "${WORKDIR}/log.txt" 2>&1 ||
    { cat "${WORKDIR}/log.txt" >&2; return 1; }
  grep -a -c '^BT' "${output}" || true
}

printf 'one\nsmile \360\237\230\200 here\nthree\nfour\n' > "${WORKDIR}/emoji.txt"
printf 'one\nsmile ? here\nthree\nfour\n' > "${WORKDIR}/plain.txt"
# 0xf0-0xff alone, as in Latin-1 text
printf 'one\nsmile \374 here\nthree\nfour\n' > "${WORKDIR}/stray.txt"
# a four-byte lead byte that is not followed by continuation bytes must not
# swallow the newline after it
printf 'one\nsmile \360\nthree\nfour\n' > "${WORKDIR}/lead.txt"

expected="$(count_lines "${WORKDIR}/plain.txt")"
if [[ "${expected}" -ne 4 ]]; then
  echo "reference text gave ${expected} lines, expected 4" >&2
  exit 1
fi

for f in emoji stray lead; do
  got="$(count_lines "${WORKDIR}/${f}.txt")"
  if [[ "${got}" -ne "${expected}" ]]; then
    echo "${f}.txt: PDF has ${got} text lines, expected ${expected}" \
         "(text after the character was dropped)" >&2
    exit 1
  fi
done

# The text must also be readable back from the PDF (needs /ToUnicode)
if command -v pdftotext >/dev/null 2>&1; then
  printf 'Hello caf\303\251 world\n' > "${WORKDIR}/readback.txt"
  count_lines "${WORKDIR}/readback.txt" > /dev/null
  if ! pdftotext -enc UTF-8 "${WORKDIR}/output.pdf" - |
       grep -q "$(cat "${WORKDIR}/readback.txt")"; then
    echo "pdftotext does not give back the printed text" >&2
    exit 1
  fi
fi

echo "texttopdf keeps the text after four-byte UTF-8 characters"
