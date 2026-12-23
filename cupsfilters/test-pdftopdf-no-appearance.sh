#!/usr/bin/env bash
#
# Regression test: link annotations with no appearance stream must not
# make pdftopdf fail.
#
# Chrome's print PDF gives every hyperlink an annotation and no /AP
# stream.  pdftopdf flattened those by registering a Form XObject under
# a heap-allocated name and then freeing the name.  pdfioDictSetObj()
# keeps that pointer, so the flattened file's /XObject dictionary was
# corrupt, reopening it failed, and the filter exited 1.  A page of
# ordinary content with several such links is enough to reproduce it
# (issue #246).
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

FIXTURE="cupsfilters/test_files/link-annots-no-appearance.pdf"
CHECKER_SRC="cupsfilters/test-pdftopdf-no-appearance.c"
for f in "${FIXTURE}" "${CHECKER_SRC}"; do
  if [[ ! -f "${f}" ]]; then
    echo "test file not found: ${f}" >&2
    exit 99
  fi
done

PKG_CFLAGS="$(pkg-config --cflags pdfio 2>/dev/null || true)"
PKG_LIBS="$(pkg-config --libs pdfio 2>/dev/null || true)"
if [[ -z "${PKG_LIBS}" ]]; then
  echo "pkg-config cannot find pdfio; skipping." >&2
  exit 77
fi

WORKDIR="$(mktemp -d ./no-appearance.XXXXXX)"
cleanup() { rm -rf "${WORKDIR}"; }
trap cleanup EXIT

CASES="${WORKDIR}/cases.txt"
OUTPUT="${WORKDIR}/output.pdf"
CHECKER="${WORKDIR}/check"

printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tno-appearance-user\tlink-annots\t1\tmedia-size=letter print-scaling=auto\tpdftopdf\n' \
  "${FIXTURE}" "${OUTPUT}" > "${CASES}"

"${TESTFILTERS}" "${CASES}"

if [[ ! -s "${OUTPUT}" ]]; then
  echo "pdftopdf produced no output" >&2
  exit 1
fi

"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${CHECKER_SRC}" ${PKG_LIBS} -lm -o "${CHECKER}"

"${CHECKER}" "${OUTPUT}"

# Regression check (#519): AcroForm field values with '(', ')', and '\'
# must be escaped in synthesized appearance streams.
FORM_IN="${WORKDIR}/form_escape.pdf"
FORM_OUT="${WORKDIR}/form_escape_out.pdf"
FORM_CASES="${WORKDIR}/form_cases.txt"
FORM_CHECK_SRC="${WORKDIR}/check_escape.c"
FORM_CHECK_BIN="${WORKDIR}/check_escape"

cat > "${FORM_CHECK_SRC}" <<'EOF'
#include <stdio.h>
#include <string.h>
#include <pdfio.h>

static void write_form_pdf(const char *path)
{
  FILE *f = fopen(path, "wb");
  const char *objs[] = {
    "1 0 obj\n<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [ 4 0 R ] /DR << /Font << /F1 5 0 R >> >> >> >>\nendobj\n",
    "2 0 obj\n<< /Type /Pages /Kids [ 3 0 R ] /Count 1 >>\nendobj\n",
    "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 612 792 ] /Annots [ 4 0 R ] >>\nendobj\n",
    "4 0 obj\n<< /Type /Annot /Subtype /Widget /FT /Tx /T (f1) /V (abc\\) def\\(g\\\\h) /DA (/F1 12 Tf 0 g) /Rect [ 10 10 200 40 ] /F 4 >>\nendobj\n",
    "5 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>\nendobj\n"
  };
  long offsets[5];
  int i;
  fprintf(f, "%%PDF-1.4\n");
  for (i = 0; i < 5; i++)
  {
    offsets[i] = ftell(f);
    fputs(objs[i], f);
  }
  long xref = ftell(f);
  fprintf(f, "xref\n0 6\n0000000000 65535 f \n");
  for (i = 0; i < 5; i++)
    fprintf(f, "%010ld 00000 n \n", offsets[i]);
  fprintf(f, "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n", xref);
  fclose(f);
}

