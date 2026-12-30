//
// Option support functions for the IPP tools.
//
// Copyright © 2024-2025 by Uddhav Phatak <uddhavphatak@gmail.com>
// Copyright © 2023-2024 by OpenPrinting.
// Copyright © 2022-2023 by the Printer Working Group.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include "ipp-options-private.h"
#include <cupsfilters/ipp.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>

#  ifdef DEBUG
#    define DEBUG_puts(x) _cups_debug_puts(x)
#    define DEBUG_printf(...) _cups_debug_printf(__VA_ARGS__)
#  else
#    define DEBUG_puts(x)
#    define DEBUG_printf(...)
#  endif // DEBUG

//
// Constants...
//

#define DEFAULT_COLOR		"white"	// Default "media-color" value
#define DEFAULT_MARGIN_BOTTOM_TOP 1250	// Default bottom/top margin of 1/2"
#define DEFAULT_MARGIN_LEFT_RIGHT 625	// Default left/right margin of 1/4"
#define DEFAULT_SIZE_NAME	"iso_a4_210x297mm"
					// Default "media-size-name" value
#define DEFAULT_SOURCE		"auto"	// Default "media-source" value
#define DEFAULT_TYPE		"stationery"
					// Default "media-type" value


//
// 'cupsArrayNew1()' - Create a new array with callback functions.
//
// @private@
//

cups_array_t *                          // O - Array
cupsArrayNew1(cups_array_cb_t  f,        // I - Comparison callback function or `NULL` for an unsorted array
             void             *d,       // I - User data or `NULL`
             cups_ahash_cb_t  hf,       // I - Hash callback function or `NULL` for unhashed lookups
             size_t           hsize,    // I - Hash size (>= `0`)
             cups_acopy_cb_t  cf,       // I - Copy callback function or `NULL` for none
             cups_afree_cb_t  ff)       // I - Free callback function or `NULL` for none
{
#ifndef CUPSFILTERS_PROVIDE_LEGACY_CUPS_API
  // CUPS 2.5 and libcups3 own the array implementation and keep the structure
  // opaque, so defer to the native constructor instead of reaching into it.
  // libcups3 renamed the 6-argument constructor to cupsArrayNew(); CUPS 2.5
  // still calls it cupsArrayNew3() and takes an int hash size.
#  if CUPS_VERSION_MAJOR >= 3
  return (cupsArrayNew(f, d, hf, hsize, cf, ff));
#  else
  return (cupsArrayNew3(f, d, hf, (int)hsize, cf, ff));
#  endif
#else
  // CUPS 2.4 has the same constructor as cupsArrayNew3(), only with its own
  // callback types.  Don't build the array here: libcups 2.4 has a different
  // internal layout, so cupsArrayAdd() and friends would not see the copy
  // and free callbacks set in our cups_array_t.
  return (cupsArrayNew3((cups_array_func_t)f, d, (cups_ahash_func_t)hf,
                        (int)hsize, (cups_acopy_func_t)cf,
                        (cups_afree_func_t)ff));
#endif // !CUPSFILTERS_PROVIDE_LEGACY_CUPS_API
}

// The helpers below (UTF-8 aware string copy/concat and the array element
// accessors) became part of the public CUPS API in CUPS 2.5 and libcups3, so
// only compile our own copies when building against older CUPS.
#ifdef CUPSFILTERS_PROVIDE_LEGACY_CUPS_API

//
// 'validate_end()' - Validate the last UTF-8 character in a buffer.
//

static void
validate_end(char *s,                   // I - Pointer to start of string
             char *end)                 // I - Pointer to end of string
{
  char *ptr = end - 1;                  // Pointer into string


  if (ptr > s && *ptr & 0x80)
  {
    while ((*ptr & 0xc0) == 0x80 && ptr > s)
      ptr --;

    if ((*ptr & 0xe0) == 0xc0)
    {
      // Verify 2-byte UTF-8 sequence...
      if ((end - ptr) != 2)
        *ptr = '\0';
    }
    else if ((*ptr & 0xf0) == 0xe0)
    {
      // Verify 3-byte UTF-8 sequence...
      if ((end - ptr) != 3)
        *ptr = '\0';
    }
    else if ((*ptr & 0xf8) == 0xf0)
    {
      // Verify 4-byte UTF-8 sequence...
      if ((end - ptr) != 4)
        *ptr = '\0';
    }
    else if (*ptr & 0x80)
    {
      // Invalid sequence at end...
      *ptr = '\0';
    }
  }
}


//
// 'cupsConcatString()' - Safely concatenate two UTF-8 strings.
//
// @private@
//

size_t					// O - Length of string
cupsConcatString(char       *dst,	// O - Destination string
                 const char *src,	// I - Source string
	         size_t     dstsize)	// I - Size of destination string buffer
{
  size_t	srclen;			// Length of source string
  size_t	dstlen;			// Length of destination string


  // Range check input...
  if (!dst || !src || dstsize == 0)
    return (0);

  // Figure out how much room is left...
  dstlen = strlen(dst);

  if (dstsize < (dstlen + 1))
    return (dstlen);		        // No room, return immediately...

  dstsize -= dstlen + 1;

  // Figure out how much room is needed...
  srclen = strlen(src);

  // Copy the appropriate amount...
  if (srclen <= dstsize)
  {
    // String fits, just copy over...
    memmove(dst + dstlen, src, srclen);
    dst[dstlen + srclen] = '\0';
  }
  else
  {
    // String too big, copy what we can and clean up the end...
    memmove(dst + dstlen, src, dstsize);
    dst[dstlen + dstsize] = '\0';

    validate_end(dst, dst + dstlen + dstsize);
  }

  return (dstlen + srclen);
}


//
// 'cupsArrayGetElement()' - Get the N-th element in the array.
//
// @private@
//
void *                                  // O - N-th element or `NULL`
cupsArrayGetElement(cups_array_t *a,    // I - Array
                    size_t       n)     // I - Index into array, starting at 0
{
  // Range check input...
  if (!a || n >= a->num_elements)
    return (NULL);

  a->current = n;

  return (a->elements[n]);
}


//
// 'cupsArrayGetFirst()' - Get the first element in an array.
//
// @private@
//

void *                                  // O - First element or `NULL` if the array is empty
cupsArrayGetFirst(cups_array_t *a)      // I - Array
{
  return (cupsArrayGetElement(a, 0));
}

//
// 'cupsArrayGetNext()' - Get the next element in an array.
//
// This function returns the next element in an array.  The next element is
// undefined until you call @link cupsArrayFind@, @link cupsArrayGetElement@,
// @link cupsArrayGetFirst@, or @link cupsArrayGetLast@ to set the current
// element.
//
// @private@
//

