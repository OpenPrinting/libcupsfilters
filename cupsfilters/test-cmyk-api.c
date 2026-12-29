//
// Regression test for cfCMYKNew() channel bounds validation and for the
// ink density in the conversion of CMYK image data to luminance.
//

#include <config.h>
#include <stdio.h>
#include "driver.h"
#include "image-private.h"


//
// 'test_density()' - Test the ink density in the conversion to luminance.
//

static int				// O - 0 on success, 1 on failure
test_density(void)
{
  int		i;			// Looping var
  cf_ib_t	cmyk[4],		// CMYK pixel
		white,			// Gray level as luminance
		black,			// Result as ink
		from_cmyk,		// Luminance converted from CMYK
		from_white;		// Luminance converted from luminance
  float		matrix[3][3] =		// Color transform matrix
  {
    { 1.0, 0.0, 0.0 },
    { 0.0, 1.0, 0.0 },
    { 0.0, 0.0, 1.0 }
  };
  static const cf_ib_t colors[][4] =	// Colored pixels
  {
    { 255,   0,   0,   0 },
    {   0, 255,   0,   0 },
    {   0,   0, 255,   0 },
    { 255, 255,   0,   0 },
    { 255, 255, 255,   0 },
    {  40, 120, 200,  30 },
    { 200, 100,  50, 180 },
    { 255, 255, 255, 255 }
  };


  cfImageSetProfile(0.5, 1.0, matrix);

  //
  // The same gray given as luminance and as black ink has to give the same
  // result, and white has to stay white...
  //

  for (i = 0; i < 256; i ++)
  {
    cmyk[0] = cmyk[1] = cmyk[2] = 0;
    cmyk[3] = (cf_ib_t)(255 - i);
    white   = (cf_ib_t)i;

    cfImageCMYKToWhite(cmyk, &from_cmyk, 1);
    cfImageWhiteToWhite(&white, &from_white, 1);

    if (from_cmyk != from_white)
    {
      fprintf(stderr, "FAIL: Gray level %d: %d from CMYK, %d from luminance\n",
              i, from_cmyk, from_white);
      return (1);
    }
  }

  //
  // Luminance has to be the inverse of the black ink for colors, too...
  //

  for (i = 0; i < (int)(sizeof(colors) / sizeof(colors[0])); i ++)
  {
    cfImageCMYKToWhite(colors[i], &from_cmyk, 1);
    cfImageCMYKToBlack(colors[i], &black, 1);

    if (from_cmyk != 255 - black)
    {
      fprintf(stderr, "FAIL: CMYK %d %d %d %d: luminance %d, black %d\n",
              colors[i][0], colors[i][1], colors[i][2], colors[i][3],
              from_cmyk, black);
      return (1);
    }
  }

  return (0);
}


int
main(void)
{
  cf_cmyk_t *cmyk;

  if (cfCMYKNew(0) != NULL)
  {
    fprintf(stderr, "FAIL: cfCMYKNew(0) did not return NULL\n");
    return (1);
  }

  if (cfCMYKNew(CF_MAX_CHAN + 1) != NULL)
  {
    fprintf(stderr, "FAIL: cfCMYKNew(CF_MAX_CHAN + 1) did not return NULL\n");
    return (1);
  }

  cmyk = cfCMYKNew(CF_MAX_CHAN);
  if (cmyk == NULL)
  {
    fprintf(stderr, "FAIL: cfCMYKNew(CF_MAX_CHAN) returned NULL\n");
    return (1);
  }
  cfCMYKDelete(cmyk);

  return (test_density());
}
