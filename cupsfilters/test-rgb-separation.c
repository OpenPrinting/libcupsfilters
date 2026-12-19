//
// Regression test for the interpolation in cfRGBDoRGB() and cfRGBDoGray().
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//

#include <config.h>
#include "driver.h"
#include <stdio.h>
#include <stdlib.h>


//
// Constants...
//

#define CUBE_SIZE	2		// Only the 8 corners of the RGB cube
#define NUM_SAMPLES	(CUBE_SIZE * CUBE_SIZE * CUBE_SIZE)
#define NUM_CHANNELS	4		// R, G, B, and a constant
#define CONSTANT	200		// Value of the constant channel
#define TOLERANCE	4		// Allowed rounding error
#define STEP		15		// Step between the tested input values


//
// 'check_pixel()' - Compare the separated color with the expected one.
//

static int				// O - 1 if OK, 0 if not
check_pixel(
    const char          *func,		// I - Name of the tested function
    const unsigned char *rgb,		// I - Input color
    const unsigned char *output)	// I - Separated color
{
  int		i;			// Looping var
  int		expected[NUM_CHANNELS];	// Expected color


  for (i = 0; i < 3; i ++)
    expected[i] = cf_srgb_lut[rgb[i]];
  expected[3] = CONSTANT;

  for (i = 0; i < NUM_CHANNELS; i ++)
    if (abs(output[i] - expected[i]) > TOLERANCE)
    {
      printf("FAIL: %s: input %d %d %d: channel %d is %d, expected %d\n",
	     func, rgb[0], rgb[1], rgb[2], i, output[i], expected[i]);
      return (0);
    }

  return (1);
}


//
// 'main()' - Separate colors with a cube whose corners are the input
//            colors themselves, plus a channel which is the same for all
//            colors. The interpolation has to reproduce both.
//

int					// O - Exit status
main(void)
{
  int		i;			// Looping var
  int		r, g, b;		// Current color
  int		failed = 0;		// Number of failed colors
  cf_sample_t	samples[NUM_SAMPLES];	// Corners of the cube
  cf_rgb_t	*rgbptr;		// Color separation
  unsigned char	rgb[3],			// Input color
		output[NUM_CHANNELS];	// Separated color


  for (i = 0; i < NUM_SAMPLES; i ++)
  {
    samples[i].colors[0] = samples[i].rgb[0] = (i & 4) ? 255 : 0;
    samples[i].colors[1] = samples[i].rgb[1] = (i & 2) ? 255 : 0;
    samples[i].colors[2] = samples[i].rgb[2] = (i & 1) ? 255 : 0;
    samples[i].colors[3] = CONSTANT;
  }

  if ((rgbptr = cfRGBNew(NUM_SAMPLES, samples, CUBE_SIZE,
			 NUM_CHANNELS)) == NULL)
  {
    puts("FAIL: cfRGBNew() returned NULL");
    return (1);
  }

  for (r = 0; r < 256; r += STEP)
  {
    for (g = 0; g < 256; g += STEP)
      for (b = 0; b < 256; b += STEP)
      {
	rgb[0] = r;
	rgb[1] = g;
	rgb[2] = b;

	cfRGBDoRGB(rgbptr, rgb, output, 1);
	if (!check_pixel("cfRGBDoRGB", rgb, output))
	  failed ++;
      }

    rgb[0] = rgb[1] = rgb[2] = r;

    cfRGBDoGray(rgbptr, rgb, output, 1);
    if (!check_pixel("cfRGBDoGray", rgb, output))
      failed ++;
  }

  cfRGBDelete(rgbptr);

  if (failed)
  {
    printf("%d colors failed\n", failed);
    return (1);
  }

  puts("PASS");
  return (0);
}