void *                                  // O - Next element or @code NULL@
cupsArrayGetNext(cups_array_t *a)       // I - Array
{
  // Range check input...
  if (!a || a->num_elements == 0)
    return (NULL);
  else if (a->current == SIZE_MAX)
    return (cupsArrayGetElement(a, 0)); 
  else
    return (cupsArrayGetElement(a, a->current + 1));
} 

//
// 'cupsCopyString()' - Safely copy a UTF-8 string.
//
// @private@
//

size_t                                  // O - Length of string
cupsCopyString(char       *dst,         // O - Destination string
               const char *src,         // I - Source string
               size_t     dstsize)      // I - Size of destination string buffer
{
  size_t        srclen;                 // Length of source string


  // Range check input...
  if (!dst || !src || dstsize == 0)
  {
    if (dst)
      *dst = '\0';
    return (0);
  }

  // Figure out how much room is needed...
  dstsize --;

  srclen = strlen(src);

  // Copy the appropriate amount...
  if (srclen <= dstsize)
  {
    // Source string will fit...
    memmove(dst, src, srclen);
    dst[srclen] = '\0';
  }
  else
  {
    // Source string too big, copy what we can and clean up the end...
    memmove(dst, src, dstsize);
    dst[dstsize] = '\0';

    validate_end(dst, dst + dstsize);
  }

  return (srclen);
}
#endif // CUPSFILTERS_PROVIDE_LEGACY_CUPS_API

//
// Local functions...
//

static int			compare_overrides(cf_filter_override_t *a, cf_filter_override_t *b);
#if CUPS_VERSION_MAJOR == 2 && CUPS_VERSION_MINOR < 5
static const char		*skip_collection(const char *s);
#endif // CUPS_VERSION_MAJOR == 2 && CUPS_VERSION_MINOR < 5
static cf_filter_override_t	*copy_override(cf_filter_override_t *is);
static const char		*get_option(const char *name, size_t num_options, cups_option_t *options);
static bool			in_ranges(cf_filter_range_t *ranges, size_t num_ranges, int page);
static bool			parse_media(const char *value, cups_media_t *media);
static void			parse_ranges(const char *value, cf_filter_range_t **ranges, size_t *num_ranges);


//
// '_cfFilterOptionsIsInputPageInRange()' - Check whether an input page number is included in the "input-page-ranges" value(s).
//
// @private@
//

bool	       // O - `true` if page in ranges, `false` otherwise
_cfFilterOptionsIsInputPageInRange(cf_filter_options_t *ippo,  // I - IPP options
                                   int           page)	      // I - Input page number (starting at 1)
{
  return (!ippo || in_ranges(ippo->input_page_ranges, ippo->num_input_page_ranges, page));
}


//
// '_cfFilterOptionsIsPageInRange()' - Check whether an output page number is included in the "page-ranges" value(s).
//
// @private@
//

bool	       // O - `true` if page in ranges, `false` otherwise
_cfFilterOptionsIsPageInRange(cf_filter_options_t *ippo,  // I - IPP options
                              int           page)	 // I - Output page number (starting at 1)
{
  return (!ippo || in_ranges(ippo->page_ranges, ippo->num_page_ranges, page));
}


//
// '_cfFilterOptionsIsPrintAsImage()' - Check whether "print-as-image" is enabled.
//
// @private@
//

bool						// O - `true` if enabled, `false` otherwise
_cfFilterOptionsIsPrintAsImage(
    size_t        num_options,			// I - Number of command-line options
    cups_option_t *options,			// I - Command-line options
    ipp_t         *job_attrs)			// I - Job IPP attributes or `NULL`
{
  const char	*value;				// Option value
  ipp_attribute_t *attr;			// IPP attribute


  if ((value = cupsGetOption("print-as-image", num_options, options)) == NULL)
    value = cupsGetOption("PrintAsImage", num_options, options);

  if (value != NULL)
    return (!strcasecmp(value, "true") || !strcasecmp(value, "on") ||
	    !strcasecmp(value, "yes"));

  if (job_attrs &&
      (attr = ippFindAttribute(job_attrs, "print-as-image",
			       IPP_TAG_BOOLEAN)) != NULL)
    return (ippGetBoolean(attr, 0) != 0);

  if ((value = get_option("print-as-image", 0, NULL)) != NULL)
    return (!strcasecmp(value, "true") || !strcasecmp(value, "on") ||
	    !strcasecmp(value, "yes"));

  return (false);
}


//
// '_cfFilterOptionsParseResolution()' - Parse a resolution string such as
//                                       "300dpi", "600x300dpi", or (when
//                                       allow_bare_dpi is true) "300".
//
// @private@
//

bool						// O - `true` on valid resolution, `false` otherwise
_cfFilterOptionsParseResolution(
    const char *value,				// I - Resolution string
    bool       allow_bare_dpi,			// I - Allow values without "dpi" suffix?
    int        *xdpi,				// O - X resolution in DPI
    int        *ydpi)				// O - Y resolution in DPI
{
  char		*end;				// End pointer for strtol
  long		x, y;				// Parsed DPI values


  if (!value || !value[0] || !xdpi || !ydpi || !isdigit(value[0] & 255))
    return (false);

  errno = 0;
  x = strtol(value, &end, 10);
  if (errno == ERANGE || end == value || x <= 0 || x > 100000)
    return (false);

  if (*end == 'x' || *end == 'X')
  {
    const char *ystart = end + 1;

    if (!isdigit(*ystart & 255))
      return (false);
    errno = 0;
    y = strtol(ystart, &end, 10);
    if (errno == ERANGE || end == ystart || y <= 0 || y > 100000)
      return (false);
  }
  else
    y = x;

  if (strcasecmp(end, "dpi") != 0 && !(allow_bare_dpi && *end == '\0'))
    return (false);

  *xdpi = (int)x;
  *ydpi = (int)y;
  return (true);
}


//
// '_cfFilterOptionsResolvePrintAsImageResolution()' - Resolve the optional
//   "print-as-image-resolution" / "print-as-image-dpi" override (including PPD
//   aliases, job IPP attributes, and IPP_* / IPP_*_DEFAULT env vars).
//
// @private@
//

