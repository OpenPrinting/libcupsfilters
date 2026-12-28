//
// Regression test for the ink density in the conversion to luminance.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <stdio.h>
#include <string.h>
#include "image-private.h"


int					// O - Exit status
main(void)
{
  int		i;			// Looping var
  int		status = 0;		// Exit status
  float		matrix[3][3] =		// Color transform matrix
  {
    { 1.0, 0.0, 0.0 },
    { 0.0, 1.0, 0.0 },
    { 0.0, 0.0, 1.0 }
  };


  //
  // The density applies to the ink, so the same gray given as luminance and
  // as black ink has to give the same result, and white has to stay white...
  //

  cfImageSetProfile(0.5, 1.0, matrix);

  for (i = 0; i < 256; i ++)
  {
    cf_ib_t	cmyk[4] = { 0, 0, 0, (cf_ib_t)(255 - i) },
					// Gray level as black ink
		white = (cf_ib_t)i,	// Gray level as luminance
		from_cmyk,		// Converted from CMYK
		from_white;		// Converted from luminance


    cfImageCMYKToWhite(cmyk, &from_cmyk, 1);
    cfImageWhiteToWhite(&white, &from_white, 1);

    if (from_cmyk != from_white)
    {
      printf("FAIL: Gray level %d: %d from CMYK, %d from luminance\n", i,
	     from_cmyk, from_white);
      status = 1;
    }
  }

  if (!status)
    puts("PASS");

  return (status);
}
