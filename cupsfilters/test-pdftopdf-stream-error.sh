#!/usr/bin/env bash
#
# Regression test (Issue #301): when a page content stream cannot be decoded
# (e.g. unsupported or compound stream filter), pdftopdf must fail with a
# non-zero exit status and emit no output instead of silently writing a
# blank page and exiting 0.
#
# Like testfilters.sh, this runs from the top-level build directory.
#
set -euo pipefail

TESTFILTERS="./testfilters"
if [[ ! -x "${TESTFILTERS}" ]]; then
  echo "testfilters harness not found at ${TESTFILTERS}" >&2
  exit 99
fi

WORKDIR="$(mktemp -d ./stream-error.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

# Build a minimal valid PDF with an optional stream filter and AcroForm.
make_pdf() {
  local out="$1"
  local filter="$2"
  local with_form="$3"
  local stream="BT /F1 24 Tf 72 700 Td (Hello) Tj ET"
  local slen="${#stream}"

  local objs=()
  if [[ "${with_form}" == "1" ]]; then
    objs+=("1 0 obj\n<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [6 0 R] >> >>\nendobj\n")
    objs+=("2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n")
    objs+=("3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R /Annots [6 0 R] >>\nendobj\n")
  else
    objs+=("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n")
    objs+=("2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n")
    objs+=("3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>\nendobj\n")
  fi
  objs+=("4 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>\nendobj\n")
  if [[ -n "${filter}" ]]; then
    objs+=("5 0 obj\n<< /Filter ${filter} /Length ${slen} >>\nstream\n${stream}\nendstream\nendobj\n")
  else
    objs+=("5 0 obj\n<< /Length ${slen} >>\nstream\n${stream}\nendstream\nendobj\n")
  fi
  if [[ "${with_form}" == "1" ]]; then
    objs+=("6 0 obj\n<< /Type /Annot /Subtype /Widget /FT /Tx /T (f1) /Rect [72 600 200 630] /F 4 >>\nendobj\n")
  fi

  local buf="%PDF-1.4\n"
  local offsets=()
  printf '%b' "${buf}" > "${out}"
  for obj in "${objs[@]}"; do
    offsets+=("$(wc -c < "${out}")")
    printf '%b' "${obj}" >> "${out}"
  done
  local xref_pos
  xref_pos="$(wc -c < "${out}")"
  local n=$(( ${#objs[@]} + 1 ))
  printf 'xref\n0 %d\n0000000000 65535 f \n' "${n}" >> "${out}"
  for off in "${offsets[@]}"; do
    printf '%010d 00000 n \n' "${off}" >> "${out}"
  done
  printf 'trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n' "${n}" "${xref_pos}" >> "${out}"
}

make_pdf "${WORKDIR}/control.pdf" "" 0
make_pdf "${WORKDIR}/bad-copy.pdf" "[/ASCII85Decode /UnsupportedFilter]" 0
make_pdf "${WORKDIR}/bad-flatten.pdf" "[/ASCII85Decode /UnsupportedFilter]" 1

run_case() {
  local name="$1"
  local inpdf="$2"
  local expect_fail="$3"
  local outpdf="${WORKDIR}/${name}.out.pdf"
  local casefile="${WORKDIR}/${name}.case"

  printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tstream-user\t%s\t1\tmedia-size=letter\tpdftopdf\n' \
    "${inpdf}" "${outpdf}" "${name}" > "${casefile}"

  set +e
  "${TESTFILTERS}" "${casefile}"
  local rc=$?
  set -e

  if [[ "${expect_fail}" == "1" ]]; then
    if [[ "${rc}" -eq 0 ]]; then
      echo "${name}: pdftopdf unexpectedly exited 0 on unreadable content stream" >&2
      return 1
    fi
    if [[ -s "${outpdf}" ]]; then
      echo "${name}: pdftopdf produced non-empty output on unreadable content stream" >&2
      return 1
    fi
  else
    if [[ "${rc}" -ne 0 ]]; then
      echo "${name}: pdftopdf failed (exit ${rc}) on valid control PDF" >&2
      return 1
    fi
    if [[ ! -s "${outpdf}" ]]; then
      echo "${name}: pdftopdf produced no output on valid control PDF" >&2
      return 1
    fi
  fi
}

run_case "control" "${WORKDIR}/control.pdf" 0
run_case "bad-copy" "${WORKDIR}/bad-copy.pdf" 1
run_case "bad-flatten" "${WORKDIR}/bad-flatten.pdf" 1