bool						// O - `true` if resolved, `false` otherwise
_cfFilterOptionsResolvePrintAsImageResolution(
    cf_filter_data_t *data,			// I - Filter data or `NULL`
    size_t           num_options,		// I - Number of command-line options
    cups_option_t    *options,			// I - Command-line options
    int              *xdpi,			// O - X resolution in DPI
    int              *ydpi)			// O - Y resolution in DPI
{
  const char		*value = NULL;		// Option value
  char			buf[256];		// Buffer for IPP attribute string
  ipp_attribute_t	*attr;			// IPP attribute


  if (!xdpi || !ydpi)
    return (false);

  // 1. Explicit command-line options (and PPD aliases)
  if ((value = cupsGetOption("print-as-image-resolution",
			     num_options, options)) == NULL &&
      (value = cupsGetOption("print-as-image-dpi",
			     num_options, options)) == NULL &&
      (value = cupsGetOption("PrintAsImageResolution",
			     num_options, options)) == NULL)
    value = cupsGetOption("PrintAsImageDPI", num_options, options);

  // 2. Job IPP attributes
  if (!value && data && data->job_attrs)
  {
    if ((attr = ippFindAttribute(data->job_attrs, "print-as-image-resolution",
				 IPP_TAG_ZERO)) != NULL ||
	(attr = ippFindAttribute(data->job_attrs, "print-as-image-dpi",
				 IPP_TAG_ZERO)) != NULL)
    {
      ippAttributeString(attr, buf, sizeof(buf));
      value = buf;
    }
  }

  // 3. IPP_* and IPP_*_DEFAULT environment variables
  if (!value &&
      (value = get_option("print-as-image-resolution", 0, NULL)) == NULL)
    value = get_option("print-as-image-dpi", 0, NULL);

  return (value && _cfFilterOptionsParseResolution(value, true, xdpi, ydpi));
}


//
// '_cfFilterOptionsDelete()' - Free memory used by IPP options.
//
// @private@
//

void
_cfFilterOptionsDelete(cf_filter_options_t *ippo)	// I - IPP options
{
  // Range check input...
  if (!ippo)
    return;

  // Free memory
  cupsArrayDelete(ippo->overrides);
  free(ippo->input_page_ranges);
  free(ippo->page_ranges);
  free(ippo);
}

//
// '_cfFilterOptionsCreate()' - Allocate memory for IPP options and populate.
//
// This function initializes an `cf_filter_options_t` structure from the environment,
// the command-line options passed in "num_options" and "options", and the
// filter data passed in "data" (copies, job title and user, and the printer's
// "sides" default and page dimensions).
//
// @private@
//

