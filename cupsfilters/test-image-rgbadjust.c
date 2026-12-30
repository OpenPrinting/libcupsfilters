//
// Regression test for cfImageRGBAdjust() in libcupsfilters.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//
// Each output channel has to be computed from the original red, green and
// blue of the pixel.  Writing the new red before computing green and blue
// made "saturation=0" print pure red, green and blue in different shades
// instead of gray, and "hue" rotations come out wrong.
//

#include <cupsfilters/image.h>
#include <stdio.h>


//
// 'main()' - Run the regression test.
//

int					// O - Exit status
main(void)
{
  cf_ib_t	pixels[] =		// Red, green, blue, gray
  {
    255, 0, 0,
    0, 255, 0,
    0, 0, 255,
    128, 128, 128
  };
  cf_ib_t	red[] = { 255, 0, 0 };	// Pure red
  int		i,			// Looping var
		failures = 0;		// Number of failures


  // Saturation 0 must turn every color into a gray
  cfImageRGBAdjust(pixels, 4, 0, 0);

  for (i = 0; i < 4; i ++)
  {
    cf_ib_t *p = pixels + 3 * i;	// Current pixel

    if (p[0] != p[1] || p[1] != p[2])
    {
      printf("FAIL: saturation=0, pixel %d is %d,%d,%d, expected a gray\n",
             i, p[0], p[1], p[2]);
      failures ++;
    }
  }

  if (!failures)
    puts("PASS: saturation=0 gives gray");

  // Rotating the hue by 120 degrees must turn red into a green
  cfImageRGBAdjust(red, 1, 100, 120);

  if (red[1] > red[0] && red[1] > red[2])
    puts("PASS: hue=120 turns red into green");
  else
  {
    printf("FAIL: hue=120, red is %d,%d,%d, expected a green\n",
           red[0], red[1], red[2]);
    failures ++;
  }

  // Hue rotation must leave neutral grays unchanged.
  for (int hue = 0; hue < 360; hue += 30)
  {
    cf_ib_t grays[256 * 3];

    for (i = 0; i < 256; i ++)
      grays[3 * i] = grays[3 * i + 1] = grays[3 * i + 2] = i;

    cfImageRGBAdjust(grays, 256, 100, hue);
    for (i = 0; i < 256; i ++)
    {
      cf_ib_t *p = grays + 3 * i;

      if (p[0] != i || p[1] != i || p[2] != i)
      {
        printf("FAIL: hue=%d changed gray %d to %d,%d,%d\n",
               hue, i, p[0], p[1], p[2]);
        failures ++;
        break;
      }
    }
  }

  return (failures ? 1 : 0);
}
