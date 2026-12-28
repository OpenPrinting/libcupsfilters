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
// 'check_cube_size()' - Check that all samples of a larger cube are used.
//                       The channels are the inverted input color, so an
//                       unset cube entry shows up as a wrong color.
//

static int				// O - 1 if OK, 0 if not
check_cube_size(int cube_size)		// I - Size of the cube
{
  int		i, v;			// Looping vars
  int		num_samples;		// Number of samples
  int		index[3];		// Position in the cube
  int		ok = 1;			// Result
  cf_sample_t	*samples;		// Samples of the cube
  cf_rgb_t	*rgbptr;		// Color separation
  unsigned char	rgb[3],			// Input color
		output[3];		// Separated color


  num_samples = cube_size * cube_size * cube_size;

  if ((samples = calloc(num_samples, sizeof(cf_sample_t))) == NULL)
  {
    puts("FAIL: Unable to allocate the samples");
    return (0);
  }

  for (i = 0; i < num_samples; i ++)
  {
    index[0] = i / (cube_size * cube_size);
    index[1] = i / cube_size % cube_size;
    index[2] = i % cube_size;

    for (v = 0; v < 3; v ++)
    {
      // Same rounding as in ppdRGBLoad() of libppd
      samples[i].rgb[v]    = (int)(255.0 * index[v] / (cube_size - 1) + 0.5);
      samples[i].colors[v] = 255 - samples[i].rgb[v];
    }
  }

  rgbptr = cfRGBNew(num_samples, samples, cube_size, 3);
  free(samples);

  if (rgbptr == NULL)
  {
    printf("FAIL: cfRGBNew() returned NULL for cube size %d\n", cube_size);
    return (0);
  }

  for (v = 0; v < 256 && ok; v ++)
  {
    rgb[0] = rgb[1] = rgb[2] = v;
    cfRGBDoRGB(rgbptr, rgb, output, 1);

    for (i = 0; i < 3; i ++)
      if (abs(output[i] - (255 - cf_srgb_lut[v])) > TOLERANCE)
      {
	printf("FAIL: cube size %d: input %d: channel %d is %d, expected %d\n",
	       cube_size, v, i, output[i], 255 - cf_srgb_lut[v]);
	ok = 0;
	break;
      }
  }

  cfRGBDelete(rgbptr);

  return (ok);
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

  for (i = 2; i <= 16; i ++)
    if (!check_cube_size(i))
      failed ++;

  if (failed)
  {
    printf("%d checks failed\n", failed);
    return (1);
  }

  puts("PASS");
  return (0);
}