cf_filter_options_t *			    // O - IPP options
_cfFilterOptionsCreate(cf_filter_data_t *data,	    // I - Filter data or `NULL`
               size_t num_options,   // I - Number of command-line options
               cups_option_t *options)	    // I - Command-line options
{
  cf_filter_options_t	*ippo;		// IPP options
  const char	*value;			// Option value...
  int		intvalue;		// Integer value...
  size_t	i;			// Looping var
  size_t	num_col;		// Number of collection values
  cups_option_t	*col;			// Collection values
  const char	*nextcol;		// Next collection value


  // Allocate memory and set defaults...
  if ((ippo = calloc(1, sizeof(cf_filter_options_t))) == NULL)
    return (NULL);

  ippo->copies                     = 1;
  ippo->collate                    = false;
  ippo->booklet                    = CF_PDFTOPDF_BOOKLET_OFF;
  ippo->booklet_signature          = -1;
  ippo->image_orientation          = CF_FILTER_ORIENT_NONE;
  ippo->multiple_document_handling = CF_FILTER_HANDLING_COLLATED_COPIES;
  ippo->print_scaling 		   = CF_FILTER_SCALING_AUTO;
  ippo->number_up                  = 1;
  ippo->orientation_requested      = CF_FILTER_ORIENT_NONE;
  ippo->page_set      		   = CF_FILTER_PAGESET_ALL;
  ippo->reverse_order 		   = false;
  ippo->even_duplex                = false;
  ippo->mirror                     = false;
  ippo->pdf_auto_rotate            = false;
  ippo->page_top                   = -1;
  ippo->page_left                  = -1;
  ippo->page_right                 = -1;
  ippo->page_bottom                = -1;

  cupsCopyString(ippo->number_up_layout, "lrtb", sizeof(ippo->number_up_layout));
  cupsCopyString(ippo->page_border, "none", sizeof(ippo->page_border));
  cupsCopyString(ippo->page_label, "", sizeof(ippo->page_label));
  cupsCopyString(ippo->job_name, "Untitled", sizeof(ippo->job_name));
  cupsCopyString(ippo->job_originating_user_name, "Guest", sizeof(ippo->job_originating_user_name));
  cupsCopyString(ippo->job_sheets, "none", sizeof(ippo->job_sheets));
  cupsCopyString(ippo->sides, "one-sided", sizeof(ippo->sides));

  // "media" and "media-col" needs to be handled specially to make sure that
  // "media" can override "media-col-default"...
  if ((value = cupsGetOption("media", num_options, options)) == NULL)
    value = getenv("IPP_MEDIA");

  if (!value)
  {
    if ((value = get_option("media-col", num_options, options)) == NULL)
      value = get_option("media", num_options, options);
  }

  if (value)
    parse_media(value, &ippo->media);
  else
    parse_media(DEFAULT_SIZE_NAME, &ippo->media);

  ippo->job_error_sheet.media = ippo->media;
  ippo->job_sheets_media      = ippo->media;
  ippo->separator_media       = ippo->media;

  // Set the rest of the options...
  if ((value = get_option("outputorder", num_options, options)) != NULL ||
      (value = cupsGetOption("output-order", num_options, options)) != NULL)
  {
    if (!strcasecmp(value, "reverse"))
      ippo->reverse_order = true;
  }

  if ((value = get_option("landscape", num_options, options)) != NULL &&
      strcasecmp(value, "false") && strcasecmp(value, "off") &&
      strcasecmp(value, "no"))
  {
    ippo->orientation_requested = CF_FILTER_ORIENT_LANDSCAPE;
  }

  if ((value = get_option("Duplex", num_options, options)) != NULL)
  {
    if (!strcasecmp(value, "true") || !strcasecmp(value, "on") || !strcasecmp(value, "yes") ||
        !strcasecmp(value, "DuplexNoTumble"))
      cupsCopyString(ippo->sides, "two-sided-long-edge", sizeof(ippo->sides));
    else if (!strcasecmp(value, "DuplexTumble"))
      cupsCopyString(ippo->sides, "two-sided-short-edge", sizeof(ippo->sides));
  }

  if ((value = get_option("even-duplex", num_options, options)) != NULL &&
      (!strcasecmp(value, "true") || !strcasecmp(value, "on") ||
       !strcasecmp(value, "yes")))
    ippo->even_duplex = true;

  if ((value = get_option("Collate", num_options, options)) != NULL &&
    (!strcasecmp(value, "true") || !strcasecmp(value, "on") || !strcasecmp(value, "yes")))
  {
    ippo->multiple_document_handling = CF_FILTER_HANDLING_COLLATED_COPIES;
  }

  if (((value = get_option("fitplot", num_options, options)) != NULL ||
       (value = get_option("fit-to-page", num_options, options)) != NULL) &&
      strcasecmp(value, "false") && strcasecmp(value, "off") &&
      strcasecmp(value, "no"))
    ippo->print_scaling = CF_FILTER_SCALING_FIT;

  if ((value = get_option("fill", num_options, options)) != NULL &&
      (!strcasecmp(value, "true") || !strcasecmp(value, "yes")))
    ippo->print_scaling = CF_FILTER_SCALING_FILL;

  if ((value = get_option("crop-to-fit", num_options, options)) != NULL &&
      (!strcasecmp(value, "true") || !strcasecmp(value, "yes")))
    ippo->print_scaling = CF_FILTER_SCALING_NONE;

  if ((value = get_option("mirror", num_options, options)) != NULL ||
      (value = get_option("mirror-print", num_options, options)) != NULL)
  {
    if (!strcasecmp(value, "true") || !strcasecmp(value, "on") || 
        !strcasecmp(value, "yes"))
    {
      ippo->mirror = true;
    }
  }

  if ((value = get_option("page-border", num_options, options)) != NULL)
  {
    static const char * const borders[] =
    {					// "page-border" values
      "none",
      "single",
      "single-thick",
      "double",
      "double-thick"
    };

    // pdftopdf draws a border for anything but "none", so unknown values
    // must not get through; match without case like libcupsfilters 2.1.x...
    for (i = 0; i < (sizeof(borders) / sizeof(borders[0])); i ++)
    {
      if (!strcasecmp(value, borders[i]))
      {
        cupsCopyString(ippo->page_border, borders[i], sizeof(ippo->page_border));
        break;
      }
    }

    if (i >= (sizeof(borders) / sizeof(borders[0])) && data && data->logfunc)
      data->logfunc(data->logdata, CF_LOGLEVEL_WARN,
		    "cfFilterPDFToPDF: Unsupported page-border value %s, using page-border=none", value);
  }

  if ((value = get_option("page-top", num_options, options)) != NULL)
    ippo->page_top = atoi(value);
  if ((value = get_option("page-left", num_options, options)) != NULL)
    ippo->page_left = atoi(value);
  if ((value = get_option("page-right", num_options, options)) != NULL)
    ippo->page_right = atoi(value);
  if ((value = get_option("page-bottom", num_options, options)) != NULL)
    ippo->page_bottom = atoi(value);

  // The CUPS server's classification comes first, like in 2.1.x...
  if ((value = getenv("CLASSIFICATION")) != NULL)
    cupsCopyString(ippo->page_label, value, sizeof(ippo->page_label));

  if ((value = get_option("page-label", num_options, options)) != NULL)
  {
    if (ippo->page_label[0])
      cupsConcatString(ippo->page_label, " - ", sizeof(ippo->page_label));
    cupsConcatString(ippo->page_label, value, sizeof(ippo->page_label));
  }

  if (((value = get_option("copies", num_options, options)) != NULL ||
       (value = get_option("Copies", num_options, options)) != NULL ||
       (value = get_option("num-copies", num_options, options)) != NULL ||
       (value = get_option("NumCopies", num_options, options)) != NULL) && 
	(intvalue = atoi(value)) >= 1 && intvalue <= 999)
    ippo->copies = intvalue;

  // CUPS passes the copy count through the standard "copies" filter argument
  // (argv[4], exposed as data->copies) and strips the "copies" option from
  // the options string (argv[5]).  Honor data->copies as a fallback so that
  // printing multiple copies works for raster drivers going through the
  // "universal" filter.
  if (data && data->copies > 1 && ippo->copies <= 1)
    ippo->copies = data->copies;

  if ((value = get_option("page-set", num_options, options)) != NULL)
  {
    if (!strcasecmp(value, "odd"))
      ippo->page_set = CF_FILTER_PAGESET_ODD;
    else if (!strcasecmp(value, "even"))
      ippo->page_set = CF_FILTER_PAGESET_EVEN;
  }

  if ((value = get_option("force-front-side", num_options, options)) != NULL)
  {
    const char	*ptr;			// Pointer into value

    ptr = value;
    while (ptr && *ptr && isdigit(*ptr & 255) && ippo->num_force_front_side < (sizeof(ippo->force_front_side) / sizeof(ippo->force_front_side[0])))
    {
      ippo->force_front_side[ippo->num_force_front_side ++] = (int)strtol(ptr, (char **)&ptr, 10);

      if (ptr && *ptr == ',')
        ptr ++;
    }
  }

  if ((value = get_option("image-orientation", num_options, options)) != NULL && (intvalue = atoi(value)) >= CF_FILTER_ORIENT_PORTRAIT && intvalue <= CF_FILTER_ORIENT_NONE)
    ippo->image_orientation = (cf_filter_orient_t)intvalue;

  if ((value = get_option("imposition-template", num_options, options)) != NULL ||
      (value = get_option("booklet", num_options, options)) != NULL)
  {
    if (!strcasecmp(value, "shuffle-only"))
      ippo->booklet = CF_PDFTOPDF_BOOKLET_JUST_SHUFFLE;
    else if (!strcasecmp(value, "yes") ||
             !strcasecmp(value, "on") ||
             !strcasecmp(value, "true") ||
             !strcasecmp(value, "booklet"))
      ippo->booklet = CF_PDFTOPDF_BOOKLET_ON;
    else if (strcasecmp(value, "no") &&
             strcasecmp(value, "false") &&
             strcasecmp(value, "none") &&
             data && data->logfunc)
      data->logfunc(data->logdata, CF_LOGLEVEL_WARN,
		    "cfFilterPDFToPDF: Unsupported booklet value %s, using booklet off", value);
  }

  if ((value = get_option("booklet-signature", num_options, options)) != NULL)
  {
    intvalue = atoi(value);
    if (intvalue > 0)
      ippo->booklet_signature = intvalue;
    else if (data && data->logfunc)
      data->logfunc(data->logdata, CF_LOGLEVEL_WARN,
		    "cfFilterPDFToPDF: Unsupported booklet-signature value %s, using all pages", value);
  }

  if ((value = get_option("job-error-sheet", num_options, options)) != NULL)
  {
    // Parse job-error-sheet collection value...
    num_col = cupsParseOptions(value, /*end*/NULL, 0, &col);

    if ((value = cupsGetOption("job-error-sheet-when", num_col, col)) != NULL)
    {
      if (!strcmp(value, "always"))
        ippo->job_error_sheet.report = CF_FILTER_ERROR_REPORT_ALWAYS;
      else if (!strcmp(value, "on-error"))
        ippo->job_error_sheet.report = CF_FILTER_ERROR_REPORT_ON_ERROR;
    }

    cupsFreeOptions(num_col, col);
  }

  // CUPS passes the job title and user as argv[3] and argv[2], not as
  // "job-name" and "job-originating-user-name" options, so use them for the
  // banner unless the options are present.
  if (data && data->job_title && data->job_title[0] &&
      !cupsGetOption("job-name", num_options, options))
    value = data->job_title;
  else
    value = get_option("job-name", num_options, options);

  if (value)
    cupsCopyString(ippo->job_name, value, sizeof(ippo->job_name));

  if (data && data->job_user && data->job_user[0] &&
      !cupsGetOption("job-originating-user-name", num_options, options))
    value = data->job_user;
  else
    value = get_option("job-originating-user-name", num_options, options);

  if (value)
    cupsCopyString(ippo->job_originating_user_name, value, sizeof(ippo->job_originating_user_name));

  if ((value = get_option("job-pages-per-set", num_options, options)) != NULL && (intvalue = atoi(value)) >= 1)
    ippo->job_pages_per_set = intvalue;

  if ((value = get_option("job-sheet-message", num_options, options)) != NULL)
    cupsCopyString(ippo->job_sheet_message, value, sizeof(ippo->job_sheet_message));

  if ((value = get_option("job-sheets-col", num_options, options)) != NULL)
  {
    // Parse "job-sheets-col" collection value...
    num_col = cupsParseOptions(value, /*end*/NULL, 0, &col);

    if ((value = cupsGetOption("media-col", num_col, col)) == NULL)
      value = cupsGetOption("media", num_col, col);

    if (value)
      parse_media(value, &ippo->job_sheets_media);

    if ((value = get_option("job-sheets", num_col, col)) == NULL)
      value = "standard";

    cupsCopyString(ippo->job_sheets, value, sizeof(ippo->job_sheets));
    cupsFreeOptions(num_col, col);
  }
  else if ((value = get_option("job-sheets", num_options, options)) != NULL)
  {
    cupsCopyString(ippo->job_sheets, value, sizeof(ippo->job_sheets));
  }

  if ((value = get_option("multiple-document-handling", num_options, options)) != NULL)
  {
    static const char * const handlings[] =
    {					// "multiple-document-handling" values
      "separate-documents-collated-copies",
      "separate-documents-uncollated-copies",
      "single-document",
      "single-document-new-sheet"
    };

    for (i = 0; i < (sizeof(handlings) / sizeof(handlings[0])); i ++)
    {
      if (!strcmp(value, handlings[i]))
      {
        ippo->multiple_document_handling = (cf_filter_handling_t)i;
        break;
      }
    }
  }

  // Collated copies?  Like the QPDF-based pdftopdf, "Collate" and
  // "sheet-collate" come first, then "multiple-document-handling" from the
  // job or the printer's default...
  if ((value = cupsGetOption("Collate", num_options, options)) != NULL &&
      (!strcasecmp(value, "true") || !strcasecmp(value, "on") || !strcasecmp(value, "yes")))
    ippo->collate = true;
  else if ((value = cupsGetOption("sheet-collate", num_options, options)) != NULL)
    ippo->collate = strcasecmp(value, "uncollated") != 0;
  else if ((value = cupsGetOption("multiple-document-handling", num_options, options)) != NULL ||
           (data &&
            (value = cfIPPAttrEnumValForPrinter(data->printer_attrs, data->job_attrs,
                                                "multiple-document-handling")) != NULL))
    ippo->collate = strcasecmp(value, "separate-documents-uncollated-copies") != 0;

  if ((value = get_option("number-up", num_options, options)) != NULL)
  {
    // Only these counts fill a grid of rows and columns; print others 1-up
    // like libcupsfilters 2.1.x, so they also keep the page sizes...
    switch (intvalue = atoi(value))
    {
      case 1 : case 2 : case 3 : case 4 : case 6 : case 8 :
      case 9 : case 10 : case 12 : case 15 : case 16 :
          ippo->number_up = intvalue;
          break;

      default :
          if (data && data->logfunc)
            data->logfunc(data->logdata, CF_LOGLEVEL_WARN,
			  "cfFilterPDFToPDF: Unsupported number-up value %s, using number-up=1", value);
          break;
    }
  }

  if ((value = get_option("number-up-layout", num_options, options)) != NULL)
    cupsCopyString(ippo->number_up_layout, value, sizeof(ippo->number_up_layout));

  if ((value = get_option("orientation-requested", num_options, options)) != NULL &&
    (intvalue = atoi(value), intvalue >= CF_FILTER_ORIENT_PORTRAIT && intvalue <= CF_FILTER_ORIENT_NONE))
  {
    ippo->orientation_requested = (cf_filter_orient_t)intvalue;
  }

  if ((value = get_option("output-bin", num_options, options)) != NULL)
    cupsCopyString(ippo->output_bin, value, sizeof(ippo->output_bin));

  if ((value = get_option("page-delivery", num_options, options)) != NULL)
  {
    static const char * const deliveries[] =
    {					// "page-delivery" values
      "same-order-face-down",
      "same-order-face-up",
      "reverse-order-face-down",
      "reverse-order-face-up"
    };

    for (i = 0; i < (sizeof(deliveries) / sizeof(deliveries[0])); i ++)
    {
      if (!strcmp(value, deliveries[i]))
      {
        ippo->page_delivery = (cf_filter_delivery_t)i;
        break;
      }
    }
  }

  // "input-page-ranges" selects input pages before number-up, booklet, ...,
  // "page-ranges" the output pages after them, like in 2.1.x...
  if ((value = get_option("input-page-ranges", num_options, options)) != NULL)
    parse_ranges(value, &ippo->input_page_ranges, &ippo->num_input_page_ranges);

  if ((value = get_option("page-ranges", num_options, options)) != NULL)
    parse_ranges(value, &ippo->page_ranges, &ippo->num_page_ranges);

  if ((value = get_option("print-color-mode", num_options, options)) != NULL)
    cupsCopyString(ippo->print_color_mode, value, sizeof(ippo->print_color_mode));

  if ((value = get_option("print-content-optimize", num_options, options)) != NULL)
    cupsCopyString(ippo->print_content_optimize, value, sizeof(ippo->print_content_optimize));

  if ((value = get_option("print-quality", num_options, options)) != NULL && (intvalue = atoi(value)) >= IPP_QUALITY_DRAFT && intvalue <= IPP_QUALITY_HIGH)
    ippo->print_quality = (ipp_quality_t)intvalue;

  if ((value = get_option("print-rendering-intent", num_options, options)) != NULL)
    cupsCopyString(ippo->print_rendering_intent, value, sizeof(ippo->print_rendering_intent));

  if ((value = get_option("print-scaling", num_options, options)) != NULL)
  {
    static const char * const scalings[] =
    {					// "print-scaling" values
      "auto",
      "auto-fit",
      "fill",
      "fit",
      "none"
    };

    for (i = 0; i < (sizeof(scalings) / sizeof(scalings[0])); i ++)
    {
      if (!strcmp(value, scalings[i]))
      {
        ippo->print_scaling = (cf_filter_septype_t)i;
        break;
      }
    }
  }

  if ((value = get_option("printer-resolution", num_options, options)) != NULL)
  {
    int	xdpi, ydpi;			// X/Y resolution values

    if (_cfFilterOptionsParseResolution(value, false, &xdpi, &ydpi))
    {
      ippo->printer_resolution[0] = xdpi;
      ippo->printer_resolution[1] = ydpi;
    }
  }

  ippo->print_as_image = _cfFilterOptionsIsPrintAsImage(num_options, options,
							data ? data->job_attrs : NULL);

  {
    int	xdpi, ydpi;			// X/Y resolution values

    if (_cfFilterOptionsResolvePrintAsImageResolution(data, num_options,
						      options, &xdpi, &ydpi))
    {
      ippo->print_as_image_resolution[0] = xdpi;
      ippo->print_as_image_resolution[1] = ydpi;
    }
  }

  if ((value = get_option("separator-sheets", num_options, options)) != NULL)
  {
    // Parse separator-sheets collection value...
    num_col = cupsParseOptions(value, /*end*/NULL, 0, &col);

    if ((value = cupsGetOption("media-col", num_col, col)) == NULL)
      value = cupsGetOption("media", num_col, col);

    if (value)
      parse_media(value, &ippo->separator_media);

    if ((value = get_option("separator-sheets-type", num_col, col)) != NULL)
    {
      static const char * const types[] =
      {					// "separator-sheets-type" values
	"none",
	"slip-sheets",
	"start-sheet",
	"end-sheet",
	"both-sheets"
      };

      for (i = 0; i < (sizeof(types) / sizeof(types[0])); i ++)
      {
	if (!strcmp(value, types[i]))
	{
	  ippo->separator_type = (cf_filter_septype_t)i;
	  break;
	}
      }
    }

    cupsFreeOptions(num_col, col);
  }

  // Without "sides" or "Duplex" in the job, use the printer's default for
  // "sides", as the QPDF-based pdftopdf did.  With a PPD, libppd provides it
  // from *DefaultDuplex.  Documents and copies are only padded to whole
  // sheets, and reversed pages are only paired correctly on the sheets, if
  // pdftopdf knows that the job is printed duplex.
  if ((value = get_option("sides", num_options, options)) != NULL ||
      (data && !get_option("Duplex", num_options, options) &&
       (value = cfIPPAttrEnumValForPrinter(data->printer_attrs,
					   data->job_attrs, "sides")) != NULL))
    cupsCopyString(ippo->sides, value, sizeof(ippo->sides));

  if ((value = get_option("x-image-position", num_options, options)) != NULL)
  {
    static const char * const positions[] =
    {					// "x-image-position" values
      "none",
      "left",
      "center",
      "right"
    };

    for (i = 0; i < (sizeof(positions) / sizeof(positions[0])); i ++)
    {
      if (!strcmp(value, positions[i]))
      {
	ippo->x_image_position = (cf_filter_imgpos_t)i;
	break;
      }
    }
  }

  if ((value = get_option("x-image-shift", num_options, options)) != NULL)
    ippo->x_side1_image_shift = ippo->x_side2_image_shift = atoi(value);

  if ((value = get_option("x-side1-image-shift", num_options, options)) != NULL)
    ippo->x_side1_image_shift = atoi(value);

  if ((value = get_option("x-side2-image-shift", num_options, options)) != NULL)
    ippo->x_side2_image_shift = atoi(value);

  if ((value = get_option("y-image-position", num_options, options)) != NULL)
  {
    static const char * const positions[] =
    {					// "y-image-position" values
      "none",
      "bottom",
      "center",
      "top"
    };

    for (i = 0; i < (sizeof(positions) / sizeof(positions[0])); i ++)
    {
      if (!strcmp(value, positions[i]))
      {
	ippo->y_image_position = (cf_filter_imgpos_t)i;
	break;
      }
    }
  }

  if ((value = get_option("y-image-shift", num_options, options)) != NULL)
    ippo->y_side1_image_shift = ippo->y_side2_image_shift = atoi(value);

  if ((value = get_option("y-side1-image-shift", num_options, options)) != NULL)
    ippo->y_side1_image_shift = atoi(value);

  if ((value = get_option("y-side2-image-shift", num_options, options)) != NULL)
    ippo->y_side2_image_shift = atoi(value);

  if ((value = get_option("overrides", num_options, options)) != NULL && *value == '{')
  {
    // Parse "overrides" collection value(s)...
    cf_filter_override_t override;		// overrides value

    ippo->overrides = cupsArrayNew1((cups_array_cb_t)compare_overrides, NULL, NULL, 0, (cups_acopy_cb_t)copy_override, (cups_afree_cb_t)free);

    for (nextcol = value; nextcol && *nextcol;)
    {
      // Get the next collection value
      if (*nextcol == ',')
        nextcol ++;

#if CUPS_VERSION_MAJOR == 2 && CUPS_VERSION_MINOR < 5
      // CUPS 2.4's cupsParseOptions() has no "end" argument and can read
      // past nested braces, so find the end of this collection value
      // ourselves and only give it that part
      {
        const char	*colend = skip_collection(nextcol);
        char		*colstr = strndup(nextcol, (size_t)(colend - nextcol));

        col     = NULL;
        num_col = cupsParseOptions(colstr, NULL, 0, &col);
        free(colstr);
        nextcol = colend;
      }
#else
      num_col = cupsParseOptions(nextcol, &nextcol, 0, &col);
#endif // CUPS_VERSION_MAJOR == 2 && CUPS_VERSION_MINOR < 5

      memset(&override, 0, sizeof(override));

      if ((value = cupsGetOption("document-numbers", num_col, col)) != NULL)
      {
        switch (sscanf(value, "%d-%d", &override.first_document, &override.last_document))
        {
          case 1 :
              override.last_document = override.first_document;
              break;

          case 2 :
              break;

	  default :
	      override.first_document = 0;
	      override.last_document  = 0;
	      break;
        }
      }

      if ((value = cupsGetOption("page-numbers", num_col, col)) != NULL)
      {
        switch (sscanf(value, "%d-%d", &override.first_page, &override.last_page))
        {
          case 1 :
              override.last_page = override.first_page;
              break;

          case 2 :
              break;

	  default :
	      override.first_page = 0;
	      override.last_page  = 0;
	      break;
        }
      }

      if ((value = cupsGetOption("media", num_col, col)) == NULL)
        value = cupsGetOption("media-col", num_col, col);
      if (value)
        parse_media(value, &override.media);

      if ((value = cupsGetOption("orientation-requests", num_col, col)) != NULL && (intvalue = atoi(value)) >= CF_FILTER_ORIENT_PORTRAIT && intvalue <= CF_FILTER_ORIENT_NONE)
        override.orientation_requested = (cf_filter_orient_t)intvalue;

      cupsArrayAdd(ippo->overrides, &override);
      cupsFreeOptions(num_col, col);
    }
  }

  // Auto-rotate pages to fit the paper unless an orientation was
  // requested; "pdfAutoRotate"/"pdftopdfAutoRotate" override the default...
  ippo->pdf_auto_rotate = ippo->orientation_requested == CF_FILTER_ORIENT_NONE;

  if ((value = get_option("pdfAutoRotate", num_options, options)) != NULL ||
      (value = get_option("pdftopdfAutoRotate", num_options, options)) != NULL)
    ippo->pdf_auto_rotate = strcasecmp(value, "false") &&
			    strcasecmp(value, "off") && strcasecmp(value, "no");

  ippo->page_width_pt  = -1.0f;
  ippo->page_height_pt = -1.0f;
  ippo->page_left_pt   = -1.0f;
  ippo->page_bottom_pt = -1.0f;
  ippo->page_right_pt  = -1.0f;
  ippo->page_top_pt    = -1.0f;

  if (data && data->printer_attrs)
  {
    // A requested size the printer does not support (-1) still counts as
    // requested, the job then gets the printer's default size...
    ippo->pagesize_requested =
        (cfGetPageDimensions(data->printer_attrs, data->job_attrs,
                             (int)num_options, options, NULL, 0,
                             &ippo->page_width_pt, &ippo->page_height_pt,
                             &ippo->page_left_pt, &ippo->page_bottom_pt,
                             &ippo->page_right_pt, &ippo->page_top_pt,
                             NULL, NULL) != 0);
    cfSetPageDimensionsToDefault(&ippo->page_width_pt, &ippo->page_height_pt,
                                 &ippo->page_left_pt, &ippo->page_bottom_pt,
                                 &ippo->page_right_pt, &ippo->page_top_pt,
                                 data->logfunc, data->logdata);

    // Margins can also come on their own, not only inside "media-col"
    if ((value = cupsGetOption("media-left-margin", num_options, options)) != NULL)
      ippo->page_left_pt = atof(value) * 72.0 / 2540.0;
    if ((value = cupsGetOption("media-bottom-margin", num_options, options)) != NULL)
      ippo->page_bottom_pt = atof(value) * 72.0 / 2540.0;
    if ((value = cupsGetOption("media-right-margin", num_options, options)) != NULL)
      ippo->page_right_pt = atof(value) * 72.0 / 2540.0;
    if ((value = cupsGetOption("media-top-margin", num_options, options)) != NULL)
      ippo->page_top_pt = atof(value) * 72.0 / 2540.0;

    // Margins are set for the default page size, so keep using it...
    if (cupsGetOption("media-left-margin", num_options, options) ||
        cupsGetOption("media-bottom-margin", num_options, options) ||
        cupsGetOption("media-right-margin", num_options, options) ||
        cupsGetOption("media-top-margin", num_options, options))
      ippo->pagesize_requested = true;
  }

  if ((!data || !data->printer_attrs) && !ippo->pagesize_requested &&
      ippo->booklet == CF_PDFTOPDF_BOOKLET_OFF && ippo->number_up == 1)
    ippo->print_scaling = CF_FILTER_SCALING_NONE;
  else if (ippo->booklet != CF_PDFTOPDF_BOOKLET_OFF ||
           ippo->number_up > 1)
    ippo->pagesize_requested = true;

  // Return the final IPP options...
  return (ippo);
}


