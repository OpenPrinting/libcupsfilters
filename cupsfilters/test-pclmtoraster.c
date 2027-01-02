#include <config.h>
#include <cupsfilters/filter.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cups/raster.h>

/* === cupsfilters/test-pclmtoraster-stream-errors.c === */
//
// PCLm image stream failure regression tests (Issue #173).
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//



typedef struct
{
  const char *name;
  const char *filter;
  int height;
  int partial;
  int no_images;
  int fail;
} test_case_t;


static void
write_image(FILE *fp, int number, const char *filter, int height)
{
  static const unsigned char pixels[] = { 0, 255, 0 };

  fprintf(fp, "%d 0 obj\n<< /Type /XObject /Subtype /Image /Width 1 "
              "/Height %d /ColorSpace /DeviceRGB /BitsPerComponent 8 ",
          number, height);
  if (filter)
    fprintf(fp, "/Filter /%s ", filter);
  fprintf(fp, "/Length 3 >>\nstream\n");
  fwrite(pixels, 1, sizeof(pixels), fp);
  fprintf(fp, "\nendstream\nendobj\n");
}


static int
write_pdf(const char *filename, const test_case_t *test)
{
  FILE *fp = fopen(filename, "wb");
  long offsets[7], xref;
  int i, count = test->partial ? 7 : 6;
  int failed;
  const char *content = test->no_images ? "" : "q 72 0 0 72 0 0 cm /Image1 Do Q\n";

  if (!fp)
    return (1);
  fprintf(fp, "%%PDF-1.4\n");
  offsets[1] = ftell(fp);
  fprintf(fp, "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
  offsets[2] = ftell(fp);
  fprintf(fp, "2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n");
  offsets[3] = ftell(fp);
  fprintf(fp, "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 72 72] "
              "/Resources << /XObject << ");
  if (!test->no_images)
    fprintf(fp, "/Image1 4 0 R ");
  if (test->partial)
    fprintf(fp, "/Image2 6 0 R ");
  fprintf(fp, ">> >> /Contents 5 0 R >>\nendobj\n");
  offsets[4] = ftell(fp);
  write_image(fp, 4, test->partial ? NULL : test->filter, test->height);
  offsets[5] = ftell(fp);
  fprintf(fp, "5 0 obj\n<< /Length %zu >>\nstream\n%sendstream\nendobj\n",
          strlen(content), content);
  if (test->partial)
  {
    offsets[6] = ftell(fp);
    write_image(fp, 6, test->filter, 1);
  }
  xref = ftell(fp);
  fprintf(fp, "xref\n0 %d\n0000000000 65535 f \n", count);
  for (i = 1; i < count; i ++)
    fprintf(fp, "%010ld 00000 n \n", offsets[i]);
  fprintf(fp, "trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
          count, xref);
  failed = ferror(fp);
  if (fclose(fp))
    failed = 1;
  return (failed);
}


static int
run_case(const char *directory, const test_case_t *test)
{
  char input[1024], output[1024];
  cf_filter_data_t data;
  cf_filter_out_format_t format = CF_FILTER_OUT_FORMAT_PWG_RASTER;
  struct stat st;
  int inputfd, outputfd, status, failed;

  snprintf(input, sizeof(input), "%s/%s.pdf", directory, test->name);
  snprintf(output, sizeof(output), "%s/%s.pwg", directory, test->name);
  if (write_pdf(input, test))
    return (1);
  inputfd = open(input, O_RDONLY);
  outputfd = open(output, O_CREAT | O_TRUNC | O_WRONLY, 0600);
  if (inputfd < 0 || outputfd < 0)
  {
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0)
      close(outputfd);
    unlink(input);
    unlink(output);
    return (1);
  }
  memset(&data, 0, sizeof(data));
  data.copies = 1;
  data.content_type = "application/PCLm";
  data.final_content_type = "image/pwg-raster";
  status = cfFilterPCLmToRaster(inputfd, outputfd, 1, &data, &format);
  close(outputfd);
  failed = test->fail ? status == 0 : status != 0;
  if (!test->fail && (stat(output, &st) || st.st_size <= 4))
    failed = 1;
  printf("%s: status=%d, expected %s: %s\n", test->name, status,
         test->fail ? "failure" : "success", failed ? "FAIL" : "PASS");
  unlink(input);
  unlink(output);
  return (failed);
}


