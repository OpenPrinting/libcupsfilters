//
// Regression test for the 1-bit dithering of colors in libcupsfilters.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//
// The dither matrix goes up to 255, so a component of 255 has to be set even
// where it is not larger than the threshold.  Otherwise one pixel of each
// 16x16 block is wrong, which puts black dots on white RGB pages.
//

#include "bitmap.h"
#include <stdio.h>


//
// 'main()' - Run the regression test.
//

int					// O - Exit status
main(void)
{
  unsigned char	full[4] = { 255, 255, 255, 255 },
					// All components at the maximum
		none[4] = { 0, 0, 0, 0 },
					// All components at 0
		out[2];			// Converted pixel
  unsigned int	x, y,			// Position in the dither matrix
		n;			// Number of colors
  int		failures = 0;		// Number of failures


  for (n = 3; n <= 4; n ++)
  {
    for (y = 0; y < 16; y ++)
    {
      for (x = 0; x < 16; x ++)
      {
	cfConvertBits(full, out, x, y, n, 1);
	if (out[0] != (1 << n) - 1)
	{
	  printf("FAIL: %u colors at 255, pixel %u,%u is 0x%02x\n", n, x, y,
		 out[0]);
	  failures ++;
	}

	cfConvertBits(none, out, x, y, n, 1);
	if (out[0] != 0)
	{
	  printf("FAIL: %u colors at 0, pixel %u,%u is 0x%02x\n", n, x, y,
		 out[0]);
	  failures ++;
	}
      }
    }
  }

  // Black and white RGB pixels in KCMYcm, K is 0x20
  for (y = 0; y < 16; y ++)
  {
    for (x = 0; x < 16; x ++)
    {
      cfRGB8toKCMYcm(none, out, x, y);
      if (out[0] != 0x20)
      {
	printf("FAIL: KCMYcm black, pixel %u,%u is 0x%02x\n", x, y, out[0]);
	failures ++;
      }

      cfRGB8toKCMYcm(full, out, x, y);
      if (out[0] != 0)
      {
	printf("FAIL: KCMYcm white, pixel %u,%u is 0x%02x\n", x, y, out[0]);
	failures ++;
      }
    }
  }

  if (!failures)
    puts("PASS: 0 and 255 are solid at 1 bit per color");

  return (failures ? 1 : 0);
}
