//
// PCLm image color space regression test: the color space of the image
// XObject (DeviceGray, DeviceCMYK) has to be honored when converting to
// raster.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//

#include <config.h>
#include <cupsfilters/filter.h>
#include <cupsfilters/libcups2-private.h>
#include <cups/raster.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


typedef struct
{
  const char *name;
  const char *colorspace;		// Color space of the PCLm image
  unsigned ncolors;			// Channels in the image
  unsigned char pixels[8];		// Two pixels (one row of the page)
  const char *type;			// pwg-raster-document-type-supported
  const char *color_mode;		// print-color-mode
  unsigned bytes;			// Bytes per line expected in the output
  unsigned char expected[6];		// Expected first output line
} test_case_t;


static int
write_pdf(const char *filename, const test_case_t *test)
{
  FILE *fp = fopen(filename, "wb");
  long offsets[6], xref;
  int i;
  const char *content = "q 72 0 0 72 0 0 cm /Image1 Do Q\n";

  if (!fp)
    return (1);
  fprintf(fp, "%%PDF-1.4\n");
  offsets[1] = ftell(fp);
  fprintf(fp, "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
  offsets[2] = ftell(fp);
  fprintf(fp, "2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n");
  offsets[3] = ftell(fp);
  fprintf(fp, "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 72 72] "
              "/Resources << /XObject << /Image1 4 0 R >> >> "
              "/Contents 5 0 R >>\nendobj\n");
  offsets[4] = ftell(fp);
  fprintf(fp, "4 0 obj\n<< /Type /XObject /Subtype /Image /Width 2 "
              "/Height 1 /ColorSpace /%s /BitsPerComponent 8 "
              "/Length %u >>\nstream\n", test->colorspace, 2 * test->ncolors);
  fwrite(test->pixels, 1, 2 * test->ncolors, fp);
  fprintf(fp, "\nendstream\nendobj\n");
  offsets[5] = ftell(fp);
  fprintf(fp, "5 0 obj\n<< /Length %zu >>\nstream\n%sendstream\nendobj\n",
          strlen(content), content);
  xref = ftell(fp);
  fprintf(fp, "xref\n0 6\n0000000000 65535 f \n");
  for (i = 1; i < 6; i ++)
    fprintf(fp, "%010ld 00000 n \n", offsets[i]);
  fprintf(fp, "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
          xref);
  i = ferror(fp);
  if (fclose(fp))
    i = 1;
  return (i);
}


static int
run_case(const char *directory, const test_case_t *test)
{
  char input[1024], output[1024];
  cf_filter_data_t data;
  cf_filter_out_format_t format = CF_FILTER_OUT_FORMAT_PWG_RASTER;
  cups_raster_t *ras;
  cups_page_header_t header;
  unsigned char line[16];
  unsigned i;
  int inputfd, outputfd, status, failed = 1;

  snprintf(input, sizeof(input), "%s/%s.pdf", directory, test->name);
  snprintf(output, sizeof(output), "%s/%s.pwg", directory, test->name);
  if (write_pdf(input, test))
    return (1);
  inputfd = open(input, O_RDONLY);
  outputfd = open(output, O_CREAT | O_TRUNC | O_WRONLY, 0600);
  if (inputfd < 0 || outputfd < 0)
    return (1);
  memset(&data, 0, sizeof(data));
  data.copies = 1;
  data.content_type = "application/PCLm";
  data.final_content_type = "image/pwg-raster";
  data.printer_attrs = ippNew();
  ippAddString(data.printer_attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
	       "pwg-raster-document-type-supported", NULL, test->type);
  data.num_options = cupsAddOption("print-color-mode", test->color_mode, 0,
				   &data.options);
  status = cfFilterPCLmToRaster(inputfd, outputfd, 1, &data, &format);
  close(outputfd);
  ippDelete(data.printer_attrs);
  cupsFreeOptions(data.num_options, data.options);

  if (status == 0 && (inputfd = open(output, O_RDONLY)) >= 0)
  {
    ras = cupsRasterOpen(inputfd, CUPS_RASTER_READ);
    if (ras && cupsRasterReadHeader(ras, &header) &&
	header.cupsWidth == 2 && header.cupsHeight == 1 &&
	header.cupsBytesPerLine == test->bytes &&
	cupsRasterReadPixels(ras, line, header.cupsBytesPerLine) ==
	header.cupsBytesPerLine)
      failed = memcmp(line, test->expected, test->bytes) != 0;
    if (ras)
      cupsRasterClose(ras);
    close(inputfd);
  }
  printf("%s: status=%d, line", test->name, status);
  for (i = 0; !failed && i < test->bytes; i ++)
    printf(" %02x", line[i]);
  printf(": %s\n", failed ? "FAIL" : "PASS");
  unlink(input);
  unlink(output);
  return (failed);
}


int
test_pclmtoraster_colorspace(void)
{
  char directory[] = "pclm-colorspace.XXXXXX";
  size_t i;
  int failed = 0;
  static const test_case_t tests[] =
  {
    { "gray-sgray8", "DeviceGray", 1, { 0, 200 }, "sgray_8", "monochrome",
      2, { 0, 200 } },
    { "gray-srgb8", "DeviceGray", 1, { 0, 200 }, "srgb_8", "color",
      6, { 0, 0, 0, 200, 200, 200 } },
    // 1-bit lines: black then white, set bits are white in sgray, black in K
    { "gray-sgray1", "DeviceGray", 1, { 0, 255 }, "sgray_1", "monochrome",
      1, { 0x40 } },
    { "gray-black1", "DeviceGray", 1, { 0, 255 }, "black_1", "bi-level",
      1, { 0x80 } },
    // 4 channel images are not RGB: no ink is white, only black is black
    { "cmyk-sgray8", "DeviceCMYK", 4, { 0, 0, 0, 0, 0, 0, 0, 255 },
      "sgray_8", "monochrome", 2, { 255, 0 } },
    { "cmyk-srgb8", "DeviceCMYK", 4, { 0, 0, 0, 0, 0, 0, 0, 255 },
      "srgb_8", "color", 6, { 255, 255, 255, 0, 0, 0 } }
  };

  if (!mkdtemp(directory))
    return (1);
  for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i ++)
    failed |= run_case(directory, tests + i);
  rmdir(directory);
  return (failed);
}