//
// 'compare_overrides()' - Compare two "overrides" values...
//

static int					// O - Result of comparison
compare_overrides(cf_filter_override_t *a,	// I - First override
                  cf_filter_override_t *b)	// I - Second override
{
  if (a->first_document < b->first_document)
    return (-1);
  else if (a->first_document > b->first_document)
    return (1);
  else if (a->last_document < b->last_document)
    return (-1);
  else if (a->last_document > b->last_document)
    return (1);
  else if (a->first_page < b->first_page)
    return (-1);
  else if (a->first_page > b->first_page)
    return (1);
  else if (a->last_page < b->last_page)
    return (-1);
  else if (a->last_page > b->last_page)
    return (1);
  else
    return (0);
}


#if CUPS_VERSION_MAJOR == 2 && CUPS_VERSION_MINOR < 5
//
// 'skip_collection()' - Skip over one "{...}" collection value.
//

static const char *			// O - Pointer after the collection value
skip_collection(const char *s)		// I - Start of the collection value
{
  int	depth = 0;			// Brace nesting depth
  char	quote = '\0';			// Current quote character


  while (*s)
  {
    if (*s == '\\' && s[1])
    {
      // Skip the escaped character
      s += 2;
      continue;
    }

    if (quote)
    {
      if (*s == quote)
        quote = '\0';
    }
    else if (*s == '\'' || *s == '\"')
      quote = *s;
    else if (*s == '{')
      depth ++;
    else if (*s == '}' && --depth <= 0)
      return (s + 1);

    s ++;
  }

  return (s);
}
#endif // CUPS_VERSION_MAJOR == 2 && CUPS_VERSION_MINOR < 5


