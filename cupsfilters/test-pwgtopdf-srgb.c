//
// Regression test: cfFilterPWGToPDF() must give every page of an sRGB
// raster a valid ICC-based color space.  The first page got DeviceRGB
// and the following pages no color space at all, so PDF readers drew
// them blank.  The pages must also keep the device color spaces, as PDFio
// 1.6.0 and newer add calibrated default color spaces to new pages.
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
#include <pdfio.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


#define PAGES	3			// Pages in the raster
#define WIDTH	16			// Page width in pixels
#define HEIGHT	16			// Page height in pixels


//
// 'quiet()' - Log function which logs nothing.
//

static void
quiet(void          *data,		// I - Unused
      cf_loglevel_t level,		// I - Unused
      const char    *message,		// I - Unused
      ...)
{
  (void)data;
  (void)level;
  (void)message;
}


//
// 'write_pwg()' - Write a PWG Raster file with PAGES sRGB pages.
//

static int				// O - 0 on success
write_pwg(const char *filename)		// I - File name
{
  int			fd;		// File descriptor
  cups_raster_t		*ras;		// Raster stream
  cups_page_header_t	header;		// Page header
  unsigned char		line[WIDTH * 3];// One line of pixels
  int			page;		// Current page
  unsigned		y;		// Current line


  if ((fd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
    return (1);

  if ((ras = cupsRasterOpen(fd, CUPS_RASTER_WRITE_PWG)) == NULL)
  {
    close(fd);
    return (1);
  }

  memset(&header, 0, sizeof(header));
  header.HWResolution[0]  = 72;
  header.HWResolution[1]  = 72;
  header.PageSize[0]      = WIDTH;
  header.PageSize[1]      = HEIGHT;
  header.cupsWidth        = WIDTH;
  header.cupsHeight       = HEIGHT;
  header.cupsBitsPerColor = 8;
  header.cupsBitsPerPixel = 24;
  header.cupsBytesPerLine = sizeof(line);
  header.cupsColorOrder   = CUPS_ORDER_CHUNKED;
  header.cupsColorSpace   = CUPS_CSPACE_SRGB;
  header.cupsNumColors    = 3;
  header.cupsInteger[0]   = PAGES;

  memset(line, 128, sizeof(line));

  for (page = 0; page < PAGES; page ++)
  {
    cupsRasterWriteHeader(ras, &header);
    for (y = 0; y < HEIGHT; y ++)
      cupsRasterWritePixels(ras, line, sizeof(line));
  }

  cupsRasterClose(ras);
  close(fd);

  return (0);
}


//
// 'image_cb()' - Remember the first image of a page.
//

static bool				// O - `false` to stop
image_cb(pdfio_dict_t *dict,		// I - XObject dictionary
         const char   *key,		// I - XObject name
         void         *data)		// I - Pointer to image object
{
  *(pdfio_obj_t **)data = pdfioDictGetObj(dict, key);

  return (false);
}


//
// 'check_page()' - Check the color space of the image on a page.
//

static int				// O - 1 if valid, 0 if not
check_page(pdfio_file_t *pdf,		// I - PDF file
           size_t       n)		// I - Page number, starting at 0
{
  pdfio_obj_t		*page = pdfioFileGetPage(pdf, n),
					// Page
			*image = NULL,	// Image on the page
			*profile;	// ICC profile
  pdfio_dict_t		*resources,	// Page resources
			*defaults,	// Default color spaces of the page
			*xobjects;	// XObjects of the page
  pdfio_array_t		*cs;		// Image color space
  pdfio_stream_t	*st;		// ICC profile stream
  unsigned char		buffer[40];	// Start of the ICC profile
  const char		*name;		// Color space family


  if ((resources = pdfioDictGetDict(pdfioObjGetDict(page), "Resources")) == NULL ||
      (xobjects = pdfioDictGetDict(resources, "XObject")) == NULL)
  {
    printf("FAIL: page %u: no XObject resources\n", (unsigned)n + 1);
    return (0);
  }

  if ((defaults = pdfioDictGetDict(resources, "ColorSpace")) == NULL ||
      (name = pdfioDictGetName(defaults, "DefaultCMYK")) == NULL ||
      strcmp(name, "DeviceCMYK") ||
      (name = pdfioDictGetName(defaults, "DefaultGray")) == NULL ||
      strcmp(name, "DeviceGray") ||
      (name = pdfioDictGetName(defaults, "DefaultRGB")) == NULL ||
      strcmp(name, "DeviceRGB"))
  {
    printf("FAIL: page %u: device color spaces are replaced\n",
           (unsigned)n + 1);
    return (0);
  }

  pdfioDictIterateKeys(xobjects, image_cb, &image);

  if ((cs = pdfioDictGetArray(pdfioObjGetDict(image), "ColorSpace")) == NULL ||
      (name = pdfioArrayGetName(cs, 0)) == NULL || strcmp(name, "ICCBased") ||
      (profile = pdfioArrayGetObj(cs, 1)) == NULL)
  {
    printf("FAIL: page %u: image has no ICCBased color space\n",
           (unsigned)n + 1);
    return (0);
  }

  if (pdfioDictGetNumber(pdfioObjGetDict(profile), "N") != 3)
  {
    printf("FAIL: page %u: ICC profile /N is not 3\n", (unsigned)n + 1);
    return (0);
  }

  // A valid ICC profile has the signature "acsp" at offset 36.
  if ((st = pdfioObjOpenStream(profile, true)) == NULL ||
      pdfioStreamRead(st, buffer, sizeof(buffer)) != sizeof(buffer) ||
      memcmp(buffer + 36, "acsp", 4))
  {
    printf("FAIL: page %u: ICC profile data is not readable\n",
           (unsigned)n + 1);
    if (st)
      pdfioStreamClose(st);
    return (0);
  }

  pdfioStreamClose(st);

  return (1);
}


//
// 'main()' - Convert an sRGB raster and check every page.
//

int					// O - Exit status
test_pwgtopdf_srgb(void)
{
  char			pwg[] = "/tmp/pwgtopdf-srgb-XXXXXX.pwg",
			out[] = "/tmp/pwgtopdf-srgb-XXXXXX.pdf";
  int			fd,		// Temporary file
			infd,		// Input file
			outfd,		// Output file
			ret,		// Filter status
			passed = 1;	// All tests passed?
  cf_filter_data_t	data;		// Filter data
  cf_filter_out_format_t format = CF_FILTER_OUT_FORMAT_PDF;
					// Output format
  pdfio_file_t		*pdf;		// Output PDF
  size_t		i;		// Looping var


  if ((fd = mkstemps(pwg, 4)) < 0)
    return (1);
  close(fd);
  if ((fd = mkstemps(out, 4)) < 0)
    return (1);
  close(fd);

  if (write_pwg(pwg))
  {
    puts("FAIL: unable to write the input file");
    return (1);
  }

  memset(&data, 0, sizeof(data));
  data.printer            = "test";
  data.job_id             = 1;
  data.job_user           = "user";
  data.job_title          = "title";
  data.copies             = 1;
  data.content_type       = "image/pwg-raster";
  data.final_content_type = "application/pdf";
  data.logfunc            = quiet;

  infd  = open(pwg, O_RDONLY);
  outfd = open(out, O_WRONLY | O_TRUNC);
  ret   = cfFilterPWGToPDF(infd, outfd, 1, &data, &format);

  if (ret)
  {
    printf("FAIL: cfFilterPWGToPDF returned %d\n", ret);
    passed = 0;
  }
  else if ((pdf = pdfioFileOpen(out, NULL, NULL, NULL, NULL)) == NULL)
  {
    puts("FAIL: unable to open the output PDF");
    passed = 0;
  }
  else
  {
    if (pdfioFileGetNumPages(pdf) != PAGES)
    {
      printf("FAIL: %u pages instead of %d\n",
             (unsigned)pdfioFileGetNumPages(pdf), PAGES);
      passed = 0;
    }

    for (i = 0; i < pdfioFileGetNumPages(pdf); i ++)
      passed &= check_page(pdf, i);

    pdfioFileClose(pdf);
  }

  if (passed)
    puts("PASS: all pages have a valid sRGB ICC color space and keep the device color spaces");

  unlink(pwg);
  unlink(out);

  return (passed ? 0 : 1);
}
