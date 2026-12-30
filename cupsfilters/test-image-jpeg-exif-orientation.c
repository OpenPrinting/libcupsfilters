//
// Test that _cfImageReadJPEG() applies the Exif Orientation of a JPEG
// image (issue #536) and reads its resolution.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//
// Each case writes a 32x16 grayscale JPEG made of 8x8 blocks of different
// gray levels (solid blocks keep their level through JPEG compression),
// with an Exif APP1 marker holding only the given Orientation, opens it with
// cfImageOpen() and checks the image size and the gray level at the center
// of every block where the orientation puts it.
//
// The resolution must come from the Exif data, or from the JFIF header if the
// Exif data has none.
//

#include <cupsfilters/image.h>
#include <jpeglib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TEST_WIDTH	32
#define TEST_HEIGHT	16
#define BLOCK		8


//
// 'block_level()' - Return the gray level of the block holding a pixel.
//

static int				// O - Gray level
block_level(int x,			// I - Column in the JPEG image
            int y)			// I - Row in the JPEG image
{
  return (20 + 30 * ((y / BLOCK) * (TEST_WIDTH / BLOCK) + x / BLOCK));
}


//
// 'write_jpeg()' - Write the test image with an Exif Orientation.
//
// An orientation of 0 writes no Exif marker, unless there is an Exif
// resolution unit: then the marker has a resolution of 236.22 instead.
//

static int				// O - 0 on success, -1 on error
write_jpeg(const char *filename,	// I - File to write
           int        orientation,	// I - Exif Orientation or 0
           int        little_endian,	// I - Write the Exif data little-endian
           int        jfif_unit,	// I - 0 = none, 1 = inch, 2 = cm
           int        jfif_density,	// I - Resolution in the JFIF header
           int        exif_unit)	// I - 0 = no resolution, 2 = inch, 3 = cm
{
  struct jpeg_compress_struct cinfo;	// Compressor
  struct jpeg_error_mgr	jerr;		// Error handler
  FILE			*fp;		// JPEG file
  JSAMPLE		row[TEST_WIDTH];// Row of pixels
  JSAMPROW		rowptr = row;	// Pointer to the row
  unsigned char		exif[32];	// Exif marker data
  int			x, y;		// Looping vars


  if ((fp = fopen(filename, "wb")) == NULL)
    return (-1);

  cinfo.err = jpeg_std_error(&jerr);
  jpeg_create_compress(&cinfo);
  jpeg_stdio_dest(&cinfo, fp);

  cinfo.image_width      = TEST_WIDTH;
  cinfo.image_height     = TEST_HEIGHT;
  cinfo.input_components = 1;
  cinfo.in_color_space   = JCS_GRAYSCALE;

  jpeg_set_defaults(&cinfo);
  jpeg_set_quality(&cinfo, 100, TRUE);
  cinfo.density_unit = (UINT8)jfif_unit;
  cinfo.X_density    = (UINT16)jfif_density;
  cinfo.Y_density    = (UINT16)jfif_density;
  jpeg_start_compress(&cinfo, TRUE);

  if (orientation)
  {
    // "Exif\0\0", a TIFF header and IFD0 with one entry: Orientation (0x0112),
    // SHORT, 1 value.
    static const unsigned char be[] =
    {
      'E', 'x', 'i', 'f', 0, 0,
      'M', 'M', 0, 42, 0, 0, 0, 8,
      0, 1,
      0x01, 0x12, 0, 3, 0, 0, 0, 1, 0, 0, 0, 0,
      0, 0, 0, 0
    };
    static const unsigned char le[] =
    {
      'E', 'x', 'i', 'f', 0, 0,
      'I', 'I', 42, 0, 8, 0, 0, 0,
      1, 0,
      0x12, 0x01, 3, 0, 1, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0
    };

    memcpy(exif, little_endian ? le : be, sizeof(exif));
    exif[little_endian ? 24 : 25] = (unsigned char)orientation;

    jpeg_write_marker(&cinfo, JPEG_APP0 + 1, exif, sizeof(exif));
  }
  else if (exif_unit)
  {
    // IFD0 with XResolution and YResolution, both 23622/100 at offset 50, and
    // ResolutionUnit
    unsigned char res[] =
    {
      'E', 'x', 'i', 'f', 0, 0,
      'M', 'M', 0, 42, 0, 0, 0, 8,
      0, 3,
      0x01, 0x1a, 0, 5, 0, 0, 0, 1, 0, 0, 0, 50,
      0x01, 0x1b, 0, 5, 0, 0, 0, 1, 0, 0, 0, 50,
      0x01, 0x28, 0, 3, 0, 0, 0, 1, 0, (unsigned char)exif_unit, 0, 0,
      0, 0, 0, 0,
      0, 0, 0x5c, 0x46, 0, 0, 0, 100
    };

    jpeg_write_marker(&cinfo, JPEG_APP0 + 1, res, sizeof(res));
  }

  for (y = 0; y < TEST_HEIGHT; y ++)
  {
    for (x = 0; x < TEST_WIDTH; x ++)
      row[x] = (JSAMPLE)block_level(x, y);

    jpeg_write_scanlines(&cinfo, &rowptr, 1);
  }

  jpeg_finish_compress(&cinfo);
  jpeg_destroy_compress(&cinfo);
  fclose(fp);

  return (0);
}


