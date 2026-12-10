/*
 * Regression tests for cfCatalogLoad() and cfGetURI() input/resource bounds.
 */

#include <cupsfilters/catalog.h>
#include <cupsfilters/libcups2-private.h>
#include <cups/cups.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


static int
test_reject_dev_zero(void)
{
  cups_array_t *arr = cfCatalogOptionArrayNew();

  cfCatalogLoad("/dev/zero", NULL, arr);
  if (cupsArrayGetCount(arr) != 0)
  {
    fprintf(stderr, "FAIL: /dev/zero loaded unexpected entries\n");
    cupsArrayDelete(arr);
    return (1);
  }
  cupsArrayDelete(arr);
  printf("PASS: cfCatalogLoad rejects /dev/zero\n");
  return (0);
}


static int
test_reject_non_http_uri(void)
{
  char tmp[1024] = "";

  if (cfGetURI("file:///etc/passwd", tmp, sizeof(tmp)) != 0)
  {
    fprintf(stderr, "FAIL: cfGetURI accepted file:// URI\n");
    if (tmp[0])
      unlink(tmp);
    return (1);
  }
  printf("PASS: cfGetURI rejects non-HTTP(S) URI\n");
  return (0);
}


static int
test_load_regular_file(void)
{
  char tmppath[] = "/tmp/test-catalog-XXXXXX";
  int fd;
  FILE *fp;
  cups_array_t *arr;
  char *val;

  fd = mkstemp(tmppath);
  if (fd < 0)
  {
    perror("mkstemp");
    return (1);
  }
  fp = fdopen(fd, "w");
  if (!fp)
  {
    close(fd);
    unlink(tmppath);
    return (1);
  }
  fprintf(fp, "\"media.iso_a4_210x297mm\" = \"A4\";\n");
  fclose(fp);

  arr = cfCatalogOptionArrayNew();
  cfCatalogLoad(tmppath, NULL, arr);
  val = cfCatalogLookUpChoice("iso_a4_210x297mm", "media", arr, NULL);
  if (!val || strcmp(val, "A4") != 0)
  {
    fprintf(stderr, "FAIL: valid regular catalog file not loaded\n");
    cupsArrayDelete(arr);
    unlink(tmppath);
    return (1);
  }

  cupsArrayDelete(arr);
  unlink(tmppath);
  printf("PASS: cfCatalogLoad loads valid regular catalog file\n");
  return (0);
}


int
main(void)
{
  int failures = 0;

  failures += test_reject_dev_zero();
  failures += test_reject_non_http_uri();
  failures += test_load_regular_file();

  return (failures ? 1 : 0);
}
