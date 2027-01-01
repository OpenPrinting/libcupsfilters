//
// Regression test: with CUPS Raster output, cfFilterImageToRaster() must
// deliver the whole printable area of the page, as the PDF to raster
// filters do, also when the image gets scaled to fit and so does not fill
// it in one direction (OpenPrinting/cups-filters#666).
//
// The page is A4 at 72 dpi with an unprintable margin of 4 mm at the top
// only, the images are black bitmaps printed with "print-scaling=fit".  An
// A4-shaped image gets scaled to the height of the printable area and so
// gets narrower than the page, a square one gets lower than the printable
// area.  The raster must still be the printable area, with the image at
// the position requested by the "position" option.
//
// Also check that a small image printed with "print-scaling=none" at an edge
// of the page does not get lost when it lies completely in the unprintable
// margin. It must be moved to the edge of the printable area, and the raster
// must still be the whole printable area.
//
// An image which is only partly in the margin must lose the part in the
// margin, not the opposite side.
//
// Every copy of a two-sided job must start on a new sheet, so a copy with an
// odd number of pages needs a blank page before the next copy.
//
// In 1-bit CUPS_ORDER_PLANAR output for CMYK, KCMY, YMCK, and KCMYcm, each
// plane must match CUPS_ORDER_BANDED pixel for pixel
// (OpenPrinting/libcupsfilters#654).
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <config.h>
#include <cupsfilters/filter.h>
#include <cupsfilters/image.h>
#include <cupsfilters/libcups2-private.h>
#include <cups/raster.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


#define PAGE_W	595.0f			// A4 width in points
#define PAGE_H	842.0f			// A4 height in points
#define TOP	11.34f			// 4 mm unprintable at the top
#define FABS(v)	((v) < 0 ? -(v) : (v))


//
// 'log_func()' - Show the filter's messages when TEST_VERBOSE is set.
//

static void
log_func(void          *data,		// I - Unused
	 cf_loglevel_t level,		// I - Log level
	 const char    *message,	// I - Message format
	 ...)
{
  va_list ap;				// Arguments


  (void)data;

  (void)level;

  if (!getenv("TEST_VERBOSE"))
    return;

  va_start(ap, message);
  vfprintf(stderr, message, ap);
  va_end(ap);
  putc('\n', stderr);
}


//
// 'put_be32()' - Write a 32-bit big-endian value.
//

static void
put_be32(FILE     *fp,			// I - File
	 unsigned v)			// I - Value
{
  putc((v >> 24) & 255, fp);
  putc((v >> 16) & 255, fp);
  putc((v >> 8) & 255, fp);
  putc(v & 255, fp);
}


//
// 'crc()' - Update the CRC-32 of a PNG chunk.
//

static unsigned				// O - New CRC
crc(unsigned            c,		// I - CRC so far
    const unsigned char *buf,		// I - Data
    size_t              len)		// I - Length of data
{
  size_t	i;			// Current byte
  int		k;			// Current bit


  for (i = 0; i < len; i ++)
  {
    c ^= buf[i];
    for (k = 0; k < 8; k ++)
      c = (c & 1) ? 0xedb88320U ^ (c >> 1) : c >> 1;
  }

  return (c);
}


//
// 'put_chunk()' - Write a PNG chunk.
//

static void
put_chunk(FILE                *fp,	// I - File
	  const char          *type,	// I - Chunk type
	  const unsigned char *buf,	// I - Chunk data
	  size_t              len)	// I - Length of chunk data
{
  unsigned c;				// CRC


  put_be32(fp, (unsigned)len);
  fwrite(type, 1, 4, fp);
  if (len > 0)
    fwrite(buf, 1, len, fp);
  c = crc(0xffffffffU, (const unsigned char *)type, 4);
  c = crc(c, buf, len);
  put_be32(fp, c ^ 0xffffffffU);
}


//
// 'write_png()' - Write an 8-bit gray PNG image, uncompressed
//                 ("stored" deflate block).  The image is black, or with
//                 GRADIENT 'r' or 'c' each pixel is 4 times its line or
//                 column number.
//

static int				// O - 0 on success
write_png(const char *filename,		// I - File name
          int        width,		// I - Width in pixels
          int        height,		// I - Height in pixels
          int        gradient,		// I - 0, 'r' or 'c'
          int        ppm)		// I - Pixels per meter, 2835 = 72 dpi
{
  FILE		*fp;			// File
  unsigned char	ihdr[13],		// IHDR data
		phys[9],		// pHYs data
		*idat;			// IDAT data
  size_t	raw = (size_t)(width + 1) * height,
					// Bytes of filtered image data
		len = 2 + 5 + raw + 4,	// Bytes of IDAT data
		i;			// Current byte
  unsigned	a = 1, b = 0;		// Adler-32 sums


  if ((idat = calloc(1, len)) == NULL)
    return (1);

  if ((fp = fopen(filename, "wb")) == NULL)
  {
    free(idat);
    return (1);
  }

  fwrite("\211PNG\r\n\032\n", 1, 8, fp);

  ihdr[0]  = 0;
  ihdr[1]  = 0;
  ihdr[2]  = (width >> 8) & 255;
  ihdr[3]  = width & 255;
  ihdr[4]  = 0;
  ihdr[5]  = 0;
  ihdr[6]  = (height >> 8) & 255;
  ihdr[7]  = height & 255;
  ihdr[8]  = 8;				// 8 bits
  ihdr[9]  = 0;				// Gray
  ihdr[10] = 0;
  ihdr[11] = 0;
  ihdr[12] = 0;
  put_chunk(fp, "IHDR", ihdr, sizeof(ihdr));

  phys[0] = 0; phys[1] = 0; phys[2] = (ppm >> 8) & 255; phys[3] = ppm & 255;
  phys[4] = 0; phys[5] = 0; phys[6] = (ppm >> 8) & 255; phys[7] = ppm & 255;
  phys[8] = 1;
  put_chunk(fp, "pHYs", phys, sizeof(phys));

  // zlib header, one final stored block with all rows (filter type 0 and
  // black or gradient pixels), Adler-32
  idat[0] = 0x78;
  idat[1] = 0x01;
  idat[2] = 1;
  idat[3] = raw & 255;
  idat[4] = (raw >> 8) & 255;
  idat[5] = ~raw & 255;
  idat[6] = (~raw >> 8) & 255;
  for (i = 0; i < raw; i ++)
  {
    if (gradient && i % (size_t)(width + 1))
      idat[7 + i] = 4 * (gradient == 'r' ? i / (size_t)(width + 1) :
			 i % (size_t)(width + 1) - 1);
    a = (a + idat[7 + i]) % 65521;
    b = (b + a) % 65521;
  }
  idat[7 + raw]     = (b >> 8) & 255;
  idat[7 + raw + 1] = b & 255;
  idat[7 + raw + 2] = (a >> 8) & 255;
  idat[7 + raw + 3] = a & 255;
  put_chunk(fp, "IDAT", idat, len);
  free(idat);

  put_chunk(fp, "IEND", NULL, 0);

  return (fclose(fp) != 0);
}