//
// 'check_orientation()' - Write a test image, read it back and check where
//                         its blocks are.
//

static int				// O - Number of failures
check_orientation(const char *filename,	// I - Scratch file
                  int        orientation,// I - Exif Orientation or 0
                  int        little_endian,// I - Exif data little-endian
                  int        applied)	// I - Orientation the image must get
{
  cf_image_t	*img;			// Image
  cf_ib_t	pixels[TEST_WIDTH];	// Row of the image
  int		width, height,		// Expected size of the image
		bx, by,			// Block
		x, y,			// Center of the block in the JPEG image
		ix, iy,			// The same pixel in the image
		level,			// Expected gray level
		failures = 0;		// Number of failures


  if (write_jpeg(filename, orientation, little_endian, 0, 1, 0))
  {
    printf("FAIL: Exif Orientation %d: unable to write %s\n", orientation,
           filename);
    return (1);
  }

  if ((img = cfImageOpen(filename, CF_IMAGE_WHITE, CF_IMAGE_WHITE, 100, 0,
			 NULL)) == NULL)
  {
    printf("FAIL: Exif Orientation %d: cfImageOpen() failed\n", orientation);
    return (1);
  }

  width  = applied >= 5 ? TEST_HEIGHT : TEST_WIDTH;
  height = applied >= 5 ? TEST_WIDTH : TEST_HEIGHT;

  if ((int)cfImageGetWidth(img) != width ||
      (int)cfImageGetHeight(img) != height)
  {
    printf("FAIL: Exif Orientation %d%s: image is %ux%u, expected %dx%d\n",
	   orientation, little_endian ? " (little-endian)" : "",
	   cfImageGetWidth(img), cfImageGetHeight(img), width, height);
    cfImageClose(img);
    return (1);
  }

  for (by = 0; by < TEST_HEIGHT / BLOCK; by ++)
    for (bx = 0; bx < TEST_WIDTH / BLOCK; bx ++)
    {
      x = bx * BLOCK + BLOCK / 2;
      y = by * BLOCK + BLOCK / 2;

      switch (applied)
      {
        case 2 :
	    ix = TEST_WIDTH - 1 - x;  iy = y;
	    break;
	case 3 :
	    ix = TEST_WIDTH - 1 - x;  iy = TEST_HEIGHT - 1 - y;
	    break;
	case 4 :
	    ix = x;                   iy = TEST_HEIGHT - 1 - y;
	    break;
	case 5 :
	    ix = y;                   iy = x;
	    break;
	case 6 :
	    ix = TEST_HEIGHT - 1 - y; iy = x;
	    break;
	case 7 :
	    ix = TEST_HEIGHT - 1 - y; iy = TEST_WIDTH - 1 - x;
	    break;
	case 8 :
	    ix = y;                   iy = TEST_WIDTH - 1 - x;
	    break;
	default :
	    ix = x;                   iy = y;
	    break;
      }

      level = block_level(x, y);

      if (cfImageGetRow(img, 0, iy, width, pixels) ||
          abs((int)pixels[ix] - level) > 6)
      {
	printf("FAIL: Exif Orientation %d%s: pixel (%d,%d) is %d, expected %d\n",
	       orientation, little_endian ? " (little-endian)" : "", ix, iy,
	       (int)pixels[ix], level);
	failures ++;
      }
    }

  cfImageClose(img);

  if (!failures)
    printf("PASS: Exif Orientation %d%s\n", orientation,
	   little_endian ? " (little-endian)" : "");

  return (failures);
}


