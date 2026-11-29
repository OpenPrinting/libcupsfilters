#!/usr/bin/env bash
#
# Regression test: bannertopdf must reject untrusted Template paths (absolute
# paths and directory traversal) to prevent arbitrary local PDF content
# disclosure (fixes #181).
#
set -euo pipefail

if [[ ! -x ./testfilters ]]; then
  echo "testfilters harness not found at ./testfilters" >&2
  exit 99
fi

if [[ ! -x "$(command -v base64)" ]] || [[ ! -x "$(command -v gzip)" ]]; then
  echo "base64 or gzip not available; skipping." >&2
  exit 77
fi

WORKDIR="$(mktemp -d /tmp/bannertopdf-sec.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

# 1. Benign victim PDF containing secret marker
VICTIM_PDF="${WORKDIR}/victim.pdf"
base64 --decode <<'EOF' | gzip --decompress > "${VICTIM_PDF}"
H4sIAAAAAAACA22RwU/CMBjF7/0r3oVED9p2axESwgHcLmoksBvxUFzBEVxNWxL0r7fdFl2cS7Ns
73vv931tR6v7/IbfCsLBYHZHMpuBFp8fGnSpvDqZA+hKHbRDEgxrzOdE12U0JoNA66MPVemwTaP9
JVDMufbgvWD6bzC+rQ7Wtg990mWlFuaCLQuCnEpMRBJ4a+3M2b6GRjGfm5BoPjhEN2BcoW3tA81B
/hlbDLo3DLo573zzG0UOulBOt5WwA1tp22PIHuNR1wf/BpHEuvNWq3eyKJqB+ATFHpLhjjEUJa42
2XKdFdM8WV6jOCIrIrDLdOiL1XvCMCbs58FYylRij19tirZS/2pyMtA4lwMtEXygpX2et6o6advs
bVN9aYzDmRsTr7A7SOeV9c2cgjEyGmXPOfkGLUHgaEcCAAA=
EOF

# Case 1: Valid template name in datadir (default-testpage.pdf) must succeed
BANNER_VALID="${WORKDIR}/valid.txt"
CASES_VALID="${WORKDIR}/cases_valid.txt"
OUT_VALID="${WORKDIR}/out_valid.pdf"

cat > "${BANNER_VALID}" <<'EOF'
#PDF-BANNER
Template default-testpage.pdf
Show printer-name job-name
EOF

printf '%s\tapplication/vnd.cups-pdf-banner\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\ttestuser\tvalid-test\t1\t \tbannertopdf\n' \
  "${BANNER_VALID}" "${OUT_VALID}" > "${CASES_VALID}"

./testfilters "${CASES_VALID}"

if [[ ! -s "${OUT_VALID}" ]]; then
  echo "FAIL: bannertopdf failed on valid template" >&2
  exit 1
fi

# Case 2: Absolute template path must be rejected
BANNER_ABS="${WORKDIR}/abs.txt"
CASES_ABS="${WORKDIR}/cases_abs.txt"
OUT_ABS="${WORKDIR}/out_abs.pdf"

cat > "${BANNER_ABS}" <<EOF
#PDF-BANNER
Template ${VICTIM_PDF}
Show job-name
EOF

printf '%s\tapplication/vnd.cups-pdf-banner\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tattacker\tabs-test\t1\t \tbannertopdf\n' \
  "${BANNER_ABS}" "${OUT_ABS}" > "${CASES_ABS}"

set +e
./testfilters "${CASES_ABS}" >/dev/null 2>&1
STATUS_ABS=$?
set -e

if [[ ${STATUS_ABS} -eq 0 ]]; then
  echo "FAIL: bannertopdf accepted absolute Template path" >&2
  exit 1
fi

if [[ -f "${OUT_ABS}" ]] && command -v pdftotext >/dev/null 2>&1; then
  if pdftotext "${OUT_ABS}" - 2>/dev/null | grep -q "SECRET9F2C"; then
    echo "FAIL: victim secret leaked into output on absolute path attack" >&2
    exit 1
  fi
fi

# Case 3: Relative path traversal must be rejected
BANNER_REL="${WORKDIR}/rel.txt"
CASES_REL="${WORKDIR}/cases_rel.txt"
OUT_REL="${WORKDIR}/out_rel.pdf"

cat > "${BANNER_REL}" <<EOF
#PDF-BANNER
Template ../../../../../${VICTIM_PDF#/}
Show job-name
EOF

printf '%s\tapplication/vnd.cups-pdf-banner\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tattacker\trel-test\t1\t \tbannertopdf\n' \
  "${BANNER_REL}" "${OUT_REL}" > "${CASES_REL}"

set +e
./testfilters "${CASES_REL}" >/dev/null 2>&1
STATUS_REL=$?
set -e

if [[ ${STATUS_REL} -eq 0 ]]; then
  echo "FAIL: bannertopdf accepted relative traversal Template path" >&2
  exit 1
fi

if [[ -f "${OUT_REL}" ]] && command -v pdftotext >/dev/null 2>&1; then
  if pdftotext "${OUT_REL}" - 2>/dev/null | grep -q "SECRET9F2C"; then
    echo "FAIL: victim secret leaked into output on traversal attack" >&2
    exit 1
  fi
fi

# Case 4: Default template fallback (no Template directive) must succeed
BANNER_DEF="${WORKDIR}/def.txt"
CASES_DEF="${WORKDIR}/cases_def.txt"
OUT_DEF="${WORKDIR}/out_def.pdf"

cat > "${BANNER_DEF}" <<'EOF'
#PDF-BANNER
Show job-name
EOF

printf '%s\tapplication/vnd.cups-pdf-banner\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\ttestuser\tdef-test\t1\t \tbannertopdf\n' \
  "${BANNER_DEF}" "${OUT_DEF}" > "${CASES_DEF}"

./testfilters "${CASES_DEF}"

if [[ ! -s "${OUT_DEF}" ]]; then
  echo "FAIL: bannertopdf failed on default template fallback" >&2
  exit 1
fi

echo "PASS: bannertopdf template path security checks passed."