static int
test_pclmtoraster_stream_errors_run(void)
{
  char directory[] = "pclm-stream-errors.XXXXXX";
  size_t i;
  int failed = 0;
  static const test_case_t tests[] =
  {
    { "valid", NULL, 1, 0, 0, 0 },
    { "unsupported-filter", "Unsupported", 1, 0, 0, 1 },
    { "decode-error", "FlateDecode", 1, 0, 0, 1 },
    { "short-stream", NULL, 2, 0, 0, 1 },
    { "partial-read", "Unsupported", 1, 1, 0, 1 },
    { "no-images", NULL, 1, 0, 1, 1 }
  };

  if (!mkdtemp(directory))
    return (1);
  for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i ++)
    failed |= run_case(directory, tests + i);
  if (rmdir(directory))
    failed = 1;
  return (failed);
}

/* === cupsfilters/test-pclmtoraster-colorspace.c === */
//
// PCLm image color space regression test: the color space of the image
// XObject (DeviceGray, DeviceCMYK) has to be honored when converting to
// raster.  The same for PWG Raster input and raster drivers.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//

#include <cupsfilters/libcups2-private.h>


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
} colorspace_test_case_t;


typedef struct
{
  const char *name;
  cups_cspace_t in_cspace;		// Color space of the PWG Raster input
  unsigned in_bits;			// Bits per color of the input
  unsigned in_width;			// Width of the input, 10 fill the page
  cups_cspace_t cspace;			// Color space for the driver
  unsigned bits;			// Bits per color for the driver
  cups_order_t order;			// Color order for the driver
  unsigned resolution;			// Resolution for the driver
  unsigned bytes;			// Bytes per line expected in the output
  const char *expected;			// Expected output lines
} pwg_case_t;


static int
colorspace_write_pdf(const char *filename, const colorspace_test_case_t *test)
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
colorspace_run_case(const char *directory, const colorspace_test_case_t *test)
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
  if (colorspace_write_pdf(input, test))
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