//
// 'check_resolution()' - Write a test image with a resolution and read it back.
//

static int				// O - Number of failures
check_resolution(const char *filename,	// I - Scratch file
                 const char *name,	// I - Name of the case
                 int        orientation,// I - Exif Orientation or 0
                 int        jfif_unit,	// I - 0 = none, 1 = inch, 2 = cm
                 int        jfif_density,// I - Resolution in the JFIF header
                 int        exif_unit,	// I - 0 = no resolution, 2 = inch, 3 = cm
                 off_t      size,	// I - Size to pad the file to or 0
                 unsigned   ppi)	// I - Expected resolution
{
  cf_image_t	*img = NULL;		// Image
  unsigned	xppi = 0, yppi = 0;	// Resolution of the image


  if (!write_jpeg(filename, orientation, 0, jfif_unit, jfif_density,
                  exif_unit) &&
      (!size || !truncate(filename, size)) &&
      (img = cfImageOpen(filename, CF_IMAGE_WHITE, CF_IMAGE_WHITE, 100, 0,
			 NULL)) != NULL)
  {
    xppi = cfImageGetXPPI(img);
    yppi = cfImageGetYPPI(img);
    cfImageClose(img);
  }

  printf("%s: %s: %ux%u PPI, expected %u\n",
	 xppi == ppi && yppi == ppi ? "PASS" : "FAIL", name, xppi, yppi, ppi);

  return (xppi != ppi || yppi != ppi);
}


//
// 'main()' - Run the cases.
//

int					// O - Exit status
main(void)
{
  const char	*tmpdir = getenv("TMPDIR");	// Scratch directory
  char		filename[1024];		// Scratch file
  int		orientation,		// Exif Orientation
		failures = 0;		// Number of failures


  snprintf(filename, sizeof(filename), "%s/test-exif-orientation.jpg",
	   tmpdir ? tmpdir : "/tmp");

  // No Exif marker: the image as it is stored
  failures += check_orientation(filename, 0, 0, 1);

  for (orientation = 1; orientation <= 8; orientation ++)
    failures += check_orientation(filename, orientation, 0, orientation);

  failures += check_orientation(filename, 6, 1, 6);

  // Not a valid orientation: the image as it is stored
  failures += check_orientation(filename, 9, 0, 1);

  failures += check_resolution(filename, "JFIF 118 per cm", 0, 2, 118, 0, 0, 300);
  failures += check_resolution(filename,
			       "JFIF 600 per inch, Exif without resolution",
			       1, 1, 600, 0, 0, 600);
  failures += check_resolution(filename,
			       "JFIF 300 per inch, Exif 236.22 per inch",
			       0, 1, 300, 2, 0, 236);
  failures += check_resolution(filename,
			       "JFIF 300 per inch, Exif 236.22 per cm",
			       0, 1, 300, 3, 0, 600);
  // A file over the 5 MiB that are read for the Exif data
  failures += check_resolution(filename,
			       "6 MiB, JFIF 300 per inch, Exif 236.22 per cm",
			       0, 1, 300, 3, 6 * 1024 * 1024, 600);

  unlink(filename);

  return (failures ? 1 : 0);
}
