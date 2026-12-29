#!/usr/bin/env bash
#
# Regression test: bannertopdf must squeeze an info line that is wider than the
# page (horizontal scaling with "Tz"), and must leave short lines untouched.
#
# A long job title is shown on a banner; the output PDF is unpacked with mutool
# and its page content is searched for the "Tz" operator.
#
# The banner must also keep the device color spaces, as PDFio 1.6.0 and newer
# add calibrated default color spaces to new pages.
#
# The page must be repeated to fill the sheet with N-up and duplex, but not for
# the copies of the job, as pdftopdf makes them.
#
set -euo pipefail

if [[ ! -x ./testfilters ]]; then
  echo "testfilters harness not found at ./testfilters" >&2
  exit 99
fi

if ! command -v mutool >/dev/null 2>&1; then
  echo "mutool not found; skipping." >&2
  exit 77
fi

WORKDIR="$(mktemp -d ./bannertopdf-long-line.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

BANNER="${WORKDIR}/banner"
CASES="${WORKDIR}/cases.txt"

cat > "${BANNER}" <<'EOF2'
#PDF-BANNER
Template default-testpage.pdf
Show job-name
EOF2

# Courier 14 pt is 8.4 pt per character: 140 characters need 1176 pt, an A4
# page has 595 pt.
LONG="$(printf 'long-title-%.0s' {1..14})"

# Fields as in test-bannertopdf-unicode.sh; the title is the 12th one
for name in long short; do
  if [[ "${name}" == "long" ]]; then title="${LONG}"; else title="short"; fi
  printf '%s\tapplication/vnd.cups-pdf-banner\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tuser\t%s\t1\t \tbannertopdf\n' \
    "${BANNER}" "${WORKDIR}/${name}.pdf" "${title}" >> "${CASES}"
done

./testfilters "${CASES}"

for name in long short; do
  if [[ ! -s "${WORKDIR}/${name}.pdf" ]]; then
    echo "bannertopdf produced no output for the ${name} title" >&2
    exit 1
  fi
  mutool clean -d "${WORKDIR}/${name}.pdf" "${WORKDIR}/${name}-plain.pdf" 2>/dev/null
done

# Long title: scaled below 100% and reset afterwards
scale="$(grep -a -o '^[0-9.]* Tz$' "${WORKDIR}/long-plain.pdf" | grep -v '^100 Tz$' | head -n 1 | cut -d' ' -f1)"
if [[ -z "${scale}" ]] || ! awk -v s="${scale}" 'BEGIN { exit !(s >= 40 && s < 100) }'; then
  echo "long title was not squeezed (scale: '${scale}')" >&2
  exit 1
fi
if ! grep -a -q '^100 Tz$' "${WORKDIR}/long-plain.pdf"; then
  echo "horizontal scaling was not reset after the long line" >&2
  exit 1
fi

# Short title: untouched
if grep -a -q ' Tz$' "${WORKDIR}/short-plain.pdf"; then
  echo "short title was scaled" >&2
  exit 1
fi

for needle in /DefaultCMYK/DeviceCMYK /DefaultGray/DeviceGray /DefaultRGB/DeviceRGB; do
  if ! grep -aqF -- "${needle}" "${WORKDIR}/short.pdf"; then
    echo "banner: ${needle} missing" >&2
    exit 1
  fi
done

while read -r copies option expected; do
  printf '%s\tapplication/vnd.cups-pdf-banner\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tuser\ttitle\t%s\t%s\tbannertopdf\n' \
    "${BANNER}" "${WORKDIR}/pages.pdf" "${copies}" "${option}" > "${CASES}"
  ./testfilters "${CASES}"
  pages="$(mutool info "${WORKDIR}/pages.pdf" 2>/dev/null | sed -n 's/^Pages: //p')"
  if [[ "${pages}" != "${expected}" ]]; then
    echo "copies=${copies} ${option}: ${pages} pages, expected ${expected}" >&2
    exit 1
  fi
done <<'EOF2'
3 sides=one-sided 1
3 sides=two-sided-long-edge 2
1 number-up=2 2
EOF2

echo "bannertopdf squeezed the long line to ${scale}% and left the short one alone"
