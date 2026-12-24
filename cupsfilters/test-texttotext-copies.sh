#!/usr/bin/env bash
#
# texttotext must print every copy of a job with several uncollated copies.
#
# With "Collate=false" and copies > 1 the pages were written only once while
# "PAGE: n copies" was logged, so a three copy job gave one copy.  Collated
# copies, uncollated copies and reverse output order must all give
# copies x pages form feeds.
#
# imagetopdf must print every copy with "Collate=True" too, and start every
# copy of a two-sided job on a new sheet.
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

# Images of one and of three A4 pages at 72 dpi
python3 - "${WORKDIR}" << 'PY'
import struct, sys, zlib
def chunk(t, d):
    return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
for height in 400, 2000:
    open("%s/%d.png" % (sys.argv[1], height), "wb").write(b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", 300, height, 8, 0, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(bytes(301 * height)))
        + chunk(b"IEND", b""))
PY

# The pages by the number of their part of the image, "-" for a blank one
cat > "${WORKDIR}/pages.py" << 'PY'
import re, sys
data = open(sys.argv[1], "rb").read()
kids = re.search(rb"/Kids \[ ([^]]*)\]", data).group(1)
parts, pages = [], ""
for kid in re.findall(rb"(\d+) 0 R", kids):
    objs = re.findall(rb"\n%s 0 obj <</Type/Page (.*?)\nendobj" % kid, data, re.S)
    if len(objs) != 1:
        pages += "?"        # missing, or written twice
        continue
    contents = re.search(rb"/Contents (\d+)", objs[0])
    if contents and contents.group(1) not in parts:
        parts.append(contents.group(1))
    pages += str(parts.index(contents.group(1)) + 1) if contents else "-"
print(pages)
PY

# check_image HEIGHT COPIES OPTIONS PAGES [FINAL-CONTENT-TYPE]
check_image() {
  local height="$1" copies="$2" options="$3" expected="$4" got
  local pdf="${WORKDIR}/output.pdf"

  rm -f "${pdf}"
  printf '%s\timage/png\t%s\t%s\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t1\tuser\ttitle\t%s\tPageSize=A4 ppi=72 outputorder=normal %s\timagetopdf\n' \
    "${WORKDIR}/${height}.png" "${pdf}" "${5:-application/pdf}" "${copies}" "${options}" > "${CASES}"
  ./testfilters "${CASES}" > "${WORKDIR}/log.txt" 2>&1 ||
    { cat "${WORKDIR}/log.txt" >&2; exit 1; }

  got="$(python3 "${WORKDIR}/pages.py" "${pdf}")"
  if [[ "${got}" != "${expected}" ]]; then
    echo "imagetopdf height=${height} copies=${copies} ${options}: got '${got}', expected '${expected}'" >&2
    status=1
  fi
}

status=0
SW='hardware-copies=false hardware-collate=false'
DUPLEX='sides=two-sided-long-edge'

# The printer makes the copies
check_image 400  3 "${DUPLEX} Collate=True"       '1'
# imagetopdf makes them
check_image 400  3 "${SW} Collate=True"           '111'
check_image 400  2 "${SW} ${DUPLEX}"              '1-1-'
check_image 2000 2 "${SW}"                        '112233'
check_image 2000 2 "${SW} Collate=True"           '123123'
check_image 2000 2 "${SW} ${DUPLEX}"              '123-123-'
check_image 400  2 "${SW} ${DUPLEX} outputorder=reverse" '-1-1'
# The printer makes copies, but does not collate them
check_image 2000 2 'hardware-copies=true hardware-collate=false Collate=True' '123123'
# libppd's pdftops makes the collated copies, also for a driver after it
check_image 400  3 "${SW} Collate=True"           '1' application/vnd.cups-postscript
check_image 400  3 "${SW} Collate=True"           '1' application/vnd.vendor

[[ "${status}" == 0 ]] || exit 1
echo "imagetopdf prints all copies"