static int
run_pwg_case(const char *directory, const pwg_case_t *test)
{
  char input[1024], output[1024];
  cf_filter_data_t data;
  cups_raster_t *ras;
  cups_page_header_t in, header;
  unsigned char line[32];
  unsigned x, y = 0;
  int fd, outputfd, status, failed = 1;

  // 10x4 points at 72 dpi, left half black, right half white
  memset(&in, 0, sizeof(in));
  in.HWResolution[0] = in.HWResolution[1] = 72;
  in.PageSize[0] = 10;
  in.cupsWidth = test->in_width;
  in.PageSize[1] = in.cupsHeight = 4;
  in.cupsColorSpace = test->in_cspace;
  in.cupsNumColors = test->in_cspace == CUPS_CSPACE_SRGB ? 3 : 1;
  in.cupsBitsPerColor = test->in_bits;
  in.cupsBitsPerPixel = in.cupsNumColors * test->in_bits;
  in.cupsBytesPerLine = (in.cupsWidth * in.cupsBitsPerPixel + 7) / 8;
  memset(line, 0, sizeof(line));
  for (x = 0; x < in.cupsWidth * in.cupsBitsPerPixel; x ++)
    if ((x < 5 * in.cupsBitsPerPixel) == (test->in_cspace == CUPS_CSPACE_K))
      line[x / 8] |= 0x80 >> (x & 7);

  snprintf(input, sizeof(input), "%s/%s.pwg", directory, test->name);
  snprintf(output, sizeof(output), "%s/%s.ras", directory, test->name);
  if ((fd = open(input, O_CREAT | O_TRUNC | O_WRONLY, 0600)) < 0 ||
      (ras = cupsRasterOpen(fd, CUPS_RASTER_WRITE_PWG)) == NULL)
    return (1);
  cupsRasterWriteHeader(ras, &in);
  for (y = 0; y < in.cupsHeight; y ++)
    cupsRasterWritePixels(ras, line, in.cupsBytesPerLine);
  cupsRasterClose(ras);
  close(fd);

  header = in;
  header.HWResolution[0] = header.HWResolution[1] = test->resolution;
  header.cupsColorSpace = test->cspace;
  header.cupsColorOrder = test->order;
  header.cupsNumColors = test->cspace == CUPS_CSPACE_CMYK ? 4 :
			 test->cspace == CUPS_CSPACE_RGB ? 3 : 1;
  header.cupsBitsPerColor = test->bits;
  header.cupsBitsPerPixel = test->bits;

  memset(&data, 0, sizeof(data));
  data.copies = 1;
  data.content_type = "image/pwg-raster";
  data.final_content_type = "application/vnd.cups-raster";
  data.header = &header;
  data.logfunc = cfCUPSLogFunc;
  fd = open(input, O_RDONLY);
  outputfd = open(output, O_CREAT | O_TRUNC | O_WRONLY, 0600);
  if (fd < 0 || outputfd < 0)
    return (1);
  status = cfFilterPWGToRaster(fd, outputfd, 1, &data, NULL);

  y = 0;
  if (status == 0 && (fd = open(output, O_RDONLY)) >= 0)
  {
    ras = cupsRasterOpen(fd, CUPS_RASTER_READ);
    if (ras && cupsRasterReadHeader(ras, &header) &&
	header.cupsHeight == 4 * test->resolution / 72 &&
	header.cupsBytesPerLine == test->bytes)
    {
      for (failed = 0; !failed && y < header.cupsHeight; y ++)
	failed = cupsRasterReadPixels(ras, line, test->bytes) != test->bytes ||
		 memcmp(line, test->expected, test->bytes);
    }
    if (ras)
      cupsRasterClose(ras);
    close(fd);
  }
  printf("%s: status=%d, %u lines: %s\n", test->name, status, y,
	 failed ? "FAIL" : "PASS");
  unlink(input);
  unlink(output);
  return (failed);
}


static int
test_pclmtoraster_colorspace_run(void)
{
  char directory[] = "pclm-colorspace.XXXXXX";
  size_t i;
  int failed = 0;
  static const colorspace_test_case_t tests[] =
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
  static const pwg_case_t pwg_tests[] =
  {
    { "rgb-rgb8-banded", CUPS_CSPACE_SRGB, 8, 10, CUPS_CSPACE_RGB, 8,
      CUPS_ORDER_BANDED, 72, 30,
      "\0\0\0\0\0\377\377\377\377\377\0\0\0\0\0\377\377\377\377\377"
      "\0\0\0\0\0\377\377\377\377\377" },
    { "rgb-cmyk1-banded", CUPS_CSPACE_SRGB, 8, 10, CUPS_CSPACE_CMYK, 1,
      CUPS_ORDER_BANDED, 72, 8, "\0\0\0\0\0\0\370\0" }
  };

  if (!mkdtemp(directory))
    return (1);
  for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i ++)
    failed |= colorspace_run_case(directory, tests + i);
  for (i = 0; i < sizeof(pwg_tests) / sizeof(pwg_tests[0]); i ++)
    failed |= run_pwg_case(directory, pwg_tests + i);
  rmdir(directory);
  return (failed);
}

int
main(void)
{
  int status = 0;

  status |= test_pclmtoraster_stream_errors_run();
  status |= test_pclmtoraster_colorspace_run();

  return (status ? 1 : 0);
}
