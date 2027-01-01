//
// Dither test program for libcupsfilters.
//
// Try the following:
//
//       testdither 0 255 > filename.ppm
//       testdither 0 127 255 > filename.ppm
//       testdither 0 85 170 255 > filename.ppm
//       testdither 0 63 127 170 198 227 255 > filename.ppm
//       testdither 0 210 383 > filename.ppm
//       testdither 0 82 255 > filename.ppm
//
// Copyright 2007-2011 by Apple Inc.
// Copyright 1993-2005 by Easy Software Products.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//
// Contents:
//
//   check_logtable_ranges() - Verify clamped and upper-tail logtable entries.
//   main()                  - Test dithering and output a PPM file.
//   usage()                 - Show program usage...
//

//
// Include necessary headers.
//

#include "driver.h"
#include <config.h>
#include <string.h>
#include <ctype.h>

cf_logfunc_t logfunc = cfCUPSLogFunc;    // Log function
void         *ld = NULL;                 // Log function data


//
// Local functions...
//

static int	check_logtable_ranges(void);
void		usage(void);


//
// 'main()' - Test dithering and output a PPM file.
//

int				// O - Exit status
main(int  argc,			// I - Number of command-line arguments
     char *argv[])		// I - Command-line arguments
{
  int		x, y;		// Current coordinate in image
  short		line[512];	// Line to dither
  unsigned char	pixels[512],	// Dither pixels
		*pixptr;	// Pointer in line
  int		output;		// Output pixel
  cf_lut_t	*lut;		// Dither lookup table
  cf_dither_t	*dither;	// Dither state
  int		nlutvals;	// Number of lookup values
  float		lutvals[16];	// Lookup values
  int		pixvals[16];	// Pixel values


  //
  // See if we have lookup table values on the command-line...
  //

  if (argc > 1)
  {
    //
    // Yes, collect them...
    //

    nlutvals = 0;

    for (x = 1; x < argc; x ++)
      if (isdigit(argv[x][0]) && nlutvals < 16)
      {
        pixvals[nlutvals] = atoi(argv[x]);
        lutvals[nlutvals] = atof(argv[x]) / 255.0;
	nlutvals ++;
      }
      else
        usage();

    //
    // See if we have at least 2 values...
    //

    if (nlutvals < 2)
      usage();
  }
  else
  {
    //
    // Run regression checks for logtable clamping and upper-tail values
    // before writing the default PGM output.
    //

    if (check_logtable_ranges())
      return (1);

    //
    // Otherwise use the default 2-entry LUT with values of 0 and 255...
    //

    nlutvals   = 2;
    lutvals[0] = 0.0;
    lutvals[1] = 1.0;
    pixvals[0] = 0;
    pixvals[1] = 255;
  }

  //
  // Create the lookup table and dither state...
  //

  lut    = cfLutNew(nlutvals, lutvals, logfunc, ld);
  dither = cfDitherNew(512);

  //
  // Put out the PGM header for a raw 256x256x8-bit grayscale file...
  //

  puts("P5\n512\n512\n255");

  //
  // Dither 512 lines, which are written out in 256 image lines...
  //

  for (y = 0; y < 512; y ++)
  {
    //
    // Create the grayscale data for the current line...
    //

    for (x = 0; x < 512; x ++)
      line[x] = 4095 * ((y / 32) * 16 + x / 32) / 255;

    //
    // Dither the line...
    //

    cfDitherLine(dither, lut, line, 1, pixels);

    if (y == 0)
    {
      fputs("DEBUG: pixels =", stderr);
      for (x = 0; x < 512; x ++)
        fprintf(stderr, " %d", pixels[x]);
      fputs("\n", stderr);
    }

    //
    // Add or set the output pixel values...
    //

    for (x = 0, pixptr = pixels; x < 512; x ++, pixptr ++)
    {
      output = 255 - pixvals[*pixptr];

      if (output < 0)
	putchar(0);
      else
	putchar(output);
    }
  }

  //
  // Free the dither state and lookup table...
  //

  cfDitherDelete(dither);
  cfLutDelete(lut);

  //
  // Return with no errors...
  //

  return (0);
}