//
// 'copy_override()' - Copy an "overrides" value.
//

static cf_filter_override_t *		// O - New "overrides" value
copy_override(cf_filter_override_t *ov)	// I - "overrides" value
{
  cf_filter_override_t	*nov;		// New "overrides" value


  if ((nov = (cf_filter_override_t *)malloc(sizeof(cf_filter_override_t))) != NULL)
    memcpy(nov, ov, sizeof(cf_filter_override_t));

  return (nov);
}


//
// 'get_option()' - Get the value of an option from the command-line or environment.
//

static const char *			// O - Value or `NULL` if not set
get_option(const char    *name,		// I - Attribute name
           size_t        num_options,	// I - Number of command-line options
           cups_option_t *options)	// I - Command-line options
{
  char		temp[1024],		// Temporary environment variable name
		*ptr;			// Pointer into temporary name
  const char	*value;			// Value


  if ((value = cupsGetOption(name, num_options, options)) == NULL)
  {
    // Try finding "IPP_NAME" in the environment...
    snprintf(temp, sizeof(temp), "IPP_%s", name);
    for (ptr = temp + 4; *ptr; ptr ++)
    {
      if (*ptr == '-')
        *ptr = '_';
      else
	*ptr = (char)toupper(*ptr);
    }

    if ((value = getenv(temp)) == NULL)
    {
      // Nope, try "IPP_NAME_DEFAULT" in the environment...
      cupsConcatString(temp, "_DEFAULT", sizeof(temp));
      value = getenv(temp);
    }
  }

  return (value);
}


