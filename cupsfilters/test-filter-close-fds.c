//
// Regression test: filter functions must close their input and output
// file descriptors when they are done, so that a caller which passes the
// write end of a pipe does not wait forever for the end of the data.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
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


#define WIDTH	16			// Page width in pixels
#define HEIGHT	16			// Page height in pixels


//
// 'quiet()' - Log function which logs nothing.
//

static void
quiet(void             *data,		// I - Unused
      cf_loglevel_t    level,		// I - Unused
      const char       *message,	// I - Unused
      ...)
{
  (void)data;
  (void)level;
  (void)message;
}


//
// 'write_pdf()' - Write a one-page raster-only PDF, usable as PDF and as
//                 PCLm input.
//

static int				// O - 0 on success
write_pdf(const char *filename)		// I - File name
{
  FILE		*fp;			// PDF file
  long		offsets[6],		// Object offsets
		xref;			// Cross-reference table offset
  int		i,			// Looping var
		failed;			// Write failed?
  static const unsigned char pixels[] = { 0, 255, 0 };
					// One green pixel
  static const char content[] = "q 72 0 0 72 0 0 cm /Image1 Do Q\n";
					// Page content


  if ((fp = fopen(filename, "wb")) == NULL)
    return (1);

  fputs("%PDF-1.4\n", fp);
  offsets[1] = ftell(fp);
  fputs("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n", fp);
  offsets[2] = ftell(fp);
  fputs("2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n", fp);
  offsets[3] = ftell(fp);
  fputs("3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 72 72] "
        "/Resources << /XObject << /Image1 4 0 R >> >> /Contents 5 0 R >>\n"
        "endobj\n", fp);
  offsets[4] = ftell(fp);
  fputs("4 0 obj\n<< /Type /XObject /Subtype /Image /Width 1 /Height 1 "
        "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Length 3 >>\nstream\n",
        fp);
  fwrite(pixels, 1, sizeof(pixels), fp);
  fputs("\nendstream\nendobj\n", fp);
  offsets[5] = ftell(fp);
  fprintf(fp, "5 0 obj\n<< /Length %zu >>\nstream\n%sendstream\nendobj\n",
          strlen(content), content);
  xref = ftell(fp);
  fputs("xref\n0 6\n0000000000 65535 f \n", fp);
  for (i = 1; i < 6; i ++)
    fprintf(fp, "%010ld 00000 n \n", offsets[i]);
  fprintf(fp, "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
          xref);

  failed = ferror(fp);
  if (fclose(fp))
    failed = 1;

  return (failed);
}


//
// 'write_pwg()' - Write a one-page PWG Raster file.
//

static int				// O - 0 on success
write_pwg(const char *filename)		// I - File name
{
  int			fd;		// File descriptor
  cups_raster_t		*ras;		// Raster stream
  cups_page_header_t	header;		// Page header
  unsigned char		line[WIDTH];	// One line of pixels
  unsigned		y;		// Current line


  if ((fd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
    return (1);

  if ((ras = cupsRasterOpen(fd, CUPS_RASTER_WRITE_PWG)) == NULL)
  {
    close(fd);
    return (1);
  }

  memset(&header, 0, sizeof(header));
  header.HWResolution[0]       = 72;
  header.HWResolution[1]       = 72;
  header.PageSize[0]           = WIDTH;
  header.PageSize[1]           = HEIGHT;
  header.cupsWidth             = WIDTH;
  header.cupsHeight            = HEIGHT;
  header.cupsBitsPerColor      = 8;
  header.cupsBitsPerPixel      = 8;
  header.cupsBytesPerLine      = WIDTH;
  header.cupsColorOrder        = CUPS_ORDER_CHUNKED;
  header.cupsColorSpace        = CUPS_CSPACE_SW;
  header.cupsNumColors         = 1;
  header.cupsInteger[0]        = 1;

  memset(line, 128, sizeof(line));

  cupsRasterWriteHeader(ras, &header);
  for (y = 0; y < HEIGHT; y ++)
    cupsRasterWritePixels(ras, line, sizeof(line));

  cupsRasterClose(ras);
  close(fd);

  return (0);
}


//
// 'run_filter()' - Run a filter function and check that it closed both
//                  file descriptors.
//

static int				// O - 1 if passed, 0 if failed
run_filter(const char           *name,	// I - Filter name
           cf_filter_function_t func,	// I - Filter function
           void                 *parameters,
					// I - Filter parameters
           const char           *input,	// I - Input file
           const char           *content_type,
					// I - Input format
           const char           *final_content_type,
					// I - Output format
           const char           *output)// I - Output file
{
  cf_filter_data_t	data;		// Filter data
  int			infd,		// Input file descriptor
			outfd,		// Output file descriptor
			ret,		// Filter status
			inopen,		// Input still open?
			outopen;	// Output still open?


  memset(&data, 0, sizeof(data));
  data.printer            = "test";
  data.job_id             = 1;
  data.job_user           = "user";
  data.job_title          = "title";
  data.copies             = 1;
  data.content_type       = (char *)content_type;
  data.final_content_type = (char *)final_content_type;
  data.logfunc            = quiet;

  infd  = open(input, O_RDONLY);
  outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (infd < 0 || outfd < 0)
  {
    printf("FAIL: %s: unable to open files\n", name);
    return (0);
  }

  ret = (func)(infd, outfd, 1, &data, parameters);

  inopen  = fcntl(infd, F_GETFD) != -1;
  outopen = fcntl(outfd, F_GETFD) != -1;
  if (inopen)
    close(infd);
  if (outopen)
    close(outfd);

  if (ret || inopen || outopen)
  {
    printf("FAIL: %s: status=%d, inputfd %s, outputfd %s\n", name, ret,
           inopen ? "open" : "closed", outopen ? "open" : "closed");
    return (0);
  }

  printf("PASS: %s\n", name);
  return (1);
}


//
// 'main()' - Run the filter functions which have to close their file
//            descriptors.
//

int					// O - Exit status
main(void)
{
  char			pdf[] = "/tmp/close-fds-XXXXXX.pdf",
			pwg[] = "/tmp/close-fds-XXXXXX.pwg",
			out[] = "/tmp/close-fds-XXXXXX.out";
  int			fd,		// Temporary file
			passed = 1;	// All tests passed?
  cf_filter_out_format_t pdf_format = CF_FILTER_OUT_FORMAT_PDF,
			pwg_format = CF_FILTER_OUT_FORMAT_PWG_RASTER;
					// Output formats


  if ((fd = mkstemps(pdf, 4)) < 0)
    return (1);
  close(fd);
  if ((fd = mkstemps(pwg, 4)) < 0)
    return (1);
  close(fd);
  if ((fd = mkstemps(out, 4)) < 0)
    return (1);
  close(fd);

  if (write_pdf(pdf) || write_pwg(pwg))
  {
    puts("FAIL: unable to write the input files");
    return (1);
  }

  passed &= run_filter("cfFilterPDFToPDF", cfFilterPDFToPDF, NULL, pdf,
		       "application/pdf", "application/pdf", out);
  passed &= run_filter("cfFilterPWGToPDF", cfFilterPWGToPDF, &pdf_format,
		       pwg, "image/pwg-raster", "application/pdf", out);
  passed &= run_filter("cfFilterPCLmToRaster", cfFilterPCLmToRaster,
		       &pwg_format, pdf, "application/PCLm", "image/pwg-raster",
		       out);

  unlink(pdf);
  unlink(pwg);
  unlink(out);

  return (passed ? 0 : 1);
}