//
// 'check_logtable_ranges()' - Verify clamped and upper-tail logtable entries.
//

static int				// O - 0 on success, 1 on failure
check_logtable_ranges(void)
{
  int		i;			// Looping var
  int		status = 0;		// Exit status
  int		upper_hits = 0;		// Trials where errbase0 == 0
  short		small_line[3 * 64];	// Small-error input triples
  unsigned char	small_pixels[3 * 64];	// Small-error output pixels
  short		high_line[3 * 1024];	// Large-error input triples
  unsigned char	high_pixels[3 * 1024];	// Large-error output pixels
  const float	small_vals[2] = { 0.0f, 1.0f };
  const float	high_vals[2] = { 0.75f, 1.0f };
  cf_lut_t	*lut = NULL;		// Lookup table
  cf_dither_t	*dither = NULL;		// Dither state


  //
  // Check 1: error = 2 must clamp logtable[2] to 0 (no negative signed char
  // bias to errbase = 10 and no unsigned char wraparound randomization).
  //

  lut = cfLutNew(2, small_vals, NULL, NULL);
  dither = cfDitherNew(3 * 64);
  if (!lut || !dither)
  {
    fputs("FAIL: unable to allocate small-error dithering test state\n",
          stderr);
    status = 1;
    goto done;
  }

  for (i = 0; i < 64; i ++)
  {
    small_line[3 * i]     = 2;
    small_line[3 * i + 1] = 2047;
    small_line[3 * i + 2] = 0;
  }

  cfDitherLine(dither, lut, small_line, 1, small_pixels);

  for (i = 0; i < 64; i ++)
  {
    if (small_pixels[3 * i] != 0 || small_pixels[3 * i + 1] != 0)
    {
      fprintf(stderr,
              "FAIL: small-error dithering trial %d produced {%u, %u}, "
              "expected {0, 0}\n",
              i, small_pixels[3 * i], small_pixels[3 * i + 1]);
      status = 1;
      goto done;
    }
  }

  cfDitherDelete(dither);
  cfLutDelete(lut);
  dither = NULL;
  lut = NULL;

  //
  // Check 2: error = -3070 must use logtable[2048] == 8 (errrange = 17,
  // errbase = 0) so errbase0 == 0 occurs instead of fixed errbase0 == 8.
  //

  lut = cfLutNew(2, high_vals, NULL, NULL);
  dither = cfDitherNew(3 * 1024);
  if (!lut || !dither)
  {
    fputs("FAIL: unable to allocate large-error dithering test state\n",
          stderr);
    status = 1;
    goto done;
  }

  for (i = 0; i < 1024; i ++)
  {
    high_line[3 * i]     = 1;
    high_line[3 * i + 1] = 3584;
    high_line[3 * i + 2] = 0;
  }

  cfDitherLine(dither, lut, high_line, 1, high_pixels);

  for (i = 0; i < 1024; i ++)
  {
    if (high_pixels[3 * i] != 0)
    {
      fprintf(stderr,
              "FAIL: large-error dithering trial %d produced lead pixel %u, "
              "expected 0\n",
              i, high_pixels[3 * i]);
      status = 1;
      goto done;
    }

    if (high_pixels[3 * i + 1] == 1)
      upper_hits ++;
  }

  if (upper_hits == 0)
  {
    fputs("FAIL: large-error dithering (e = -3070) never produced pixel 1 "
          "across 1024 trials (logtable[3070] != 8)\n", stderr);
    status = 1;
  }

done:
  cfDitherDelete(dither);
  cfLutDelete(lut);

  return (status);
}


//
// 'usage()' - Show program usage...
//

void
usage(void)
{
  puts("Usage: testdither [val1 val2 [... val16]] >filename.ppm");
  exit(1);
}