//
// 'in_ranges()' - Check whether a page number is in the ranges, all pages
//                 are when there are no ranges.
//

static bool				// O - `true` if page in ranges
in_ranges(cf_filter_range_t *ranges,	// I - Ranges
          size_t            num_ranges,	// I - Number of ranges
          int               page)	// I - Page number (starting at 1)
{
  size_t	i;			// Looping var


  if (num_ranges == 0)
    return (true);

  for (i = 0; i < num_ranges; i ++)
  {
    if (page >= ranges[i].lower && page <= ranges[i].upper)
      return (true);
  }

  return (false);
}


//
// 'parse_media()' - Parse a media/media-col value.
//

static bool				// O - `true` on success, `false` on error
parse_media(const char   *value,	// I - "media" or "media-col" value
            cups_media_t *media)	// O - Media value
{
  bool		margins_set = false,	// Have margins been set?
		ret = true;		// Return value
  pwg_media_t	*pwg = NULL;		// PWG media values


  // Initialize media
  memset(media, 0, sizeof(cups_media_t));

  if (*value == '{')
  {
    // Parse a "media-col" value...
    size_t	num_col;		// Number of "media-col" values
    cups_option_t *col;			// "media-col" values
    const char	*bottom_margin,		// "media-bottom-margin" value
  		*color,			// "media-color" value
		*left_margin,		// "media-left-margin" value
		*right_margin,		// "media-right-margin" value
		*size_col,		// "media-size" value
		*size_name,		// "media-size-name" value
		*source,		// "media-source" value
		*top_margin,		// "media-top-margin" value
		*type;			// "media-type" value

    num_col = cupsParseOptions(value, /*end*/NULL, 0, &col);
    if ((size_name = cupsGetOption("media-size-name", num_col, col)) != NULL)
    {
      if ((pwg = pwgMediaForPWG(size_name)) != NULL)
        cupsCopyString(media->media, size_name, sizeof(media->media));
      else
        ret = false;
    }
    else if ((size_col = cupsGetOption("media-size", num_col, col)) != NULL)
    {
      size_t		num_size;	// Number of collection values
      cups_option_t	*size;		// Collection values
      const char	*x_dim,		// x-dimension
			*y_dim;		// y-dimension

      num_size = cupsParseOptions(size_col, /*end*/NULL, 0, &size);
      if ((x_dim = cupsGetOption("x-dimension", num_size, size)) != NULL && (y_dim = cupsGetOption("y-dimension", num_size, size)) != NULL && (pwg = pwgMediaForSize(atoi(x_dim), atoi(y_dim))) != NULL)
        cupsCopyString(media->media, pwg->pwg, sizeof(media->media));
      else
        ret = false;

      cupsFreeOptions(num_size, size);
    }

    if (pwg)
    {
      // Copy width/length...
      media->width  = pwg->width;
      media->length = pwg->length;
    }

    // Get other media-col values...
    if ((bottom_margin = cupsGetOption("media-bottom-margin", num_col, col)) != NULL)
      media->bottom = atoi(bottom_margin);
    if ((left_margin = cupsGetOption("media-left-margin", num_col, col)) != NULL)
      media->left = atoi(left_margin);
    if ((right_margin = cupsGetOption("media-right-margin", num_col, col)) != NULL)
      media->right = atoi(right_margin);
    if ((top_margin = cupsGetOption("media-top-margin", num_col, col)) != NULL)
      media->top = atoi(top_margin);
    margins_set = bottom_margin != NULL || left_margin != NULL || right_margin != NULL || top_margin != NULL;

    if ((color = cupsGetOption("media-color", num_col, col)) != NULL)
      cupsCopyString(media->color, color, sizeof(media->color));
    if ((source = cupsGetOption("media-source", num_col, col)) != NULL)
      cupsCopyString(media->source, source, sizeof(media->source));
    if ((type = cupsGetOption("media-type", num_col, col)) != NULL)
      cupsCopyString(media->type, type, sizeof(media->type));

    // Free the "media-col" values...
    cupsFreeOptions(num_col, col);
  }
  else if ((pwg = pwgMediaForPWG(value)) != NULL)
  {
    // Use "media" size name...
    cupsCopyString(media->media, value, sizeof(media->media));
    media->width  = pwg->width;
    media->length = pwg->length;
  }
  else
  {
    // No media... :(
    ret = false;
  }

  // Set some defaults...
  if (!media->color[0])
    cupsCopyString(media->color, DEFAULT_COLOR, sizeof(media->color));

  if (!media->media[0])
  {
    pwg = pwgMediaForPWG(DEFAULT_SIZE_NAME);
    cupsCopyString(media->media, DEFAULT_SIZE_NAME, sizeof(media->media));
    media->width  = pwg->width;
    media->length = pwg->length;
  }

  if (!margins_set)
  {
    if (!strcmp(media->media, "iso_a6_105x148mm") || !strcmp(media->media, "na_index-4x6_4x6in") || !strcmp(media->media, "na_5x7_5x7in") || !strcmp(media->media, "na_govt-letter_8x10in") || strstr(media->media, "photo") != NULL)
    {
      // Standard photo sizes so use borderless margins...
      media->bottom = media->top = 0;
      media->left = media->right = 0;
    }
    else
    {
      // Normal media sizes so use default margins...
      media->bottom = media->top = DEFAULT_MARGIN_BOTTOM_TOP;
      media->left = media->right = DEFAULT_MARGIN_LEFT_RIGHT;
    }
  }

  if (!media->source[0])
    cupsCopyString(media->source, DEFAULT_SOURCE, sizeof(media->source));

  if (!media->type[0])
  {
    if (media->bottom == 0 && media->left == 0 && media->right == 0 && media->top == 0)
    {
      // Borderless so use 'photographic' type...
      cupsCopyString(media->type, "photographic", sizeof(media->type));
    }
    else
    {
      // Otherwise default type...
      cupsCopyString(media->type, DEFAULT_TYPE, sizeof(media->type));
    }
  }

  // Return...
  return (ret);
}


