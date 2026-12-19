//
// Regression test for cfCMYKNew() channel bounds validation.
//

#include <config.h>
#include <stdio.h>
#include "driver.h"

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

  return (0);
}