//
// 'write_rgb_stripes_png()' - Write a 128x16 8-bit RGB PNG with 8 vertical
//                             stripes (black, blue, green, red, cyan,
//                             magenta, yellow, white), uncompressed.
//

static int				// O - 0 on success
write_rgb_stripes_png(const char *filename,
					// I - File name
		      int        ppm)	// I - Pixels per meter, 2835 = 72 dpi
{
  static const unsigned char colors[8][3] =
  {					// RGB colors for the 8 stripes
    {   0,   0,   0 },			// Black
    {   0,   0, 255 },			// Blue
    {   0, 255,   0 },			// Green
    { 255,   0,   0 },			// Red
    {   0, 255, 255 },			// Cyan
    { 255,   0, 255 },			// Magenta
    { 255, 255,   0 },			// Yellow
    { 255, 255, 255 }			// White
  };
  const unsigned width = 128,		// Width in pixels (8 x 16)
		height = 16,		// Height in pixels
		stripe_w = 16;		// Width of each stripe
  FILE		*fp;			// File
  unsigned char	ihdr[13],		// IHDR data
		phys[9],		// pHYs data
		*idat,			// IDAT data
		*dst;			// Current pixel pointer
  size_t	row_bytes = (size_t)width * 3 + 1,
					// Bytes per filtered row
		raw = row_bytes * height,
					// Bytes of filtered image data
		len = 2 + 5 + raw + 4,	// Bytes of IDAT data
		i;			// Current byte
  unsigned	x, y,			// Current pixel
		uppm = (unsigned)ppm,	// Pixels per meter
		a = 1, b = 0;		// Adler-32 sums


  if ((idat = calloc(1, len)) == NULL)
    return (1);

  if ((fp = fopen(filename, "wb")) == NULL)
  {
    free(idat);
    return (1);
  }

  fwrite("\211PNG\r\n\032\n", 1, 8, fp);

  ihdr[0]  = 0;
  ihdr[1]  = 0;
  ihdr[2]  = (width >> 8) & 255;
  ihdr[3]  = width & 255;
  ihdr[4]  = 0;
  ihdr[5]  = 0;
  ihdr[6]  = (height >> 8) & 255;
  ihdr[7]  = height & 255;
  ihdr[8]  = 8;				// 8 bits
  ihdr[9]  = 2;				// RGB
  ihdr[10] = 0;
  ihdr[11] = 0;
  ihdr[12] = 0;
  put_chunk(fp, "IHDR", ihdr, sizeof(ihdr));

  phys[0] = (uppm >> 24) & 255;
  phys[1] = (uppm >> 16) & 255;
  phys[2] = (uppm >> 8) & 255;
  phys[3] = uppm & 255;
  phys[4] = (uppm >> 24) & 255;
  phys[5] = (uppm >> 16) & 255;
  phys[6] = (uppm >> 8) & 255;
  phys[7] = uppm & 255;
  phys[8] = 1;
  put_chunk(fp, "pHYs", phys, sizeof(phys));

  // zlib header, one final stored block with all rows (filter type 0 and
  // RGB stripe pixels), Adler-32
  idat[0] = 0x78;
  idat[1] = 0x01;
  idat[2] = 1;
  idat[3] = raw & 255;
  idat[4] = (raw >> 8) & 255;
  idat[5] = ~raw & 255;
  idat[6] = (~raw >> 8) & 255;
  dst = idat + 7;
  for (y = 0; y < height; y ++)
  {
    *dst++ = 0;				// Filter type 0 (None)
    for (x = 0; x < width; x ++)
    {
      unsigned s = x / stripe_w;	// Current stripe (0..7)

      *dst++ = colors[s][0];
      *dst++ = colors[s][1];
      *dst++ = colors[s][2];
    }
  }
  for (i = 0; i < raw; i ++)
  {
    a = (a + idat[7 + i]) % 65521U;
    b = (b + a) % 65521U;
  }
  idat[7 + raw]     = (b >> 8) & 255;
  idat[7 + raw + 1] = b & 255;
  idat[7 + raw + 2] = (a >> 8) & 255;
  idat[7 + raw + 3] = a & 255;
  put_chunk(fp, "IDAT", idat, len);
  free(idat);

  put_chunk(fp, "IEND", NULL, 0);

  return (fclose(fp) != 0);
}


//
// 'printer_attrs()' - Printer with only A4 paper and the given margins.
//

static ipp_t *				// O - Printer attributes
printer_attrs(int margin,		// I - Margin in 1/100 mm
	      int top)			// I - Top margin in 1/100 mm
{
  ipp_t	*attrs = ippNew(),		// Printer attributes
	*col,				// media-col value
	*size;				// media-size value


  size = ippNew();
  ippAddInteger(size, IPP_TAG_PRINTER, IPP_TAG_INTEGER, "x-dimension", 21000);
  ippAddInteger(size, IPP_TAG_PRINTER, IPP_TAG_INTEGER, "y-dimension", 29700);

  col = ippNew();
  ippAddCollection(col, IPP_TAG_PRINTER, "media-size", size);
  ippAddString(col, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "media-size-name", NULL,
	       "iso_a4_210x297mm");
  ippAddInteger(col, IPP_TAG_PRINTER, IPP_TAG_INTEGER, "media-bottom-margin",
		margin);
  ippAddInteger(col, IPP_TAG_PRINTER, IPP_TAG_INTEGER, "media-left-margin",
		margin);
  ippAddInteger(col, IPP_TAG_PRINTER, IPP_TAG_INTEGER, "media-right-margin",
		margin);
  ippAddInteger(col, IPP_TAG_PRINTER, IPP_TAG_INTEGER, "media-top-margin",
		top);

  ippAddCollection(attrs, IPP_TAG_PRINTER, "media-col-database", col);
  ippAddCollection(attrs, IPP_TAG_PRINTER, "media-col-default", col);
  ippAddString(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "media-default", NULL,
	       "iso_a4_210x297mm");
  ippAddString(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "media-supported",
	       NULL, "iso_a4_210x297mm");

  ippDelete(col);
  ippDelete(size);

  return (attrs);
}


//
// 'run_case()' - Print a WIDTH x HEIGHT image with the given "position"
//                option and check the page.  XPOS and YPOS are where the
//                image must be: -1 = left/bottom, 0 = centered, 1 =
//                right/top, 2 = filling the printable area in this
//                direction.
//