//
// 'parse_ranges()' - Parse comma-delimited page ranges.
//

static void
parse_ranges(const char        *value,		// I - "page-ranges" value
             cf_filter_range_t **ranges,	// O - Ranges, free() when done
             size_t            *num_ranges)	// O - Number of ranges
{
  const char	*ptr;				// Pointer into value
  int		first, last;			// First and last page
  size_t	alloc_ranges = 0;		// Allocated ranges
  cf_filter_range_t *temp;			// New ranges array


  ptr = value;
  while (ptr && *ptr && (isdigit(*ptr & 255) || *ptr == '-'))
  {
    // "-N" means pages 1 to N, "N-" page N to the end
    first = *ptr == '-' ? 1 : (int)strtol(ptr, (char **)&ptr, 10);

    if (ptr && *ptr == '-')
    {
      ptr ++;
      last = isdigit(*ptr & 255) ? (int)strtol(ptr, (char **)&ptr, 10) : INT_MAX;
    }
    else
      last = first;

    if (*num_ranges >= alloc_ranges)
    {
      alloc_ranges = alloc_ranges ? 2 * alloc_ranges : 16;
      if ((temp = realloc(*ranges, alloc_ranges * sizeof(cf_filter_range_t))) == NULL)
        break;
      *ranges = temp;
    }

    (*ranges)[*num_ranges].lower = first;
    (*ranges)[*num_ranges].upper = last;
    (*num_ranges) ++;

    if (ptr && *ptr == ',')
      ptr ++;
  }
}

