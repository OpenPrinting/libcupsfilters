#!/usr/bin/env bash
#
# texttotext must not lose text after characters which the printer's encoding
# does not have.
#
# The text is converted in blocks of 2048 bytes. If a block had only such
# characters, the rest of the file was not printed. If one of them was in the
# same block as a character continuing in the next block, nothing was printed.
#
set -euo pipefail

if [[ ! -x ./testfilters ]]; then
  echo "testfilters harness not found at ./testfilters" >&2
  exit 99
fi

WORKDIR="$(mktemp -d ./texttotext-unprintable.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

INPUT="${WORKDIR}/input.txt"
OUTPUT="${WORKDIR}/output.txt"
CASES="${WORKDIR}/cases.txt"

# repeat STRING COUNT
repeat() {
  local s
  printf -v s "%${2}s" ''
  printf '%s' "${s// /$1}"
}

# Print the input as ASCII and compare the output, with the newlines as spaces
check() {
  local name="$1" expected="$2" got

  rm -f "${OUTPUT}"
  printf "%s\ttext/plain\t%s\ttext/plain\tGeneric\tPDF Color 2\t1\t1\ttext/plain\t1\tuser\ttitle\t1\tnewline-characters=lf printer-encoding=ASCII\ttexttotext\n" \
    "${INPUT}" "${OUTPUT}" > "${CASES}"
  ./testfilters "${CASES}" > "${WORKDIR}/log.txt" 2>&1 ||
    { cat "${WORKDIR}/log.txt" >&2; exit 1; }

  got="$(tr -d '\f' < "${OUTPUT}" | tr '\n' ' ')"
  if [[ "${got}" != "${expected}" ]]; then
    echo "${name}: got '${got}', expected '${expected}'" >&2
    status=1
  fi
}

status=0

# 2-byte characters, which fill the second block completely
{ printf 'start\n'; repeat $'\xd0\xb6' 4000; printf '\nend\n'; } > "${INPUT}"
check "block without printable characters" 'start  end '

# 3-byte characters, the first block ends within one
{ printf 'start\n'; repeat $'\xe4\xb8\xad' 3000; printf '\nend\n'; } > "${INPUT}"
check "character split between two blocks" 'start  end '

[[ "${status}" == 0 ]] || exit 1
echo "texttotext prints the text after unprintable characters"