int main(int argc, char **argv)
{
  if (argc == 3 && strcmp(argv[1], "--gen") == 0)
  {
    write_form_pdf(argv[2]);
    return (0);
  }
  if (argc != 2)
    return (1);

  pdfio_file_t *pdf = pdfioFileOpen(argv[1], NULL, NULL, NULL, NULL);
  if (!pdf)
  {
    fprintf(stderr, "Failed to open %s\n", argv[1]);
    return (1);
  }
  pdfio_obj_t *page = pdfioFileGetPage(pdf, 0);
  pdfio_dict_t *res = page ? pdfioDictGetDict(pdfioObjGetDict(page), "Resources") : NULL;
  pdfio_dict_t *xobj = res ? pdfioDictGetDict(res, "XObject") : NULL;
  pdfio_obj_t *fx = xobj ? pdfioDictGetObj(xobj, "Fxo1") : NULL;
  pdfio_stream_t *st = fx ? pdfioObjOpenStream(fx, true) : NULL;
  char buf[1024];
  ssize_t n;

  if (!st)
  {
    fprintf(stderr, "Missing synthesized /Fxo1 appearance stream\n");
    pdfioFileClose(pdf);
    return (1);
  }
  n = pdfioStreamRead(st, buf, sizeof(buf) - 1);
  pdfioStreamClose(st);

  // Verify synthesized Form XObject's /Resources/Font/F1 resolves to a
  // real /Font object copied from AcroForm/DR/Font (not Fxo1 itself).
  pdfio_dict_t *fx_dict = pdfioObjGetDict(fx);
  pdfio_dict_t *fx_res = fx_dict ? pdfioDictGetDict(fx_dict, "Resources") : NULL;
  pdfio_dict_t *fx_font = fx_res ? pdfioDictGetDict(fx_res, "Font") : NULL;
  pdfio_obj_t *f1_obj = fx_font ? pdfioDictGetObj(fx_font, "F1") : NULL;
  pdfio_dict_t *f1_dict = f1_obj ? pdfioObjGetDict(f1_obj) : NULL;
  const char *f1_type = f1_dict ? pdfioDictGetName(f1_dict, "Type") : NULL;
  const char *f1_base = f1_dict ? pdfioDictGetName(f1_dict, "BaseFont") : NULL;
  if (!f1_type || strcmp(f1_type, "Font") != 0 ||
      !f1_base || strcmp(f1_base, "Helvetica") != 0)
  {
    fprintf(stderr, "Invalid /Resources/Font/F1 on /Fxo1: Type=%s BaseFont=%s\n",
            f1_type ? f1_type : "(null)", f1_base ? f1_base : "(null)");
    pdfioFileClose(pdf);
    return (1);
  }

  pdfioFileClose(pdf);
  if (n <= 0)
    return (1);
  buf[n] = '\0';

  if (strstr(buf, "(abc\\) def\\(g\\\\h) Tj") == NULL)
  {
    fprintf(stderr, "Unescaped AcroForm field value in appearance stream:\n%s\n", buf);
    return (1);
  }
  return (0);
}
EOF

"${CC}" -std=gnu11 -O0 ${PKG_CFLAGS} "${FORM_CHECK_SRC}" ${PKG_LIBS} -lm -o "${FORM_CHECK_BIN}"
"${FORM_CHECK_BIN}" --gen "${FORM_IN}"
printf '%s\tapplication/pdf\t%s\tapplication/pdf\tGeneric\tPDF Color 2\t1\t1\tapplication/pdf\t42\tno-appearance-user\tform-escape\t1\tmedia-size=letter print-scaling=auto\tpdftopdf\n' \
  "${FORM_IN}" "${FORM_OUT}" > "${FORM_CASES}"
"${TESTFILTERS}" "${FORM_CASES}"
"${FORM_CHECK_BIN}" "${FORM_OUT}"
