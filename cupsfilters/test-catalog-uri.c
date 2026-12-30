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


//
// 'load_string()' - Load a catalog from a string.
//

static cups_array_t *			// O - Options, NULL on error
load_string(const char *catalog)	// I - Contents of the catalog file
{
  char tmppath[] = "/tmp/test-catalog-XXXXXX";
  int fd;
  FILE *fp;
  cups_array_t *arr;

  if ((fd = mkstemp(tmppath)) < 0)
  {
    perror("mkstemp");
    return (NULL);
  }
  if ((fp = fdopen(fd, "w")) == NULL)
  {
    close(fd);
    unlink(tmppath);
    return (NULL);
  }
  fputs(catalog, fp);
  fclose(fp);

  arr = cfCatalogOptionArrayNew();
  cfCatalogLoad(tmppath, NULL, arr);
  unlink(tmppath);
  return (arr);
}


//
// 'check_text()' - Compare a text from the catalog with the expected one.
//

static int				// O - 0 if equal, 1 otherwise
check_text(const char *name,		// I - What is checked
	   const char *text,		// I - Text found, NULL if none
	   const char *expected)	// I - Expected text, NULL if none
{
  if ((!text && !expected) || (text && expected && !strcmp(text, expected)))
    return (0);

  fprintf(stderr, "FAIL: %s: got \"%s\", expected \"%s\"\n", name,
	  text ? text : "(null)", expected ? expected : "(null)");
  return (1);
}


//
// 'test_untranslated_entries()' - An entry without translation must not make
//                                 the next entry get lost.
//

static int				// O - Number of failures
test_untranslated_entries(void)
{
  int failures = 0;
  cups_array_t *arr;

  // Message catalog, the msgid with a continuation line is not an IPP
  // attribute and has to be skipped
  arr = load_string("msgid \"media\"\nmsgstr \"\"\n\n"
		    "msgid \"sides\"\nmsgstr \"Seiten\"\n\n"
		    "msgid \"sides.one-sided\"\nmsgstr \"\"\n\n"
		    "msgid \"sides.two-sided-long-edge\"\n"
		    "msgstr \"Lange Seite\"\n\n"
		    "msgid \"output\"\n\"-bin\"\nmsgstr \"Ablage\"\n\n"
		    "msgid \"finishings\"\nmsgstr \"Endbearbeitung\"\n");
  failures += check_text("untranslated option",
			 cfCatalogLookUpOption("media", arr, NULL), NULL);
  failures += check_text("option after untranslated option",
			 cfCatalogLookUpOption("sides", arr, NULL), "Seiten");
  failures += check_text("choice after untranslated choice",
			 cfCatalogLookUpChoice("two-sided-long-edge", "sides",
					       arr, NULL), "Lange Seite");
  failures += check_text("msgid with continuation line",
			 cfCatalogLookUpOption("output", arr, NULL), NULL);
  failures += check_text("option after skipped msgid",
			 cfCatalogLookUpOption("finishings", arr, NULL),
			 "Endbearbeitung");
  cupsArrayDelete(arr);

  // Strings file
  arr = load_string("\"media\" = \"\";\n\"sides\" = \"Seiten\";\n");
  failures += check_text("option after empty string",
			 cfCatalogLookUpOption("sides", arr, NULL), "Seiten");
  cupsArrayDelete(arr);

  if (!failures)
    printf("PASS: cfCatalogLoad keeps entries after untranslated ones\n");
  return (failures);
}


//
// 'test_printer_choices_only()' - The option name must come from the general
//                                 catalog if the printer's catalog only has
//                                 choices of the option.
//

static int				// O - Number of failures
test_printer_choices_only(void)
{
  int failures = 0;
  cups_array_t *arr, *printer_arr;

  arr = load_string("\"media-type\" = \"Media Type\";\n"
		    "\"sides\" = \"Sides\";\n");
  printer_arr = load_string("\"media-type.vendor-1\" = \"Vendor Paper\";\n"
			    "\"sides\" = \"Vendor Sides\";\n");
  failures += check_text("option without text in printer catalog",
			 cfCatalogLookUpOption("media-type", arr, printer_arr),
			 "Media Type");
  failures += check_text("choice in printer catalog",
			 cfCatalogLookUpChoice("vendor-1", "media-type", arr,
					       printer_arr), "Vendor Paper");
  failures += check_text("option in both catalogs",
			 cfCatalogLookUpOption("sides", arr, printer_arr),
			 "Vendor Sides");
  cupsArrayDelete(arr);
  cupsArrayDelete(printer_arr);

  if (!failures)
    printf("PASS: cfCatalogLookUpOption falls back to the general catalog\n");
  return (failures);
}


int
main(void)
{
  int failures = 0;

  failures += test_reject_dev_zero();
  failures += test_reject_non_http_uri();
  failures += test_load_regular_file();
  failures += test_untranslated_entries();
  failures += test_printer_choices_only();

  return (failures ? 1 : 0);
}
