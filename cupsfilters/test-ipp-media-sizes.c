//
// Media size and margin regression tests for cfGenerateSizes() (Issue #89).
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//

#include <config.h>
#include <cupsfilters/ipp.h>
#include <cupsfilters/libcups2-private.h>
#include <string.h>


// cfGenerateSizes() returns the legacy media layout also used by libppd.
typedef struct
{
  char media[128];
  int width, length, bottom, left, right, top;
} media_size_t;


static ipp_t *
make_size(int width, int length)
{
  ipp_t *size = ippNew();

  ippAddInteger(size, IPP_TAG_ZERO, IPP_TAG_INTEGER, "x-dimension", width);
  ippAddInteger(size, IPP_TAG_ZERO, IPP_TAG_INTEGER, "y-dimension", length);
  return (size);
}


static ipp_t *
make_media(int width, int length, int margin)
{
  ipp_t *media = ippNew();
  ipp_t *size = make_size(width, length);

  ippAddCollection(media, IPP_TAG_ZERO, "media-size", size);
  ippDelete(size);
  ippAddInteger(media, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-left-margin", margin);
  ippAddInteger(media, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-bottom-margin", margin);
  ippAddInteger(media, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-right-margin", margin);
  ippAddInteger(media, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-top-margin", margin);
  return (media);
}


static ipp_t *
make_printer(const char *collection_attr, int size_supported,
             int media_supported, int a4_borderless)
{
  ipp_t *printer = ippNew();
  ipp_t *media[3], *sizes[3];
  int i;
  static const int margins[] = { 0, 500 };
  static const char * const names[] =
  {
    "iso_a4_210x297mm", "na_letter_8.5x11in", "iso_a5_148x210mm"
  };
  static const char * const margin_attrs[] =
  {
    "media-left-margin-supported", "media-bottom-margin-supported",
    "media-right-margin-supported", "media-top-margin-supported"
  };

  for (i = 0; i < 4; i ++)
    ippAddIntegers(printer, IPP_TAG_PRINTER, IPP_TAG_INTEGER,
                   margin_attrs[i], 2, margins);

  if (collection_attr)
  {
    media[0] = make_media(21000, 29700, 500);
    media[1] = make_media(21590, 27940, 0);
    media[2] = a4_borderless ? make_media(21000, 29700, 0) : NULL;
    ippAddCollections(printer, IPP_TAG_PRINTER, collection_attr,
                      a4_borderless ? 3 : 2, (const ipp_t **)media);
    for (i = 0; i < (a4_borderless ? 3 : 2); i ++)
      ippDelete(media[i]);
  }

  if (size_supported)
  {
    sizes[0] = make_size(21000, 29700);
    sizes[1] = make_size(21590, 27940);
    sizes[2] = make_size(14800, 21000);
    ippAddCollections(printer, IPP_TAG_PRINTER, "media-size-supported", 3,
                      (const ipp_t **)sizes);
    for (i = 0; i < 3; i ++)
      ippDelete(sizes[i]);
  }

  if (media_supported)
    ippAddStrings(printer, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
                  "media-supported", 3, NULL, names);

  return (printer);
}


static int
check_sizes(const char *collection_attr, int size_supported,
            int media_supported, int a4_borderless)
{
  ipp_t *printer = make_printer(collection_attr, size_supported,
                                media_supported, a4_borderless);
  cups_array_t *sizes = NULL;
  media_size_t value, *size = &value;
  void *entry;
  int failed = 0, seen_a4 = 0, seen_borderless = 0;
  int seen_letter = 0, seen_a5 = 0;

  cfGenerateSizes(printer, CF_GEN_SIZES_DEFAULT, &sizes, NULL, NULL, NULL,
                   NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
                   NULL, NULL, NULL, NULL, NULL, NULL);

  if (cupsArrayGetCount(sizes) != (a4_borderless ? 4 : 3))
  {
    fprintf(stderr, "%s: expected %d sizes, got %d\n", collection_attr,
            a4_borderless ? 4 : 3, (int)cupsArrayGetCount(sizes));
    failed = 1;
  }

  for (entry = cupsArrayGetFirst(sizes); entry; entry = cupsArrayGetNext(sizes))
  {
    memcpy(size, entry, sizeof(*size));
    size_t name_len = strcspn(size->media, " ");

    if (name_len == 2 && !strncmp(size->media, "A4", 2))
    {
      seen_a4 ++;
      if (size->left != 500 || size->bottom != 500 ||
          size->right != 500 || size->top != 500)
        failed = 1;
      if (media_supported && !strstr(size->media, " iso_a4_210x297mm"))
        failed = 1;
    }
    else if (name_len == 13 && !strncmp(size->media, "A4.Borderless", 13))
    {
      seen_borderless ++;
      if (!a4_borderless || size->left || size->bottom ||
          size->right || size->top)
        failed = 1;
      if (media_supported && !strstr(size->media, " iso_a4_210x297mm"))
        failed = 1;
    }
    else if (name_len == 17 && !strncmp(size->media, "Letter.Borderless", 17))
    {
      seen_letter ++;
      if (size->left || size->bottom || size->right || size->top)
        failed = 1;
    }
    else if (name_len == 13 && !strncmp(size->media, "A5.Borderless", 13))
    {
      seen_a5 ++;
      if (size->left || size->bottom || size->right || size->top)
        failed = 1;
    }
    else
      failed = 1;
  }

  if (seen_a4 != 1 || seen_borderless != a4_borderless ||
      seen_letter != 1 || seen_a5 != 1)
    failed = 1;

  printf("%s, size-supported=%d, media-supported=%d, A4-borderless=%d: %s\n",
         collection_attr, size_supported, media_supported, a4_borderless,
         failed ? "FAIL" : "PASS");
  cupsArrayDelete(sizes);
  ippDelete(printer);
  return (failed);
}


static int
check_search(const char *collection_attr, int a4_borderless)
{
  ipp_t *printer = make_printer(collection_attr, 1, 1, a4_borderless);
  char name[IPP_MAX_NAME] = "A4.Borderless";
  int width = 21000, length = 29700;
  int left = 0, bottom = 0, right = 0, top = 0;
  int failed;

  cfGenerateSizes(printer, CF_GEN_SIZES_SEARCH_BORDERLESS_ONLY, NULL, NULL,
                   &width, &length, &left, &bottom, &right, &top,
                   NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, name, NULL);
  failed = a4_borderless ? (width != 21000 || length != 29700 ||
                             left || bottom || right || top) :
                            (width != 0 || length != 0);
  printf("%s, borderless search, A4-borderless=%d: %s\n", collection_attr,
         a4_borderless, failed ? "FAIL" : "PASS");
  ippDelete(printer);
  return (failed);
}


static int
check_fallback(void)
{
  ipp_t *printer = make_printer(NULL, 1, 1, 0);
  cups_array_t *sizes = NULL;
  media_size_t value, *size = &value;
  void *entry;
  int failed = 0;

  cfGenerateSizes(printer, CF_GEN_SIZES_DEFAULT, &sizes, NULL, NULL, NULL,
                   NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
                   NULL, NULL, NULL, NULL, NULL, NULL);
  if (cupsArrayGetCount(sizes) != 3)
    failed = 1;
  for (entry = cupsArrayGetFirst(sizes); entry; entry = cupsArrayGetNext(sizes))
  {
    memcpy(size, entry, sizeof(*size));
    if (!strstr(size->media, ".Borderless") || size->left || size->bottom ||
        size->right || size->top)
      failed = 1;
  }

  printf("No media collections, printer-wide margins: %s\n",
         failed ? "FAIL" : "PASS");
  cupsArrayDelete(sizes);
  ippDelete(printer);
  return (failed);
}


static int
check_custom(int search_width, int search_length, int expect_width,
             int expect_length)
{
  ipp_t *printer = make_printer("media-col-database", 0, 0, 0);
  ipp_attribute_t *attr;
  ipp_t *media = ippNew(), *size = ippNew();
  char name[IPP_MAX_NAME] = "";
  int width = search_width, length = search_length;
  int left = 0, bottom = 0, right = 0, top = 0;
  int failed;

  // Custom range from 3x5in to 8.5x14in
  ippAddRange(size, IPP_TAG_ZERO, "x-dimension", 7620, 21590);
  ippAddRange(size, IPP_TAG_ZERO, "y-dimension", 12700, 35560);
  ippAddCollection(media, IPP_TAG_ZERO, "media-size", size);
  ippDelete(size);
  attr = ippFindAttribute(printer, "media-col-database",
                          IPP_TAG_BEGIN_COLLECTION);
  ippSetCollection(printer, &attr, ippGetCount(attr), media);
  ippDelete(media);

  cfGenerateSizes(printer, CF_GEN_SIZES_SEARCH, NULL, NULL,
                   &width, &length, &left, &bottom, &right, &top,
                   NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, name, NULL);
  failed = (width != expect_width || length != expect_length);
  printf("Custom size search %dx%d: got %dx%d, expected %dx%d: %s\n",
         search_width, search_length, width, length, expect_width,
         expect_length, failed ? "FAIL" : "PASS");
  ippDelete(printer);
  return (failed);
}


// Sizes which are not in the table of libcups, all of them come back from its
// look-up functions in the same record
static int
check_non_standard(void)
{
  ipp_t *printer = make_printer(NULL, 0, 0, 0);
  ipp_t *media[2], *supported[2];
  cups_array_t *sizes = NULL;
  char name[IPP_MAX_NAME] = "";
  int width = 12000, length = 19000;
  int left = 300, bottom = 300, right = 300, top = 300;
  int i, failed = 0;
  static const char * const names[] =
  {
    "om_test_120x200mm", "om_other_140x250mm"
  };

  // The second one is a variant of the first one, with its own dimensions
  media[0] = make_media(12000, 20000, 500);
  media[1] = make_media(12000, 19000, 300);
  supported[0] = make_size(12000, 20000);
  supported[1] = make_size(13000, 22000);
  for (i = 0; i < 2; i ++)
    ippAddString(media[i], IPP_TAG_ZERO, IPP_TAG_KEYWORD, "media-size-name",
                 NULL, names[0]);
  ippAddCollections(printer, IPP_TAG_PRINTER, "media-col-database", 2,
                    (const ipp_t **)media);
  ippAddCollections(printer, IPP_TAG_PRINTER, "media-size-supported", 2,
                    (const ipp_t **)supported);
  ippAddStrings(printer, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "media-supported",
                2, NULL, names);
  for (i = 0; i < 2; i ++)
  {
    ippDelete(media[i]);
    ippDelete(supported[i]);
  }

  cfGenerateSizes(printer, CF_GEN_SIZES_SEARCH, NULL, NULL,
                   &width, &length, &left, &bottom, &right, &top,
                   NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, name, NULL);
  if (width != 12000 || length != 19000 || left != 300)
  {
    fprintf(stderr, "Variant of a non-standard size: got %dx%d, margin %d\n",
            width, length, left);
    failed = 1;
  }

  // 120x200mm, 130x220mm, and 140x250mm
  cfGenerateSizes(printer, CF_GEN_SIZES_DEFAULT, &sizes, NULL, NULL, NULL,
                   NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
                   NULL, NULL, NULL, NULL, NULL, NULL);
  if (cupsArrayGetCount(sizes) != 3)
  {
    fprintf(stderr, "Non-standard sizes: expected 3, got %d\n",
            (int)cupsArrayGetCount(sizes));
    failed = 1;
  }

  printf("Non-standard sizes: %s\n", failed ? "FAIL" : "PASS");
  cupsArrayDelete(sizes);
  ippDelete(printer);
  return (failed);
}


static int
check_header_default(void)
{
  cups_page_header_t header;
  cups_option_t *opts = NULL;
  ipp_t *printer = make_printer("media-col-database", 0, 1, 0);
  float w = 0.0f, h = 0.0f, l = -1.0f, b = -1.0f, r = -1.0f, t = -1.0f;
  int rc, num_opts, failed = 0;

  // 1. cupsPageSize with printer_attrs == NULL
  memset(&header, 0, sizeof(header));
  header.cupsPageSize[0] = 595.28f;
  header.cupsPageSize[1] = 841.89f;
  rc = cfGetPageDimensions(NULL, NULL, 0, NULL, &header, 0,
                           &w, &h, &l, &b, &r, &t, NULL, NULL);
  if (rc != 0 || w < 594.0f || w > 596.0f || h < 840.0f || h > 843.0f)
  {
    fprintf(stderr, "Header cupsPageSize fallback: rc=%d %.2fx%.2f\n", rc, w, h);
    failed = 1;
  }

  // 2. Integer PageSize when cupsPageSize is zero
  memset(&header, 0, sizeof(header));
  header.PageSize[0] = 595;
  header.PageSize[1] = 842;
  w = h = 0.0f;
  rc = cfGetPageDimensions(NULL, NULL, 0, NULL, &header, 0,
                           &w, &h, &l, &b, &r, &t, NULL, NULL);
  if (rc != 0 || w < 594.0f || w > 596.0f || h < 840.0f || h > 843.0f)
  {
    fprintf(stderr, "Header PageSize fallback: rc=%d %.2fx%.2f\n", rc, w, h);
    failed = 1;
  }

  // 3. Zero dimensions in header are ignored
  memset(&header, 0, sizeof(header));
  w = h = 0.0f;
  rc = cfGetPageDimensions(NULL, NULL, 0, NULL, &header, 0,
                           &w, &h, &l, &b, &r, &t, NULL, NULL);
  if (rc != 0 || w != 0.0f || h != 0.0f)
  {
    fprintf(stderr, "Header zero dims: rc=%d %.2fx%.2f\n", rc, w, h);
    failed = 1;
  }

  // 4. Explicit media= option overrides header dimensions
  header.cupsPageSize[0] = 595.28f;
  header.cupsPageSize[1] = 841.89f;
  num_opts = cupsAddOption("media", "na_letter_8.5x11in", 0, &opts);
  w = h = 0.0f;
  rc = cfGetPageDimensions(NULL, NULL, num_opts, opts, &header, 0,
                           &w, &h, &l, &b, &r, &t, NULL, NULL);
  cupsFreeOptions(num_opts, opts);
  if (rc != 1 || w < 611.0f || w > 613.0f || h < 791.0f || h > 793.0f)
  {
    fprintf(stderr, "Header overridden by media=: rc=%d %.2fx%.2f\n", rc, w, h);
    failed = 1;
  }

  // 5. Supported header size beats printer media-default
  ippAddString(printer, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
               "media-default", NULL, "na_letter_8.5x11in");
  w = h = 0.0f;
  rc = cfGetPageDimensions(printer, NULL, 0, NULL, &header, 0,
                           &w, &h, &l, &b, &r, &t, NULL, NULL);
  if (rc != 0 || w < 594.0f || w > 596.0f || h < 840.0f || h > 843.0f)
  {
    fprintf(stderr, "Header vs media-default: rc=%d %.2fx%.2f\n", rc, w, h);
    failed = 1;
  }

  ippDelete(printer);
  printf("Header default dimensions check: %s\n", failed ? "FAIL" : "PASS");
  return (failed);
}


// The back side orientation has to come from the attribute of the output format
static int
check_back_side(char *format, int expected)
{
  cf_filter_data_t data = { 0 };
  int result;

  data.final_content_type = format;
  data.printer_attrs = ippNew();
  ippAddString(data.printer_attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
               "sides-supported", NULL, "two-sided-long-edge");
  ippAddString(data.printer_attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
               "pwg-raster-document-sheet-back", NULL, "rotated");
  ippAddString(data.printer_attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
               "urf-supported", NULL, "DM2");
  ippAddString(data.printer_attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
               "pclm-raster-back-side", NULL, "manual-tumble");

  result = cfGetBackSideOrientation(&data);
  ippDelete(data.printer_attrs);
  if (result != expected)
  {
    fprintf(stderr, "Back side for %s: expected %d, got %d\n", format,
            expected, result);
    return (1);
  }
  return (0);
}


int
main(void)
{
  int failed = 0, i, fallback, borderless;
  static const char * const collections[] =
  {
    "media-col-database", "media-col-ready"
  };

  for (i = 0; i < 2; i ++)
  {
    for (borderless = 0; borderless < 2; borderless ++)
    {
      for (fallback = 1; fallback <= 3; fallback ++)
        failed |= check_sizes(collections[i], fallback & 1,
                               fallback & 2, borderless);
      failed |= check_search(collections[i], borderless);
    }
  }

  failed |= check_fallback();
  failed |= check_custom(15000, 20000, 15000, 20000);
  failed |= check_custom(7600, 20000, 7620, 20000);
  failed |= check_custom(5000, 5000, 0, 0);
  failed |= check_non_standard();
  failed |= check_header_default();
  failed |= check_back_side("image/pwg-raster", CF_BACKSIDE_ROTATED);
  failed |= check_back_side("image/urf", CF_BACKSIDE_FLIPPED);
  failed |= check_back_side("application/PCLm", CF_BACKSIDE_MANUAL_TUMBLE);
  failed |= check_back_side("application/pdf", CF_BACKSIDE_NORMAL);
  return (failed);
}