static int				// O - 1 if the case failed
run_case(const char *dir,		// I - Directory for the files
         int        width,		// I - Image width in pixels
         int        height,		// I - Image height in pixels
         const char *position,		// I - "position" option or NULL
         int        xpos,		// I - Expected horizontal position
         int        ypos)		// I - Expected vertical position
{
  char			input[1024],	// Input file
			output[1024],	// Output file
			name[256];	// Name of the case
  cf_filter_data_t	data;		// Filter data
  cups_page_header_t	sample,		// Page header settings
			header;		// Page header of the output
  cups_raster_t		*ras;		// Output raster stream
  unsigned char		*line;		// One line of output
  int			infd,		// Input file
			outfd,		// Output file
			ret,		// Exit status of the filter
			x, y,		// Current position
			left = -1,	// First black column
			right = -1,	// Last black column
			top = -1,	// First black line
			bottom = -1,	// Last black line
			pad[4],		// White left, right, top, bottom
			want[2],	// Expected position
			i,		// Looping var
			failed = 0;	// Did the case fail?
  unsigned		want_w,		// Expected width in pixels
			want_h;		// Expected height in pixels


  snprintf(name, sizeof(name), "%dx%d image, position=%s", width, height,
	   position ? position : "(default)");
  snprintf(input, sizeof(input), "%s/in.png", dir);
  snprintf(output, sizeof(output), "%s/out.ras", dir);

  if (write_png(input, width, height, 0, 2835))
  {
    printf("FAIL: %s: unable to write the test image\n", name);
    return (1);
  }

  //
  // 8-bit gray CUPS Raster at 72 dpi...
  //

  memset(&sample, 0, sizeof(sample));
  sample.HWResolution[0]  = 72;
  sample.HWResolution[1]  = 72;
  sample.cupsBitsPerColor = 8;
  sample.cupsBitsPerPixel = 8;
  sample.cupsColorOrder   = CUPS_ORDER_CHUNKED;
  sample.cupsColorSpace   = CUPS_CSPACE_SW;
  sample.cupsNumColors    = 1;

  memset(&data, 0, sizeof(data));
  data.content_type       = (char *)"image/png";
  data.final_content_type = (char *)"application/vnd.cups-raster";
  data.copies             = 1;
  data.header             = &sample;
  data.printer_attrs      = printer_attrs(0, 400);
  data.logfunc            = log_func;
  data.num_options        = cupsAddOption("print-scaling", "fit", 0,
					  &data.options);
  data.num_options        = cupsAddOption("media", "iso_a4_210x297mm",
					  data.num_options, &data.options);
  if (position)
    data.num_options      = cupsAddOption("position", position,
					  data.num_options, &data.options);

  if ((infd = open(input, O_RDONLY)) < 0)
  {
    perror(input);
    return (1);
  }
  if ((outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
  {
    perror(output);
    close(infd);
    return (1);
  }

  ret = cfFilterImageToRaster(infd, outfd, 1, &data, NULL);
  close(infd);
  close(outfd);
  cupsFreeOptions(data.num_options, data.options);
  ippDelete(data.printer_attrs);

  if (ret)
  {
    printf("FAIL: %s: cfFilterImageToRaster() returned %d\n", name, ret);
    return (1);
  }

  //
  // The page must be the printable area...
  //

  if ((infd = open(output, O_RDONLY)) < 0)
  {
    perror(output);
    return (1);
  }

  ras = cupsRasterOpen(infd, CUPS_RASTER_READ);
  if (!cupsRasterReadHeader(ras, &header))
  {
    printf("FAIL: %s: no page in the output\n", name);
    cupsRasterClose(ras);
    close(infd);
    return (1);
  }

  want_w = (unsigned)PAGE_W;
  want_h = (unsigned)(PAGE_H - TOP);

  if (header.cupsWidth + 1 < want_w || header.cupsWidth > want_w + 1 ||
      header.cupsHeight + 1 < want_h || header.cupsHeight > want_h + 1)
  {
    printf("FAIL: %s: raster is %ux%u pixels, expected the printable area "
	   "of %ux%u\n", name, header.cupsWidth, header.cupsHeight,
	   want_w, want_h);
    failed = 1;
  }

  if (FABS(header.cupsImagingBBox[0]) > 1.0 ||
      FABS(header.cupsImagingBBox[1]) > 1.0 ||
      FABS(header.cupsImagingBBox[2] - PAGE_W) > 1.0 ||
      FABS(header.cupsImagingBBox[3] - (PAGE_H - TOP)) > 1.0)
  {
    printf("FAIL: %s: cupsImagingBBox is [%.2f %.2f %.2f %.2f], expected "
	   "the printable area [0 0 %.2f %.2f]\n", name,
	   header.cupsImagingBBox[0], header.cupsImagingBBox[1],
	   header.cupsImagingBBox[2], header.cupsImagingBBox[3],
	   PAGE_W, PAGE_H - TOP);
    failed = 1;
  }

  //
  // Find the image (black pixels) on the page...
  //

  if ((line = malloc(header.cupsBytesPerLine)) == NULL)
  {
    cupsRasterClose(ras);
    close(infd);
    return (1);
  }

  for (y = 0; y < (int)header.cupsHeight; y ++)
  {
    if (cupsRasterReadPixels(ras, line, header.cupsBytesPerLine) <
	header.cupsBytesPerLine)
    {
      printf("FAIL: %s: short raster data\n", name);
      failed = 1;
      break;
    }

    for (x = 0; x < (int)header.cupsWidth; x ++)
      if (line[x] < 128)
      {
	if (top < 0)
	  top = y;
	bottom = y;
	if (left < 0 || x < left)
	  left = x;
	if (x > right)
	  right = x;
      }
  }

  free(line);
  cupsRasterClose(ras);
  close(infd);
  unlink(input);
  unlink(output);

  if (left < 0)
  {
    printf("FAIL: %s: image not found on the page\n", name);
    return (1);
  }

  pad[0]  = left;
  pad[1]  = (int)header.cupsWidth - 1 - right;
  pad[2]  = top;
  pad[3]  = (int)header.cupsHeight - 1 - bottom;
  want[0] = xpos;
  want[1] = ypos;

  for (i = 0; i < 2; i ++)
  {
    int	before = pad[2 * i],		// Space left/top
	after = pad[2 * i + 1],		// Space right/bottom
	ok;				// Is the position correct?

    switch (want[i])
    {
      case 2 :				// Image fills the area
	  ok = before <= 1 && after <= 1;
	  break;
      case -1 :				// Left or bottom
	  ok = i == 0 ? (before == 0 && after > 1) :
			(after == 0 && before > 1);
	  break;
      case 1 :				// Right or top
	  ok = i == 0 ? (after == 0 && before > 1) :
			(before == 0 && after > 1);
	  break;
      default :				// Centered
	  ok = before > 1 && abs(before - after) <= 1;
	  break;
    }

    if (!ok)
    {
      printf("FAIL: %s: image at columns %d to %d, lines %d to %d of the "
	     "%ux%u page, wrong %s position\n", name, left, right, top,
	     bottom, header.cupsWidth, header.cupsHeight,
	     i == 0 ? "horizontal" : "vertical");
      failed = 1;
    }
  }

  if (!failed)
    printf("PASS: %s\n", name);

  return (failed);
}


//
// 'run_margin_case()' - Print a 10x10 pixel image unscaled on a printer with
//                       4 mm unprintable margins at all edges. The whole image
//                       must be on the page, inside the printable area.
//

static int				// O - 1 if the case failed
run_margin_case(const char *dir,	// I - Directory for the files
                const char *position,	// I - "position" option
                const char *orientation)// I - "orientation-requested" option
{
  char			input[1024],	// Input file
			output[1024];	// Output file
  cf_filter_data_t	data;		// Filter data
  cups_page_header_t	sample,		// Page header settings
			header;		// Page header of the output
  cups_raster_t		*ras;		// Output raster stream
  unsigned char		*line;		// One line of output
  int			infd,		// Input file
			outfd,		// Output file
			ret,		// Exit status of the filter
			x, y,		// Current position
			black = 0,	// Number of black pixels
			failed = 0;	// Did the case fail?


  snprintf(input, sizeof(input), "%s/in.png", dir);
  snprintf(output, sizeof(output), "%s/out.ras", dir);

  if (write_png(input, 10, 10, 0, 2835))
  {
    printf("FAIL: margin, position=%s: unable to write the test image\n",
	   position);
    return (1);
  }

  memset(&sample, 0, sizeof(sample));
  sample.HWResolution[0]  = 72;
  sample.HWResolution[1]  = 72;
  sample.cupsBitsPerColor = 8;
  sample.cupsBitsPerPixel = 8;
  sample.cupsColorOrder   = CUPS_ORDER_CHUNKED;
  sample.cupsColorSpace   = CUPS_CSPACE_SW;
  sample.cupsNumColors    = 1;

  memset(&data, 0, sizeof(data));
  data.content_type       = (char *)"image/png";
  data.final_content_type = (char *)"application/vnd.cups-raster";
  data.copies             = 1;
  data.header             = &sample;
  data.printer_attrs      = printer_attrs(400, 400);
  data.logfunc            = log_func;
  data.num_options        = cupsAddOption("print-scaling", "none", 0,
					  &data.options);
  data.num_options        = cupsAddOption("media", "iso_a4_210x297mm",
					  data.num_options, &data.options);
  data.num_options        = cupsAddOption("position", position,
					  data.num_options, &data.options);
  data.num_options        = cupsAddOption("orientation-requested",
					  orientation, data.num_options,
					  &data.options);

  if ((infd = open(input, O_RDONLY)) < 0)
  {
    perror(input);
    return (1);
  }
  if ((outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
  {
    perror(output);
    close(infd);
    return (1);
  }

  ret = cfFilterImageToRaster(infd, outfd, 1, &data, NULL);
  close(infd);
  close(outfd);
  cupsFreeOptions(data.num_options, data.options);
  ippDelete(data.printer_attrs);

  if (ret)
  {
    printf("FAIL: margin, position=%s, orientation=%s: "
	   "cfFilterImageToRaster() returned %d\n", position, orientation, ret);
    return (1);
  }

  if ((infd = open(output, O_RDONLY)) < 0)
  {
    perror(output);
    return (1);
  }

  ras = cupsRasterOpen(infd, CUPS_RASTER_READ);
  if (!cupsRasterReadHeader(ras, &header))
  {
    printf("FAIL: margin, position=%s, orientation=%s: no page in the "
	   "output\n", position, orientation);
    cupsRasterClose(ras);
    close(infd);
    return (1);
  }

  //
  // Also without scaling the raster is the printable area...
  //

  if (header.cupsWidth != (unsigned)(PAGE_W - 2 * TOP) ||
      header.cupsHeight != (unsigned)(PAGE_H - 2 * TOP) ||
      header.cupsBytesPerLine != header.cupsWidth ||
      (line = malloc(header.cupsBytesPerLine)) == NULL)
  {
    printf("FAIL: margin, position=%s, orientation=%s: raster is %ux%u "
	   "pixels, expected the printable area of %ux%u\n", position,
	   orientation, header.cupsWidth, header.cupsHeight,
	   (unsigned)(PAGE_W - 2 * TOP), (unsigned)(PAGE_H - 2 * TOP));
    failed = 1;
  }
  else
  {
    for (y = 0; y < (int)header.cupsHeight; y ++)
      if (cupsRasterReadPixels(ras, line, header.cupsBytesPerLine) ==
	  header.cupsBytesPerLine)
	for (x = 0; x < (int)header.cupsWidth; x ++)
	  if (line[x] < 128)
	    black ++;

    free(line);

    if (black != 100)
    {
      printf("FAIL: margin, position=%s, orientation=%s: %d of 100 image "
	     "pixels on the page\n", position, orientation, black);
      failed = 1;
    }
  }

  if (header.cupsImagingBBox[0] < TOP - 0.1 ||
      header.cupsImagingBBox[1] < TOP - 0.1 ||
      header.cupsImagingBBox[2] > PAGE_W + 1.0 - TOP ||
      header.cupsImagingBBox[3] > PAGE_H + 1.0 - TOP)
  {
    printf("FAIL: margin, position=%s, orientation=%s: image at "
	   "[%.2f %.2f %.2f %.2f], not in the printable area\n", position,
	   orientation, header.cupsImagingBBox[0], header.cupsImagingBBox[1],
	   header.cupsImagingBBox[2], header.cupsImagingBBox[3]);
    failed = 1;
  }

  cupsRasterClose(ras);
  close(infd);
  unlink(input);
  unlink(output);

  if (!failed)
    printf("PASS: margin, position=%s, orientation=%s\n", position,
	   orientation);

  return (failed);
}


//
// 'print_page()' - Print a 60x60 pixel gradient image unscaled and read the
//                  page.  Returns the pixels (free them), or NULL on error.
//

static unsigned char *			// O - Pixels of the page
print_page(const char         *dir,	// I - Directory for the files
	   const char         *position,// I - "position" option
	   const char         *orientation,
					// I - "orientation-requested" option
	   int                gradient,	// I - 'r' or 'c'
	   int                margin,	// I - Margins in 1/100 mm
	   cups_page_header_t *header)	// O - Page header
{
  char			input[1024],	// Input file
			output[1024];	// Output file
  cf_filter_data_t	data;		// Filter data
  cups_page_header_t	sample;		// Page header settings
  cups_raster_t		*ras;		// Output raster stream
  unsigned char		*pixels = NULL;	// Pixels of the page
  unsigned		y;		// Current line
  int			infd,		// Input file
			outfd,		// Output file
			ret;		// Exit status of the filter


  snprintf(input, sizeof(input), "%s/in.png", dir);
  snprintf(output, sizeof(output), "%s/out.ras", dir);

  if (write_png(input, 60, 60, gradient, 2835))
    return (NULL);

  memset(&sample, 0, sizeof(sample));
  sample.HWResolution[0]  = 72;
  sample.HWResolution[1]  = 72;
  sample.cupsBitsPerColor = 8;
  sample.cupsBitsPerPixel = 8;
  sample.cupsColorOrder   = CUPS_ORDER_CHUNKED;
  sample.cupsColorSpace   = CUPS_CSPACE_SW;
  sample.cupsNumColors    = 1;

  memset(&data, 0, sizeof(data));
  data.content_type       = (char *)"image/png";
  data.final_content_type = (char *)"application/vnd.cups-raster";
  data.copies             = 1;
  data.header             = &sample;
  data.printer_attrs      = printer_attrs(margin, margin);
  data.logfunc            = log_func;
  data.num_options        = cupsAddOption("print-scaling", "none", 0,
					  &data.options);
  data.num_options        = cupsAddOption("media", "iso_a4_210x297mm",
					  data.num_options, &data.options);
  data.num_options        = cupsAddOption("position", position,
					  data.num_options, &data.options);
  data.num_options        = cupsAddOption("orientation-requested",
					  orientation, data.num_options,
					  &data.options);

  if ((infd = open(input, O_RDONLY)) < 0)
  {
    perror(input);
    cupsFreeOptions(data.num_options, data.options);
    ippDelete(data.printer_attrs);
    return (NULL);
  }
  if ((outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
  {
    perror(output);
    close(infd);
    cupsFreeOptions(data.num_options, data.options);
    ippDelete(data.printer_attrs);
    return (NULL);
  }

  ret = cfFilterImageToRaster(infd, outfd, 1, &data, NULL);
  close(infd);
  close(outfd);
  cupsFreeOptions(data.num_options, data.options);
  ippDelete(data.printer_attrs);

  if (ret || (infd = open(output, O_RDONLY)) < 0)
    return (NULL);

  ras = cupsRasterOpen(infd, CUPS_RASTER_READ);
  if (cupsRasterReadHeader(ras, header) && header->cupsBitsPerPixel == 8 &&
      header->cupsBytesPerLine == header->cupsWidth &&
      (pixels = malloc((size_t)header->cupsWidth * header->cupsHeight)) !=
      NULL)
  {
    for (y = 0; y < header->cupsHeight; y ++)
      if (cupsRasterReadPixels(ras, pixels + (size_t)y * header->cupsWidth,
			       header->cupsWidth) < header->cupsWidth)
      {
	free(pixels);
	pixels = NULL;
	break;
      }
  }

  cupsRasterClose(ras);
  close(infd);
  unlink(input);
  unlink(output);

  return (pixels);
}


//
// 'run_cut_case()' - Print a 60x60 pixel image unscaled at an edge of the
//                    page, once without margins and once with 4 mm
//                    unprintable margins, which hide a part of it.  Each
//                    pixel which is printed in both cases must be at the
//                    same place on the page.
//

static int				// O - 1 if the case failed
run_cut_case(const char *dir,		// I - Directory for the files
	     const char *position,	// I - "position" option
	     const char *orientation,	// I - "orientation-requested" option
	     int        gradient)	// I - 'r' or 'c'
{
  cups_page_header_t	full,		// Page header without margins
			cut;		// Page header with margins
  unsigned char		*fpix,		// Pixels without margins
			*cpix;		// Pixels with margins
  int			x, y,		// Position in the page with margins
			fx, fy,		// Same position without margins
			dx, dy,		// Offset between the two
			diff,		// Difference of two pixels
			compared = 0,	// Number of pixels compared
			wrong = 0,	// Number of wrong pixels
			failed = 0;	// Did the case fail?


  fpix = print_page(dir, position, orientation, gradient, 0, &full);
  cpix = print_page(dir, position, orientation, gradient, 400, &cut);

  if (!fpix || !cpix)
  {
    printf("FAIL: cut, position=%s, orientation=%s, %s: no page\n", position,
	   orientation, gradient == 'r' ? "lines" : "columns");
    free(fpix);
    free(cpix);
    return (1);
  }

  //
  // Both rasters are at 72 dpi, so one pixel is one point...
  //

  dx = (int)(cut.cupsImagingBBox[0] - full.cupsImagingBBox[0] + 0.5f);
  dy = (int)(full.cupsImagingBBox[3] - cut.cupsImagingBBox[3] + 0.5f);

  for (y = 0; y < (int)cut.cupsHeight; y ++)
    for (x = 0; x < (int)cut.cupsWidth; x ++)
    {
      fx = x + dx;
      fy = y + dy;
      if (cpix[y * cut.cupsWidth + x] == 255 || fx < 0 || fy < 0 ||
	  fx >= (int)full.cupsWidth || fy >= (int)full.cupsHeight)
	continue;

      compared ++;
      diff = cpix[y * cut.cupsWidth + x] - fpix[fy * full.cupsWidth + fx];
      if (diff < -8 || diff > 8)		// More than 2 pixels away
	wrong ++;
    }

  free(fpix);
  free(cpix);

  if (compared < 40 * 40 || wrong > 0)
  {
    printf("FAIL: cut, position=%s, orientation=%s, %s: %d of %d pixels "
	   "moved on the page\n", position, orientation,
	   gradient == 'r' ? "lines" : "columns", wrong, compared);
    failed = 1;
  }
  else
    printf("PASS: cut, position=%s, orientation=%s, %s\n", position,
	   orientation, gradient == 'r' ? "lines" : "columns");

  return (failed);
}


//
// 'run_copies_case()' - Print copies of an image and check the sequence of
//                       the pages: "x" is a page with the image, "-" a blank
//                       one.
//

static int				// O - 1 if the case failed
run_copies_case(const char *dir,	// I - Directory for the files
		int        height,	// I - Image height in pixels
		int        copies,	// I - Number of copies
		int        duplex,	// I - Two-sided job?
		const char *expected)	// I - Expected pages
{
  char			input[1024],	// Input file
			output[1024],	// Output file
			pages[16] = "";	// Pages of the output
  cf_filter_data_t	data;		// Filter data
  cups_page_header_t	sample,		// Page header settings
			header;		// Page header of the output
  cups_raster_t		*ras;		// Output raster stream
  unsigned char		*line;		// One line of output
  unsigned		x, y;		// Current position
  size_t		n;		// Number of pages
  int			infd,		// Input file
			outfd,		// Output file
			ret;		// Exit status of the filter


  snprintf(input, sizeof(input), "%s/in.png", dir);
  snprintf(output, sizeof(output), "%s/out.ras", dir);

  if (write_png(input, 40, height, 0, 2835))
  {
    printf("FAIL: copies: unable to write the test image\n");
    return (1);
  }

  memset(&sample, 0, sizeof(sample));
  sample.HWResolution[0]  = 72;
  sample.HWResolution[1]  = 72;
  sample.cupsBitsPerColor = 8;
  sample.cupsBitsPerPixel = 8;
  sample.cupsColorOrder   = CUPS_ORDER_CHUNKED;
  sample.cupsColorSpace   = CUPS_CSPACE_SW;
  sample.cupsNumColors    = 1;
  sample.Duplex           = duplex ? CUPS_TRUE : CUPS_FALSE;

  memset(&data, 0, sizeof(data));
  data.content_type       = (char *)"image/png";
  data.final_content_type = (char *)"application/vnd.cups-raster";
  data.copies             = copies;
  data.header             = &sample;
  data.printer_attrs      = printer_attrs(0, 0);
  data.logfunc            = log_func;
  data.num_options        = cupsAddOption("ppi", "72", 0, &data.options);
  data.num_options        = cupsAddOption("media", "iso_a4_210x297mm",
					  data.num_options, &data.options);

  infd  = open(input, O_RDONLY);
  outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  ret   = cfFilterImageToRaster(infd, outfd, 1, &data, NULL);
  close(infd);
  close(outfd);
  cupsFreeOptions(data.num_options, data.options);
  ippDelete(data.printer_attrs);

  if (ret || (infd = open(output, O_RDONLY)) < 0)
  {
    printf("FAIL: copies: cfFilterImageToRaster() returned %d\n", ret);
    return (1);
  }

  ras = cupsRasterOpen(infd, CUPS_RASTER_READ);
  for (n = 0; n < sizeof(pages) - 1 && cupsRasterReadHeader(ras, &header);
       n ++)
  {
    pages[n] = '-';
    if ((line = malloc(header.cupsBytesPerLine)) == NULL)
      break;
    for (y = 0; y < header.cupsHeight; y ++)
    {
      if (cupsRasterReadPixels(ras, line, header.cupsBytesPerLine) <
	  header.cupsBytesPerLine)
      {
	pages[n] = '?';			// Short raster data
	break;
      }
      for (x = 0; x < header.cupsBytesPerLine; x ++)
	if (line[x] < 128)
	  pages[n] = 'x';
    }
    free(line);
  }
  cupsRasterClose(ras);
  close(infd);
  unlink(input);
  unlink(output);

  ret = strcmp(pages, expected) != 0;
  printf("%s: %d copies, image height %d, %s: pages %s, expected %s\n",
	 ret ? "FAIL" : "PASS", copies, height,
	 duplex ? "two-sided" : "one-sided", pages, expected);

  return (ret);
}


//
// 'run_collate_case()' - Print hardware copies of a multi-page tiled image
//                        and check header.Collate for the given
//                        multiple-document-handling value.
//

static int				// O - 1 if the case failed
run_collate_case(const char *dir,	// I - Directory for the files
		 const char *handling,	// I - multiple-document-handling value
		 int        expected)	// I - Expected header.Collate value
{
  char			input[1024],	// Input file
			output[1024];	// Output file
  cf_filter_data_t	data;		// Filter data
  cups_page_header_t	sample,		// Page header settings
			header;		// Page header of the output
  cups_raster_t		*ras;		// Output raster stream
  unsigned char		*line;		// One line of output
  unsigned		y,		// Current line
			got_copies = 0;	// Observed header.NumCopies
  int			infd,		// Input file
			outfd,		// Output file
			pages = 0,	// Number of output pages
			got_collate = -1,
					// Observed header.Collate
			collate_bad = 0,// Any page with wrong header.Collate?
			copies_bad = 0,	// Any page with wrong header.NumCopies?
			short_data = 0,	// Short raster data?
			ret;		// Exit status of the filter


  snprintf(input, sizeof(input), "%s/in.png", dir);
  snprintf(output, sizeof(output), "%s/out.ras", dir);

  if (write_png(input, 40, 1200, 0, 2835))
  {
    printf("FAIL: multiple-document-handling=%s: unable to write the test "
	   "image\n", handling);
    return (1);
  }

  memset(&sample, 0, sizeof(sample));
  sample.HWResolution[0]  = 72;
  sample.HWResolution[1]  = 72;
  sample.cupsBitsPerColor = 8;
  sample.cupsBitsPerPixel = 8;
  sample.cupsColorOrder   = CUPS_ORDER_CHUNKED;
  sample.cupsColorSpace   = CUPS_CSPACE_SW;
  sample.cupsNumColors    = 1;

  memset(&data, 0, sizeof(data));
  data.content_type       = (char *)"image/png";
  data.final_content_type = (char *)"application/vnd.cups-raster";
  data.copies             = 2;
  data.header             = &sample;
  data.printer_attrs      = printer_attrs(0, 0);
  data.logfunc            = log_func;
  data.num_options        = cupsAddOption("ppi", "72", 0, &data.options);
  data.num_options        = cupsAddOption("media", "iso_a4_210x297mm",
					  data.num_options, &data.options);
  data.num_options        = cupsAddOption("hardware-copies", "true",
					  data.num_options, &data.options);
  data.num_options        = cupsAddOption("hardware-collate", "true",
					  data.num_options, &data.options);
  data.num_options        = cupsAddOption("multiple-document-handling",
					  handling, data.num_options,
					  &data.options);

  infd  = open(input, O_RDONLY);
  outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  ret   = cfFilterImageToRaster(infd, outfd, 1, &data, NULL);
  close(infd);
  close(outfd);
  cupsFreeOptions(data.num_options, data.options);
  ippDelete(data.printer_attrs);

  if (ret || (infd = open(output, O_RDONLY)) < 0)
  {
    printf("FAIL: multiple-document-handling=%s: cfFilterImageToRaster() "
	   "returned %d\n", handling, ret);
    unlink(input);
    unlink(output);
    return (1);
  }

  if ((ras = cupsRasterOpen(infd, CUPS_RASTER_READ)) == NULL)
  {
    printf("FAIL: multiple-document-handling=%s: unable to open raster "
	   "output\n", handling);
    close(infd);
    unlink(input);
    unlink(output);
    return (1);
  }

  while (cupsRasterReadHeader(ras, &header))
  {
    if (pages == 0)
    {
      got_collate = (int)header.Collate;
      got_copies  = header.NumCopies;
    }
    if ((int)header.Collate != expected)
    {
      got_collate = (int)header.Collate;
      collate_bad = 1;
    }
    if (header.NumCopies != 2)
    {
      got_copies = header.NumCopies;
      copies_bad = 1;
    }
    if ((line = malloc(header.cupsBytesPerLine)) == NULL)
    {
      short_data = 1;
      break;
    }
    for (y = 0; y < header.cupsHeight; y ++)
    {
      if (cupsRasterReadPixels(ras, line, header.cupsBytesPerLine) <
	  header.cupsBytesPerLine)
      {
	short_data = 1;
	break;
      }
    }
    free(line);
    pages ++;
    if (short_data)
      break;
  }
  cupsRasterClose(ras);
  close(infd);
  unlink(input);
  unlink(output);

  ret = pages != 2 || collate_bad || copies_bad || short_data;
  printf("%s: multiple-document-handling=%s: %d pages, NumCopies %u "
	 "(expected 2), Collate %d (expected %d)%s\n",
	 ret ? "FAIL" : "PASS", handling, pages, got_copies, got_collate,
	 expected, short_data ? " (short raster data)" : "");

  return (ret);
}


//
// 'run_resolution_case()' - Check that a 300 dpi image is not read as 299 dpi,
//                           as it would get resampled on a 300 dpi printer.
//

static int				// O - 1 if the case failed
run_resolution_case(const char *dir)	// I - Directory for the files
{
  char		input[1024];		// Input file
  cf_image_t	*img = NULL;		// Image
  unsigned	xppi = 0, yppi = 0;	// Resolution of the image


  snprintf(input, sizeof(input), "%s/in.png", dir);

  // 11811 pixels per meter are 299.9994 per inch
  if (!write_png(input, 10, 10, 0, 11811) &&
      (img = cfImageOpen(input, CF_IMAGE_WHITE, CF_IMAGE_WHITE, 100, 0,
			 NULL)) != NULL)
  {
    xppi = cfImageGetXPPI(img);
    yppi = cfImageGetYPPI(img);
    cfImageClose(img);
  }
  unlink(input);

  printf("%s: image with 11811 pixels per meter: %ux%u PPI, expected 300x300\n",
	 xppi == 300 && yppi == 300 ? "PASS" : "FAIL", xppi, yppi);

  return (xppi != 300 || yppi != 300);
}


//
// 'render_1bit_raster()' - Render an image to a 1-bit CUPS Raster file with
//                          the given color space and color order.
//

static int				// O - 0 on success
render_1bit_raster(const char    *input,// I - Input PNG file
		   const char    *output,
					// I - Output raster file
		   cups_cspace_t cspace,// I - Color space
		   cups_order_t  order,	// I - Color order
		   unsigned      num_colors)
					// I - Number of color components
{
  cf_filter_data_t	data;		// Filter data
  cups_page_header_t	sample;		// Page header settings
  int			infd,		// Input file
			outfd,		// Output file
			ret;		// Exit status of the filter


  memset(&sample, 0, sizeof(sample));
  sample.HWResolution[0]  = 72;
  sample.HWResolution[1]  = 72;
  sample.cupsBitsPerColor = 1;
  sample.cupsBitsPerPixel = 1;
  sample.cupsColorOrder   = order;
  sample.cupsColorSpace   = cspace;
  sample.cupsNumColors    = num_colors;

  memset(&data, 0, sizeof(data));
  data.content_type       = (char *)"image/png";
  data.final_content_type = (char *)"application/vnd.cups-raster";
  data.copies             = 1;
  data.header             = &sample;
  data.printer_attrs      = printer_attrs(0, 0);
  data.logfunc            = log_func;
  data.num_options        = cupsAddOption("print-scaling", "none", 0,
					  &data.options);
  data.num_options        = cupsAddOption("media", "iso_a4_210x297mm",
					  data.num_options, &data.options);
  data.num_options        = cupsAddOption("position", "top-left",
					  data.num_options, &data.options);
  data.num_options        = cupsAddOption("orientation-requested", "3",
					  data.num_options, &data.options);
  data.num_options        = cupsAddOption("gamma", "1000",
					  data.num_options, &data.options);

  if ((infd = open(input, O_RDONLY)) < 0)
  {
    perror(input);
    cupsFreeOptions(data.num_options, data.options);
    ippDelete(data.printer_attrs);
    return (1);
  }
  if ((outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
  {
    perror(output);
    close(infd);
    cupsFreeOptions(data.num_options, data.options);
    ippDelete(data.printer_attrs);
    return (1);
  }

  ret = cfFilterImageToRaster(infd, outfd, 1, &data, NULL);
  cupsFreeOptions(data.num_options, data.options);
  ippDelete(data.printer_attrs);

  return (ret);
}


//
// 'run_planar_case()' - Check that 1-bit CUPS_ORDER_PLANAR output for the
//                       given color space matches CUPS_ORDER_BANDED pixel
//                       for pixel and produces every expected ink mask
//                       (OpenPrinting/libcupsfilters#654).
//

static int				// O - 1 if the case failed
run_planar_case(const char     *dir,	// I - Directory for the files
		const char     *name,	// I - Name of the color space
		cups_cspace_t  cspace,	// I - Color space
		unsigned       num_colors,
					// I - Number of color planes
		const unsigned expected_masks[7])
					// I - Expected non-white ink masks
{
  char			input[1024],	// Input PNG file
			banded_out[1024],
					// Reference banded raster file
			planar_out[1024];
					// Planar raster file under test
  cups_page_header_t	bh, ph;		// Banded and planar page headers
  cups_raster_t		*ras = NULL;	// Raster stream
  unsigned char		*banded = NULL,	// Full banded page
			*line = NULL,	// One planar row
			seen[64] = { 0 };
					// Observed pixel ink masks
  unsigned		p, y, x,	// Looping vars
			planar_bpl,	// Bytes per planar row
			banded_bpl;	// Bytes per banded row
  int			infd = -1,	// Raster file descriptor
			failed = 0,	// Did the case fail?
			mismatches = 0;	// Number of mismatched rows
  size_t		i;		// Looping var


  snprintf(input, sizeof(input), "%s/in-rgb.png", dir);
  snprintf(banded_out, sizeof(banded_out), "%s/out-banded.ras", dir);
  snprintf(planar_out, sizeof(planar_out), "%s/out-planar.ras", dir);

  if (write_rgb_stripes_png(input, 2835))
  {
    printf("FAIL: planar %s: unable to write the test image\n", name);
    return (1);
  }

  if (render_1bit_raster(input, banded_out, cspace, CUPS_ORDER_BANDED,
			 num_colors) ||
      render_1bit_raster(input, planar_out, cspace, CUPS_ORDER_PLANAR,
			 num_colors))
  {
    printf("FAIL: planar %s: cfFilterImageToRaster() failed\n", name);
    failed = 1;
    goto done;
  }

  //
  // Read the reference CUPS_ORDER_BANDED page...
  //

  if ((infd = open(banded_out, O_RDONLY)) < 0 ||
      (ras = cupsRasterOpen(infd, CUPS_RASTER_READ)) == NULL ||
      !cupsRasterReadHeader(ras, &bh))
  {
    printf("FAIL: planar %s: unable to read banded raster\n", name);
    failed = 1;
    goto done;
  }

  if (num_colors == 0 || num_colors > 6 ||
      bh.cupsWidth == 0 || bh.cupsHeight == 0 ||
      bh.cupsColorOrder != CUPS_ORDER_BANDED ||
      bh.cupsBitsPerColor != 1 ||
      bh.cupsNumColors != num_colors ||
      bh.cupsBytesPerLine == 0 ||
      bh.cupsBytesPerLine % num_colors != 0)
  {
    printf("FAIL: planar %s: unexpected banded header (%ux%u, order %u, "
	   "bpc %u, colors %u, bpl %u)\n", name, bh.cupsWidth, bh.cupsHeight,
	   (unsigned)bh.cupsColorOrder, bh.cupsBitsPerColor, bh.cupsNumColors,
	   bh.cupsBytesPerLine);
    failed = 1;
    goto done;
  }

  banded_bpl = bh.cupsBytesPerLine;
  planar_bpl = banded_bpl / num_colors;
  if ((banded = malloc((size_t)bh.cupsHeight * banded_bpl)) == NULL)
  {
    printf("FAIL: planar %s: out of memory\n", name);
    failed = 1;
    goto done;
  }

  for (y = 0; y < bh.cupsHeight; y ++)
  {
    if (cupsRasterReadPixels(ras, banded + (size_t)y * banded_bpl,
			     banded_bpl) < banded_bpl)
    {
      printf("FAIL: planar %s: short banded raster data\n", name);
      failed = 1;
      goto done;
    }
  }

  cupsRasterClose(ras);
  ras = NULL;
  close(infd);
  infd = -1;

  //
  // Compare every plane and row of CUPS_ORDER_PLANAR against BANDED...
  //

  if ((infd = open(planar_out, O_RDONLY)) < 0 ||
      (ras = cupsRasterOpen(infd, CUPS_RASTER_READ)) == NULL ||
      !cupsRasterReadHeader(ras, &ph))
  {
    printf("FAIL: planar %s: unable to read planar raster\n", name);
    failed = 1;
    goto done;
  }

  if (ph.cupsWidth != bh.cupsWidth ||
      ph.cupsHeight != bh.cupsHeight ||
      ph.cupsColorOrder != CUPS_ORDER_PLANAR ||
      ph.cupsBitsPerColor != 1 ||
      ph.cupsNumColors != num_colors ||
      ph.cupsBytesPerLine != planar_bpl)
  {
    printf("FAIL: planar %s: unexpected planar header (%ux%u, order %u, "
	   "bpc %u, colors %u, bpl %u)\n", name, ph.cupsWidth, ph.cupsHeight,
	   (unsigned)ph.cupsColorOrder, ph.cupsBitsPerColor, ph.cupsNumColors,
	   ph.cupsBytesPerLine);
    failed = 1;
    goto done;
  }

  if ((line = malloc(planar_bpl)) == NULL)
  {
    printf("FAIL: planar %s: out of memory\n", name);
    failed = 1;
    goto done;
  }

  for (p = 0; p < num_colors; p ++)
  {
    for (y = 0; y < ph.cupsHeight; y ++)
    {
      const unsigned char *band_row = banded + (size_t)y * banded_bpl +
				      (size_t)p * planar_bpl;

      if (cupsRasterReadPixels(ras, line, planar_bpl) < planar_bpl)
      {
	printf("FAIL: planar %s: short planar raster data (plane %u row %u)\n",
	       name, p, y);
	failed = 1;
	goto done;
      }

      if (memcmp(line, band_row, planar_bpl) != 0)
      {
	if (mismatches == 0)
	  printf("FAIL: planar %s: plane %u row %u differs from banded\n",
		 name, p, y);
	mismatches ++;
	failed = 1;
      }
    }
  }

  //
  // Confirm every expected ink combination was actually exercised...
  //

  for (y = 0; y < bh.cupsHeight; y ++)
  {
    for (x = 0; x < bh.cupsWidth; x ++)
    {
      unsigned mask = 0;

      for (p = 0; p < num_colors; p ++)
      {
	const unsigned char *band_row = banded + (size_t)y * banded_bpl +
					(size_t)p * planar_bpl;

	if ((band_row[x >> 3] >> (7 - (x & 7))) & 1U)
	  mask |= 1U << (num_colors - 1 - p);
      }

      seen[mask] = 1;
    }
  }

  for (i = 0; i < 7; i ++)
  {
    if (!seen[expected_masks[i]])
    {
      printf("FAIL: planar %s: expected ink mask 0x%02x was not produced\n",
	     name, expected_masks[i]);
      failed = 1;
    }
  }

  if (!failed)
    printf("PASS: planar %s (%ux%u, %u planes)\n", name, ph.cupsWidth,
	   ph.cupsHeight, num_colors);
  else if (mismatches > 1)
    printf("FAIL: planar %s: %d rows differed from banded\n", name, mismatches);

 done:
  free(line);
  free(banded);
  if (ras)
    cupsRasterClose(ras);
  if (infd >= 0)
    close(infd);
  unlink(input);
  unlink(banded_out);
  unlink(planar_out);

  return (failed);
}


//
// 'main()' - Run the tests.
//

int					// O - Exit status
main(void)
{
  char	dir[] = "/tmp/test-imagetoraster-XXXXXX";
					// Directory for the files
  int	failed = 0;			// Any test failed?
  size_t i, j;				// Looping vars
  static const char * const positions[] =
  {					// Positions at the edges
    "top-left", "top", "top-right", "left", "right", "bottom-left", "bottom",
    "bottom-right"
  };
  static const char * const orientations[] =
  {					// Portrait, landscape, and reverse
    "3", "4", "5", "6"
  };
  static const unsigned cmyk_masks[7] =
  {					// K, B, G, R, C, M, Y
    0x01, 0x0c, 0x0a, 0x06, 0x08, 0x04, 0x02
  };
  static const unsigned kcmy_masks[7] =
  {					// K, B, G, R, C, M, Y
    0x08, 0x06, 0x05, 0x03, 0x04, 0x02, 0x01
  };
  static const unsigned ymck_masks[7] =
  {					// K, B, G, R, C, M, Y
    0x01, 0x06, 0x0a, 0x0c, 0x02, 0x04, 0x08
  };
#if CUPS_VERSION_MAJOR < 3
  static const unsigned kcmycm_masks[7] =
  {					// K, B, G, R, C, M, Y
    0x20, 0x11, 0x06, 0x0c, 0x10, 0x08, 0x04
  };
#endif // CUPS_VERSION_MAJOR < 3


  if (!mkdtemp(dir))
  {
    perror("mkdtemp");
    return (1);
  }

  //
  // A4-shaped image: scaled to the height of the printable area and so
  // narrower than the page...
  //

  failed |= run_case(dir, 210, 297, NULL, 0, 2);
  failed |= run_case(dir, 210, 297, "left", -1, 2);
  failed |= run_case(dir, 210, 297, "right", 1, 2);

  //
  // Square image: scaled to the width of the page and so lower than the
  // printable area...
  //

  failed |= run_case(dir, 200, 200, NULL, 2, 0);
  failed |= run_case(dir, 200, 200, "top", 2, 1);
  failed |= run_case(dir, 200, 200, "bottom", 2, -1);

  //
  // Image smaller than the unprintable margins...
  //

  for (i = 0; i < sizeof(orientations) / sizeof(orientations[0]); i ++)
    for (j = 0; j < sizeof(positions) / sizeof(positions[0]); j ++)
      failed |= run_margin_case(dir, positions[j], orientations[i]);

  //
  // Image partly in the unprintable margins...
  //

  for (i = 0; i < sizeof(orientations) / sizeof(orientations[0]); i ++)
    for (j = 0; j < sizeof(positions) / sizeof(positions[0]); j ++)
    {
      failed |= run_cut_case(dir, positions[j], orientations[i], 'r');
      failed |= run_cut_case(dir, positions[j], orientations[i], 'c');
    }

  //
  // Copies of an image of one page and of one of two pages...
  //

  failed |= run_copies_case(dir, 400, 3, 0, "xxx");
  failed |= run_copies_case(dir, 400, 3, 1, "x-x-x");
  failed |= run_copies_case(dir, 1200, 2, 1, "xxxx");

  //
  // Hardware copies of a two-page tiled image with
  // multiple-document-handling...
  //

  failed |= run_collate_case(dir, "separate-documents-collated-copies", 1);
  failed |= run_collate_case(dir, "separate-documents-uncollated-copies", 0);

  failed |= run_resolution_case(dir);

  //
  // 1-bit CUPS_ORDER_PLANAR ink planes for CMYK, KCMY, YMCK, and KCMYcm...
  //

  failed |= run_planar_case(dir, "CMYK", CUPS_CSPACE_CMYK, 4, cmyk_masks);
  failed |= run_planar_case(dir, "KCMY", CUPS_CSPACE_KCMY, 4, kcmy_masks);
  failed |= run_planar_case(dir, "YMCK", CUPS_CSPACE_YMCK, 4, ymck_masks);
#if CUPS_VERSION_MAJOR < 3
  failed |= run_planar_case(dir, "KCMYcm", CUPS_CSPACE_KCMYcm, 6, kcmycm_masks);
#else
  // libcups 3.x raster-stream.c rejects cupsBitsPerColor < 8 with
  // cupsNumColors > 4 in cups_raster_update(), so 1-bit KCMYcm raster headers
  // are rejected on write and read back.
  printf("SKIP: planar KCMYcm (rejected by libcups %d.x raster header check)\n",
	 CUPS_VERSION_MAJOR);
#endif // CUPS_VERSION_MAJOR < 3

  rmdir(dir);

  return (failed);
}
