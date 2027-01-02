//
// Copyright (c) 6-2011, BBR Inc.  All rights reserved.
// Copyright 2024-2026 Uddhav Phatak <uddhavphatak@gmail.com>
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <config.h>

#include <stdio.h>
#include <float.h>
#include <limits.h>
#include <ctype.h>
#include <cupsfilters/debug-internal.h>
#include <cupsfilters/raster.h>
#include <cupsfilters/ipp.h>
#include <cupsfilters/libcups2-private.h>
#include <cups/cups.h>
#include <cups/pwg.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "pdftopdf-private.h"
#include "pdf-private.h"

#include <stdarg.h>
#include <errno.h>

#define MAX_VISITED 20

#define XFORM_TEXT_SIZE         10.0    // Point size of plain text output
#define XFORM_TEXT_HEIGHT       12.0    // Point height of plain text output
#define XFORM_TEXT_WIDTH        0.6     // Width of monospaced characters


//
// 'generate_job_error_sheet()' - Generate a job error sheet.
//

static bool				// O - `true` on success, `false` on failure
generate_job_error_sheet(
    xform_prepare_t  *p)		// I - Preparation data
{
  pdfio_stream_t *st;			// Page stream
  pdfio_obj_t	*courier;		// Courier font
  pdfio_dict_t	*dict;			// Page dictionary
  size_t	i,			// Looping var
		count;			// Number of pages
  const char	*msg;			// Current message
  size_t	mcount;			// Number of messages


  // Create a page dictionary with the Courier font...
  courier = pdfioFileCreateFontObjFromBase(p->pdf, "Courier");
  dict    = pdfioDictCreate(p->pdf);

  pdfioPageDictAddFont(dict, "F1", courier);

  // Figure out how many impressions to produce...
  if (!strcmp(p->options->sides, "one-sided"))
    count = 1;
  else
    count = 2;

  // Create pages...
  for (i = 0; i < count; i ++)
  {
    // Create the error sheet...
    st = _cfPDFCreatePage(p->pdf, dict);

    // The job error sheet is a banner with the following information:
    //
    //   Errors:
    //     ...
    //
    //   Warnings:
    //     ...

    pdfioContentSetFillColorDeviceGray(st, 0.0);
    pdfioContentTextBegin(st);
    pdfioContentTextMoveTo(st, p->crop.x1, p->crop.y2 - 2.0 * XFORM_TEXT_SIZE);
    pdfioContentSetTextFont(st, "F1", 2.0 * XFORM_TEXT_SIZE);
    pdfioContentSetTextLeading(st, 2.0 * XFORM_TEXT_HEIGHT);
    pdfioContentTextShow(st, false, "Errors:\n");

    pdfioContentSetTextFont(st, "F1", XFORM_TEXT_SIZE);
    pdfioContentSetTextLeading(st, XFORM_TEXT_HEIGHT);

    for (msg = (const char *)cupsArrayGetFirst(p->errors), mcount = 0; msg; msg = (const char *)cupsArrayGetNext(p->errors))
    {
      if (*msg == 'E')
      {
	pdfioContentTextShowf(st, false, "  %s\n", msg + 1);
	mcount ++;
      }
    }

    if (mcount == 0)
      pdfioContentTextShow(st, false, "  No Errors\n");

    pdfioContentSetTextFont(st, "F1", 2.0 * XFORM_TEXT_SIZE);
    pdfioContentSetTextLeading(st, 2.0 * XFORM_TEXT_HEIGHT);
    pdfioContentTextShow(st, false, "\n");
    pdfioContentTextShow(st, false, "Warnings:\n");

    pdfioContentSetTextFont(st, "F1", XFORM_TEXT_SIZE);
    pdfioContentSetTextLeading(st, XFORM_TEXT_HEIGHT);

    for (msg = (const char *)cupsArrayGetFirst(p->errors), mcount = 0; msg; msg = (const char *)cupsArrayGetNext(p->errors))
    {
      if (*msg == 'I')
      {
	pdfioContentTextShowf(st, false, "  %s\n", msg + 1);
	mcount ++;
      }
    }

    if (mcount == 0)
      pdfioContentTextShow(st, false, "  No Warnings\n");

    pdfioContentTextEnd(st);
    pdfioStreamClose(st);
  }

  return (true);
}


//
// 'generate_job_sheets()' - Generate a job banner sheet.
//

static bool				// O - `true` on success, `false` on failure
generate_job_sheets(
    xform_prepare_t  *p)		// I - Preparation data
{
  pdfio_stream_t *st;			// Page stream
  pdfio_obj_t	*courier;		// Courier font
  pdfio_dict_t	*dict;			// Page dictionary
  size_t	i,			// Looping var
		count;			// Number of pages

  // Create a page dictionary with the Courier font...
  courier = pdfioFileCreateFontObjFromBase(p->pdf, "Courier");
  dict    = pdfioDictCreate(p->pdf);

  pdfioPageDictAddFont(dict, "F1", courier);

  // Figure out how many impressions to produce...
  if (!strcmp(p->options->sides, "one-sided"))
    count = 1;
  else
    count = 2;

  // Create pages...
  for (i = 0; i < count; i ++)
  {
    st = _cfPDFCreatePage(p->pdf, dict);

    // The job sheet is a banner with the following information:
    //
    //     Title: job-title
    //      User: job-originating-user-name
    //     Pages: job-media-sheets
    //   Message: job-sheet-message

    pdfioContentTextBegin(st);
    pdfioContentSetTextFont(st, "F1", 2.0 * XFORM_TEXT_SIZE);
    pdfioContentSetTextLeading(st, 2.0 * XFORM_TEXT_HEIGHT);
    pdfioContentTextMoveTo(st, p->media.x2 / 8.0, p->media.y2 / 2.0 + 2 * (XFORM_TEXT_HEIGHT + XFORM_TEXT_SIZE));
    pdfioContentSetFillColorDeviceGray(st, 0.0);

    pdfioContentTextShowf(st, false, "  Title: %s\n", p->options->job_name);
    pdfioContentTextShowf(st, false, "   User: %s\n", p->options->job_originating_user_name);
    pdfioContentTextShowf(st, false, "  Pages: %u\n", (unsigned)(p->num_outpages / count));
    if (p->options->job_sheet_message[0])
      pdfioContentTextShowf(st, false, "Message: %s\n", p->options->job_sheet_message);

    pdfioContentTextEnd(st);
    pdfioStreamClose(st);
  }

  return (true);
}


//
// 'job_sheet_wanted()' - Check whether "job-sheets" asks for a start or end
//                        banner.
//
// CUPS passes "job-sheets" as "start" or "start,end".  A single value only
// applies to the start of the job, and "none" disables the banner.
//

static bool				// O - `true` if a banner is wanted
job_sheet_wanted(const char *job_sheets,// I - "job-sheets" value
                 bool       end)	// I - `true` for the end banner
{
  const char	*value = job_sheets,	// Start of the value to check
		*comma;			// Comma separating start and end
  size_t	len;			// Length of the value to check


  comma = strchr(job_sheets, ',');

  if (end)
  {
    if (!comma)
      return (false);

    value = comma + 1;
    len   = strlen(value);
  }
  else if (comma)
    len = (size_t)(comma - value);
  else
    len = strlen(value);

  return (len > 0 && (len != 4 || strncasecmp(value, "none", 4)));
}


//
// 'job_option_requested()' - Check whether the job sets an option.
//
// Like _cfFilterOptionsCreate(), this looks at the job's options (together
// with the job's IPP attributes) and at the "IPP_NAME" and
// "IPP_NAME_DEFAULT" environment variables.
//

static bool				// O - `true` if set, `false` otherwise
job_option_requested(
    const char    *name,		// I - Option name
    int           num_options,		// I - Number of job options
    cups_option_t *options)		// I - Job options and attributes
{
  char		env[256],		// Environment variable name
		*ptr;			// Pointer into name
  size_t	len;			// Length of name


  if (cupsGetOption(name, num_options, options))
    return (true);

  snprintf(env, sizeof(env), "IPP_%s", name);
  for (ptr = env + 4; *ptr; ptr ++)
  {
    if (*ptr == '-')
      *ptr = '_';
    else
      *ptr = (char)toupper(*ptr & 255);
  }

  if (getenv(env))
    return (true);

  len = strlen(env);
  snprintf(env + len, sizeof(env) - len, "_DEFAULT");

  return (getenv(env) != NULL);
}


//
// 'output_order_requested()' - Check whether the job asks for an output
//                              order, page delivery, or output bin.
//
// This checks the same options and environment variables from which
// _cfFilterOptionsCreate() sets the "reverse_order", "page_delivery", and
// "output_bin" members of the filter options.
//

static bool				// O - `true` if requested, `false` otherwise
output_order_requested(
    cf_filter_options_t *options,	// I - IPP options
    int                 num_job_options,// I - Number of job options
    cups_option_t       *job_options)	// I - Job options and attributes
{
  return (options->output_bin[0] ||
          job_option_requested("outputorder", num_job_options, job_options) ||
          cupsGetOption("output-order", num_job_options, job_options) ||
          job_option_requested("page-delivery", num_job_options,
			       job_options));
}



//
// 'media_to_rect()' - Convert `cups_media_t` to `pdfio_rect_t` for media and crop boxes.
//

static void
media_to_rect(cups_media_t *size,       // I - CUPS media (size) information
              pdfio_rect_t *media,      // O - PDF MediaBox value
              pdfio_rect_t *crop)       // O - PDF CropBox value
{
  // cups_media_t uses hundredths of millimeters, pdf_rect_t uses points...
  media->x1 = 0.0;
  media->y1 = 0.0;
  media->x2 = 72.0 * size->width / 2540.0;
  media->y2 = 72.0 * size->length / 2540.0;

  crop->x1  = 72.0 * size->left / 2540.0;
  crop->y1  = 72.0 * size->bottom / 2540.0;
  crop->x2  = 72.0 * (size->width - size->right) / 2540.0;
  crop->y2  = 72.0 * (size->length - size->top) / 2540.0;
}

//
// 'rect_normalize()' - Put a rectangle's corners in lower-left/upper-right
//                      order and check that it is not empty.
//
// A PDF rectangle may be given by any two diagonally opposite corners
// (ISO 32000-1 section 7.9.5), so "[612 792 0 0]" is a valid US Letter
// page.  The rest of pdftopdf computes page sizes as "x2 - x1" and
// "y2 - y1", so swap the coordinates where needed.  A rectangle without
// width or height cannot be scaled onto the output page.
//

static bool                             // O - `true` if usable, `false` if empty
rect_normalize(pdfio_rect_t *rect)      // IO - Rectangle
{
  double        temp;                   // Swap variable


  if (rect->x1 > rect->x2)
  {
    temp     = rect->x1;
    rect->x1 = rect->x2;
    rect->x2 = temp;
  }

  if (rect->y1 > rect->y2)
  {
    temp     = rect->y1;
    rect->y1 = rect->y2;
    rect->y2 = temp;
  }

  return (rect->x2 > rect->x1 && rect->y2 > rect->y1);
}

//
// 'page_get_rect()' - Look up an inheritable rectangle attribute ("MediaBox"
//                     or "CropBox") for a page.
//
// Page attributes may be inherited from ancestor /Pages nodes (ISO 32000-1
// section 7.7.3.4), so walk up the /Parent chain.  Also resolve an indirect
// reference to the rectangle array, which pdfioDictGetRect() does not do.
// The rectangle is returned normalized (see rect_normalize()); an empty one
// is skipped as if it were not there, so that the caller falls back to the
// next box or to the output page size.
//

static bool                             // O - `true` if found, `false` otherwise
page_get_rect(pdfio_obj_t  *page,       // I - Page object
              const char   *key,        // I - Key ("MediaBox" or "CropBox")
              pdfio_rect_t *rect)       // O - Rectangle
{
  pdfio_obj_t   *obj = page;            // Current page/pages node
  pdfio_dict_t  *dict;                  // Current dictionary
  pdfio_obj_t   *ref;                   // Indirect rectangle array object
  pdfio_array_t *array;                 // Rectangle array
  int           depth;                  // Loop guard against cyclic /Parent


  for (depth = 0; obj && depth < 64; depth ++)
  {
    if ((dict = pdfioObjGetDict(obj)) == NULL)
      break;

    if (pdfioDictGetRect(dict, key, rect) && rect_normalize(rect))
      return (true);

    if ((ref = pdfioDictGetObj(dict, key)) != NULL && (array = pdfioObjGetArray(ref)) != NULL && pdfioArrayGetSize(array) == 4)
    {
      rect->x1 = pdfioArrayGetNumber(array, 0);
      rect->y1 = pdfioArrayGetNumber(array, 1);
      rect->x2 = pdfioArrayGetNumber(array, 2);
      rect->y2 = pdfioArrayGetNumber(array, 3);
      if (rect_normalize(rect))
        return (true);
    }

    obj = pdfioDictGetObj(dict, "Parent");
  }

  memset(rect, 0, sizeof(pdfio_rect_t));
  return (false);
}

//
// 'page_larger_than_media()' - Is a page too large for the output media?
//
// This uses 2% of tolerance and checks both orientations, like the
// QPDF-based pdftopdf filter of libcupsfilters 2.1.x did for the
// "print-scaling=auto"/"auto-fit" decision...
//

static bool				// O - `true` if the page is too large
page_larger_than_media(
    pdfio_obj_t  *page,			// I - Page object or NULL
    pdfio_rect_t *media)		// I - Output media box
{
  pdfio_rect_t	rect;			// Page rectangle
  double	w, h;			// Page dimensions, 2% tolerance


  if (!page)
    return (false);

  if (!page_get_rect(page, "CropBox", &rect) &&
      !page_get_rect(page, "MediaBox", &rect))
    return (false);

  w = (rect.x2 - rect.x1) * 100.0 / 102.0;
  h = (rect.y2 - rect.y1) * 100.0 / 102.0;

  return ((w > (media->x2 - media->x1) || h > (media->y2 - media->y1)) &&
	  (h > (media->x2 - media->x1) || w > (media->y2 - media->y1)));
}


//
// 'closer_size()' - Remember a size if it is closer to the page size than
//                   the closest one so far.  A size listed in both
//                   orientations counts in the one of the page.
//

static void
closer_size(int size_width,		// I  - Size width, 1/2540"
            int size_length,		// I  - Size length, 1/2540"
            int width,			// I  - Page width, short side
            int length,			// I  - Page length, long side
            bool page_landscape,	// I  - Landscape page?
            int *best_dist,		// IO - Distance of the closest size
            int *best_width,		// IO - Closest size, short side
            int *best_length,		// IO - Closest size, long side
            bool *best_landscape)	// IO - Closest size wider than high?
{
  int	dist;				// Distance to the page size
  bool	landscape = size_width > size_length;
					// Size wider than high?


  if (landscape)
  {
    dist        = size_width;
    size_width  = size_length;
    size_length = dist;
  }

  if (size_width <= 0)
    return;

  dist = abs(size_width - width) + abs(size_length - length);
  if (dist < *best_dist || (dist == *best_dist && landscape == page_landscape))
  {
    *best_dist      = dist;
    *best_width     = size_width;
    *best_length    = size_length;
    *best_landscape = landscape;
  }
}


//
// 'page_media_for_printer()' - Pick the output media for a page when no
//                              page size is requested: the page's own
//                              size if the printer has it, otherwise the
//                              closest size it has, in the orientation in
//                              which the printer lists it.  The paper
//                              loaded in the printer counts, the supported
//                              sizes only if the printer does not report
//                              its loaded paper.
//

static bool				// O - `true` if the media got replaced
page_media_for_printer(
    ipp_t        *printer_attrs,	// I  - Printer attributes or NULL
    pdfio_rect_t *media)		// IO - Page size in, output media out
{
  bool		landscape,		// Landscape page?
		custom_landscape,	// Custom size wider than high?
		best_landscape = false;	// Closest size wider than high?
  double	tmp;			// Swapping var
  int		width,			// Page width, short side, 1/2540"
		length,			// Page length, long side, 1/2540"
		found_width,		// Supported size found by search
		found_length,
		best_dist = INT_MAX,	// Distance of the closest size
		best_width = 0,		// Closest size
		best_length = 0;
  int		i,			// Looping var
		count;			// Number of values
  ipp_attribute_t *attr,		// "media-col-ready"/"media-ready"
		*x_dim,			// "x-dimension"
		*y_dim;			// "y-dimension"
  ipp_t		*media_size;		// "media-size" collection
  pwg_media_t	*pwg;			// PWG media size
  cups_array_t	*sizes = NULL;		// Sizes the printer lists
  cf_size_t	*size;			// Current size


  if (!printer_attrs)
    return (false);

  landscape = (media->x2 - media->x1) > (media->y2 - media->y1);
  width     = (int)((landscape ? media->y2 - media->y1 : media->x2 - media->x1) * 2540.0 / 72.0 + 0.5);
  length    = (int)((landscape ? media->x2 - media->x1 : media->y2 - media->y1) * 2540.0 / 72.0 + 0.5);

  if ((attr = ippFindAttribute(printer_attrs, "media-col-ready", IPP_TAG_BEGIN_COLLECTION)) != NULL)
  {
    for (i = 0, count = ippGetCount(attr); i < count; i ++)
    {
      media_size = ippGetCollection(ippFindAttribute(ippGetCollection(attr, i), "media-size", IPP_TAG_BEGIN_COLLECTION), 0);
      x_dim      = ippFindAttribute(media_size, "x-dimension", IPP_TAG_INTEGER);
      y_dim      = ippFindAttribute(media_size, "y-dimension", IPP_TAG_INTEGER);
      if (x_dim && y_dim)
	closer_size(ippGetInteger(x_dim, 0), ippGetInteger(y_dim, 0), width, length, landscape, &best_dist, &best_width, &best_length, &best_landscape);
    }
  }

  if ((attr = ippFindAttribute(printer_attrs, "media-ready", IPP_TAG_ZERO)) != NULL)
  {
    for (i = 0, count = ippGetCount(attr); i < count; i ++)
      if ((pwg = pwgMediaForPWG(ippGetString(attr, i, NULL))) != NULL)
	closer_size(pwg->width, pwg->length, width, length, landscape, &best_dist, &best_width, &best_length, &best_landscape);
  }

  if (best_dist == INT_MAX)
  {
    cfGenerateSizes(printer_attrs, CF_GEN_SIZES_DEFAULT, &sizes, NULL,
		    NULL, NULL, NULL, NULL, NULL, NULL,
		    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);

    for (size = (cf_size_t *)cupsArrayGetFirst(sizes); size; size = (cf_size_t *)cupsArrayGetNext(sizes))
      closer_size(size->width, size->length, width, length, landscape, &best_dist, &best_width, &best_length, &best_landscape);

    cupsArrayDelete(sizes);

    // Not listed, it can still be a custom size, as it is or turned...
    for (i = 0, custom_landscape = landscape;
	 i < 2 && (abs(best_width - width) >= 70 || abs(best_length - length) >= 70);
	 i ++, custom_landscape = !custom_landscape)
    {
      found_width  = custom_landscape ? length : width;
      found_length = custom_landscape ? width : length;
      cfGenerateSizes(printer_attrs, CF_GEN_SIZES_SEARCH, NULL, NULL,
		      &found_width, &found_length, NULL, NULL, NULL, NULL,
		      NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
      if (found_width > 0 && found_length > 0)
      {
	best_dist      = 0;
	best_width     = width;
	best_length    = length;
	best_landscape = custom_landscape;
      }
    }
  }

  if (best_dist == INT_MAX)
    return (false);

  // A page within 2pt of a size counts as that size...
  if (abs(best_width - width) < 70 && abs(best_length - length) < 70)
  {
    if (best_landscape == landscape)
      return (false);

    tmp       = media->x2;
    media->x2 = media->y2;
    media->y2 = tmp;
    return (true);
  }

  media->x1 = 0.0;
  media->y1 = 0.0;
  media->x2 = (best_landscape ? best_length : best_width) * 72.0 / 2540.0;
  media->y2 = (best_landscape ? best_width : best_length) * 72.0 / 2540.0;

  return (true);
}


//
// 'page_get_rotate()' - Look up the inheritable /Rotate attribute for a page,
//                       walking up the /Parent chain.
//

static int                              // O - Rotation in degrees (0 if unset)
page_get_rotate(pdfio_obj_t *page)      // I - Page object
{
  pdfio_obj_t   *obj = page;            // Current page/pages node
  pdfio_dict_t  *dict;                  // Current dictionary
  int           depth;                  // Loop guard against cyclic /Parent


  for (depth = 0; obj && depth < 64; depth ++)
  {
    if ((dict = pdfioObjGetDict(obj)) == NULL)
      break;

    if (pdfioDictGetType(dict, "Rotate") == PDFIO_VALTYPE_NUMBER)
      return ((int)pdfioDictGetNumber(dict, "Rotate"));

    obj = pdfioDictGetObj(dict, "Parent");
  }

  return (0);
}


//
// 'page_get_resources()' - Look up the inheritable /Resources dictionary for
//                          a page, walking up the /Parent chain.
//

static pdfio_dict_t *                   // O - Resources dictionary or NULL
page_get_resources(pdfio_obj_t *page)   // I - Page object
{
  pdfio_obj_t   *obj = page;            // Current page/pages node
  pdfio_obj_t   *resobj;                // Indirect Resources object
  pdfio_dict_t  *dict,                  // Current dictionary
                *resdict;               // Resources dictionary
  int           depth;                  // Loop guard against cyclic /Parent


  for (depth = 0; obj && depth < 64; depth ++)
  {
    if ((dict = pdfioObjGetDict(obj)) == NULL)
      break;

    if ((resdict = pdfioDictGetDict(dict, "Resources")) != NULL)
      return (resdict);

    if ((resobj = pdfioDictGetObj(dict, "Resources")) != NULL &&
        (resdict = pdfioObjGetDict(resobj)) != NULL)
      return (resdict);

    obj = pdfioDictGetObj(dict, "Parent");
  }

  return (NULL);
}


//
// 'page_is_landscape()' - Is a page visually landscape, taking its own
//                         /Rotate into account?  A landscape page stored
//                         with a portrait MediaBox and /Rotate 90 is
//                         landscape for this purpose.
//

static bool                             // O - true when wider than tall
page_is_landscape(pdfio_obj_t *page)    // I - Page object or NULL
{
  pdfio_rect_t  rect;                   // Page rectangle
  double        w, h;                   // Page dimensions
  int           rot;                    // Page /Rotate


  if (!page)
    return (false);

  if (!page_get_rect(page, "CropBox", &rect) &&
      !page_get_rect(page, "MediaBox", &rect))
    return (false);

  w = rect.x2 - rect.x1;
  h = rect.y2 - rect.y1;
  rot = ((page_get_rotate(page) % 360) + 360) % 360;
  if (rot == 90 || rot == 270)
  {
    double t = w;
    w = h;
    h = t;
  }

  return (w > h);
}


//
// 'page_media()' - Get the output media for an input page.
//

static pdfio_rect_t			// O - Media box of the sheet
page_media(xform_prepare_t *p,		// I - Preparation data
	   ipp_t	   *printer_attrs,// I - Printer attributes or NULL
	   pdfio_obj_t	   *page)	// I - Input page or NULL
{
  pdfio_rect_t	media = p->media,	// Media box
		rect;			// Page rectangle
  double	tmp;			// Swapping var


  if (p->options->pagesize_requested || p->num_layout != 1 || !page ||
      (!page_get_rect(page, "CropBox", &rect) &&
       !page_get_rect(page, "MediaBox", &rect)))
    return (media);

  media.x1 = 0.0;
  media.y1 = 0.0;
  media.x2 = rect.x2 - rect.x1;
  media.y2 = rect.y2 - rect.y1;

  if (page_is_landscape(page) != (media.x2 > media.y2))
  {
    // The page's own /Rotate turns it...
    tmp      = media.x2;
    media.x2 = media.y2;
    media.y2 = tmp;
  }

  if (page_media_for_printer(printer_attrs, &media) && p->logfunc)
    p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Putting a page of %.0fx%.0f on a sheet of %.0fx%.0f.", rect.x2 - rect.x1, rect.y2 - rect.y1, media.x2, media.y2);

  return (media);
}


//
// 'same_size()' - Are two rectangles equally large, with 2pt of tolerance?
//

static bool				// O - `true` if they have the same size
same_size(pdfio_rect_t *a,		// I - First rectangle
	  pdfio_rect_t *b)		// I - Second rectangle
{
  return (fabs((a->x2 - a->x1) - (b->x2 - b->x1)) < 2.0 &&
	  fabs((a->y2 - a->y1) - (b->y2 - b->y1)) < 2.0);
}


//
// 'set_page_margins()' - Apply explicit "page-left", "page-right",
//                        "page-bottom", "page-top" margins (in points),
//                        mapped according to orientation-requested, unless
//                        overridden by "media-*-margin".
//

static void
set_page_margins(
    cf_filter_options_t *options,	// I  - IPP options
    int                 num_job_options,// I  - Number of job options
    cups_option_t       *job_options,	// I  - Job options and attributes
    pdfio_rect_t        *media,		// I  - Media box
    pdfio_rect_t        *crop)		// IO - Area inside the margins
{
  int	orient;				// Sides to set for "page-left" etc.


  switch (options->orientation_requested)
  {
    case CF_FILTER_ORIENT_LANDSCAPE :         orient = 1; break;
    case CF_FILTER_ORIENT_REVERSE_PORTRAIT :  orient = 2; break;
    case CF_FILTER_ORIENT_REVERSE_LANDSCAPE : orient = 3; break;
    default :                                 orient = 0; break;
  }

  if (options->page_left >= 0 &&
      !cupsGetOption("media-left-margin", num_job_options, job_options))
  {
    switch (orient)
    {
      case 0 : crop->x1 = options->page_left; break;
      case 1 : crop->y1 = options->page_left; break;
      case 2 : crop->x2 = media->x2 - options->page_left; break;
      case 3 : crop->y2 = media->y2 - options->page_left; break;
    }
  }
  if (options->page_right >= 0 &&
      !cupsGetOption("media-right-margin", num_job_options, job_options))
  {
    switch (orient)
    {
      case 0 : crop->x2 = media->x2 - options->page_right; break;
      case 1 : crop->y2 = media->y2 - options->page_right; break;
      case 2 : crop->x1 = options->page_right; break;
      case 3 : crop->y1 = options->page_right; break;
    }
  }
  if (options->page_bottom >= 0 &&
      !cupsGetOption("media-bottom-margin", num_job_options, job_options))
  {
    switch (orient)
    {
      case 0 : crop->y1 = options->page_bottom; break;
      case 1 : crop->x1 = options->page_bottom; break;
      case 2 : crop->y2 = media->y2 - options->page_bottom; break;
      case 3 : crop->x2 = media->x2 - options->page_bottom; break;
    }
  }
  if (options->page_top >= 0 &&
      !cupsGetOption("media-top-margin", num_job_options, job_options))
  {
    switch (orient)
    {
      case 0 : crop->y2 = media->y2 - options->page_top; break;
      case 1 : crop->x2 = media->x2 - options->page_top; break;
      case 2 : crop->y1 = options->page_top; break;
      case 3 : crop->x1 = options->page_top; break;
    }
  }
}


//
// 'sheet_crop()' - Get the area inside the margins of a sheet.  Each size of
//                  the printer can have its own margins, use the ones of the
//                  default size only if the printer does not list the sheet.
//

static pdfio_rect_t			// O - Area inside the margins
sheet_crop(
    xform_prepare_t *p,			// I - Preparation data
    ipp_t           *printer_attrs,	// I - Printer attributes or NULL
    int             num_job_options,	// I - Number of job options
    cups_option_t   *job_options,	// I - Job options and attributes
    pdfio_rect_t    *media)		// I - Media box of the sheet
{
  pdfio_rect_t	crop = p->crop;		// Area inside the margins
  int		width,			// Sheet size, 1/2540"
		length,
		left = -1,		// Margins, 1/2540"
		bottom = -1,
		right = -1,
		top = -1;


  crop.x2 += media->x2 - p->media.x2;
  crop.y2 += media->y2 - p->media.y2;

  if (!printer_attrs || same_size(media, &p->media))
    return (crop);

  width  = (int)(media->x2 * 2540.0 / 72.0 + 0.5);
  length = (int)(media->y2 * 2540.0 / 72.0 + 0.5);

  cfGenerateSizes(printer_attrs, CF_GEN_SIZES_SEARCH, NULL, NULL,
		  &width, &length, &left, &bottom, &right, &top,
		  NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);

  if (width > 0 && length > 0)
  {
    crop.x1 = left * 72.0 / 2540.0;
    crop.y1 = bottom * 72.0 / 2540.0;
    crop.x2 = media->x2 - right * 72.0 / 2540.0;
    crop.y2 = media->y2 - top * 72.0 / 2540.0;

    set_page_margins(p->options, num_job_options, job_options, media, &crop);
  }

  return (crop);
}


//
// 'sheet_size_page()' - Get the input page which decides about the size of an
//                       output page.  For a blank page this is the page on
//                       the other side of the sheet, or the last page before
//                       if that side is blank, too.
//

static pdfio_obj_t *			// O - Input page or NULL
sheet_size_page(
    xform_prepare_t *p,			// I - Preparation data
    xform_page_t    *outpage)		// I - Output page
{
  size_t	i = (size_t)(outpage - p->outpages),
					// Index of the output page
		other = i ^ 1;		// Other side of the sheet


  if (!outpage->input[0] && other < p->num_outpages &&
      p->outpages[other].input[0])
    return (p->outpages[other].input[0]);

  while (i > 0 && !p->outpages[i].input[0])
    i --;

  return (p->outpages[i].input[0]);
}


//
// 'turn_matches_page()' - Can a requested orientation turn be done by
//                         turning the sheet (turned MediaBox plus
//                         /Rotate)?  That only works when the input page
//                         already has the turned orientation; otherwise
//                         the content would stick out of the sheet and
//                         get clipped, and it has to be rotated into the
//                         portrait sheet instead.
//

static bool                             // O - true when /Rotate can do the turn
turn_matches_page(int          out_rotate,// I - Requested /Rotate (90/180/270)
                  pdfio_obj_t *page)      // I - Input page or NULL
{
  bool  input_landscape = page_is_landscape(page);
					// Input page orientation


  if (out_rotate == 180)
    return (!input_landscape);

  return (input_landscape);
}


//
// 'page_larger_turned()' - Is a page too large for the output media once
//                          a requested orientation turn is applied to
//                          the content?  Unlike page_larger_than_media()
//                          the turned footprint is compared in its own
//                          orientation only, as the content cannot fit
//                          the other way anymore.
//

static bool				// O - `true` if the turned page is too large
page_larger_turned(
    int          out_rotate,		// I - Requested /Rotate (90/180/270)
    pdfio_obj_t  *page,			// I - Page object or NULL
    pdfio_rect_t *media)		// I - Output media box
{
  pdfio_rect_t	rect;			// Page rectangle
  double	w, h,			// Page dimensions, 2% tolerance
		tmp;			// Swapper
  int		rot;			// Page /Rotate


  if (!page)
    return (false);

  if (!page_get_rect(page, "CropBox", &rect) &&
      !page_get_rect(page, "MediaBox", &rect))
    return (false);

  w = (rect.x2 - rect.x1) * 100.0 / 102.0;
  h = (rect.y2 - rect.y1) * 100.0 / 102.0;

  // Take the page's own /Rotate into account first...
  rot = ((page_get_rotate(page) % 360) + 360) % 360;
  if (rot == 90 || rot == 270)
  {
    tmp = w;
    w   = h;
    h   = tmp;
  }

  // ...and then the requested quarter turn of the content.
  if (out_rotate == 90 || out_rotate == 270)
  {
    tmp = w;
    w   = h;
    h   = tmp;
  }

  return (w > (media->x2 - media->x1) || h > (media->y2 - media->y1));
}


//
// 'page_fills_sheet()' - Does a page have the size of its sheet, in either
//                        orientation?
//

static bool				// O - `true` if the page has this size
page_fills_sheet(
    pdfio_obj_t  *page,			// I - Input page
    pdfio_rect_t *media)		// I - Output media box
{
  pdfio_rect_t	rect,			// Page rectangle
		turned = { media->y1, media->x1, media->y2, media->x2 };
					// Output media box, turned


  return ((page_get_rect(page, "CropBox", &rect) ||
	   page_get_rect(page, "MediaBox", &rect)) &&
	  (same_size(&rect, media) || same_size(&rect, &turned)));
}


//
// 'page_across_sheet()' - Does a requested landscape orientation put a
//                         portrait page across a portrait sheet?
//

static bool				// O - `true` if the page lies across the sheet
page_across_sheet(
    xform_prepare_t *p,			// I - Preparation data
    pdfio_obj_t     *page,		// I - Input page or NULL
    pdfio_rect_t    *media)		// I - Output media box
{
  return (page && p->num_layout == 1 &&
	  (p->out_rotate == 90 || p->out_rotate == 270) &&
	  !page_is_landscape(page) &&
	  media->x2 - media->x1 < media->y2 - media->y1);
}


//
// 'keep_page_upright()' - Would a page across the sheet get cut off as the
//                         job does not allow scaling?
//

static bool				// O - `true` if the content should not be turned
keep_page_upright(
    xform_prepare_t *p,			// I - Preparation data
    pdfio_obj_t     *page,		// I - Input page or NULL
    pdfio_rect_t    *media)		// I - Output media box
{
  return (p->options->print_scaling == CF_FILTER_SCALING_NONE &&
	  page_across_sheet(p, page, media) &&
	  page_larger_turned(p->out_rotate, page, media));
}


//
// 'prepare_log()' - Log an informational or error message while preparing
//                   documents for printing.
//

static void
prepare_log(xform_prepare_t *p,         // I - Preparation data
            bool            error,      // I - `true` for error, `false` for info
            const char      *message,   // I - Printf-style message string
            ...)                        // I - Addition arguments as needed
{
  va_list       ap;                     // Argument pointer
  char          buffer[1024];           // Output buffer


  va_start(ap, message);
  vsnprintf(buffer + 1, sizeof(buffer) - 1, message, ap);
  va_end(ap);

  buffer[0] = error ? 'E' : 'I';

  cupsArrayAdd(p->errors, buffer);
  if (error)
    p->has_errors = true;

  /*
  if (error)
    fprintf(stderr, _("%s: %s"), Prefix, buffer + 1);
  else
    fprintf(stderr, "INFO: %s\n", buffer + 1);
    */
}

//
// 'is_true()' - Is an option value "true", "on", or "yes"?
//

static bool				// O - `true` if set
is_true(const char *value)		// I - Option value
{
  return (!strcasecmp(value, "true") || !strcasecmp(value, "on") ||
	  !strcasecmp(value, "yes"));
}


//
// 'get_device_copies()' - Get the number of copies to leave to the printer.
//
// libppd tells the "hardware-copies" and "hardware-collate" options
// whether the printer makes and collates copies, otherwise PDF printers are
// assumed to make and collate the copies themselves and raster drivers to
// need software copies.  Copies left to the printer are passed on to the
// following filters with the "%%PDFTOPDFNumCopies" comment.
//

static int
get_device_copies(
    cf_filter_data_t    *data,		        // I - Filter data
    cf_filter_options_t *options,	        // I - Filter options
    int                 num_job_options,  // I - Number of job options
    cups_option_t       *job_options,	    // I - Job options and attributes
    bool                *device_collate)  // O - Does the printer collate?
{
  const char	*val;			// Option value
  bool		hw_copies,		// Does the printer make copies?
      		hw_collate;		// Does the printer collate copies?

  *device_collate = false;

  if ((val = cupsGetOption("hardware-copies", num_job_options,
			   job_options)) != NULL)
    hw_copies = is_true(val);
  else
    hw_copies = (data->final_content_type &&
		 (strcasestr(data->final_content_type, "/pdf") ||
		  strcasestr(data->final_content_type, "/vnd.cups-pdf")));

  if ((val = cupsGetOption("hardware-collate", num_job_options, job_options)) != NULL)
    hw_collate = is_true(val);
  else
    hw_collate = (data->final_content_type &&
		  (strcasestr(data->final_content_type, "/pdf") ||
		   strcasestr(data->final_content_type, "/vnd.cups-pdf") ||
		   strcasestr(data->final_content_type, "/pwg-raster") ||
		   strcasestr(data->final_content_type, "/urf") ||
		   strcasestr(data->final_content_type, "/PCLm")));

  // The printer can only be left collating if it is able to, otherwise
  // the copies have to be collated in software
  if (options->copies > 1 && hw_copies && (hw_collate || !options->collate))
  {
    *device_collate = options->collate;
    return (options->copies);
  }

  return (1);
}


//
// 'page_logging_wanted()' - Do we have to log the pages in page_log?
//
// CUPS expects the last filter to log the pages, but drivers which do not
// know the number of pages leave this to pdftopdf.  libppd tells this with
// the "pdf-filter-page-logging" option, otherwise we log the pages when we
// are the last filter, for PDF and PWG Raster output.
//

static bool
page_logging_wanted(
    cf_filter_data_t *data,		// I - Filter data
    int              num_job_options,	// I - Number of job options
    cups_option_t    *job_options)	// I - Job options and attributes
{
  const char	*val;			// Option value


  if ((val = cupsGetOption("pdf-filter-page-logging", num_job_options,
			   job_options)) != NULL)
  {
    if (is_true(val))
      return (true);
    else if (!strcasecmp(val, "false") || !strcasecmp(val, "off") ||
	     !strcasecmp(val, "no"))
      return (false);
  }

  return (data->final_content_type &&
	  (strcasestr(data->final_content_type, "/pdf") ||
	   strcasestr(data->final_content_type, "/vnd.cups-pdf") ||
	   strcasestr(data->final_content_type, "/pwg-raster")));
}


//
// 'write_all()' - Write a buffer completely to a file descriptor.
//

static int				// O - 0 on success, -1 on failure
write_all(int        fd,		// I - File descriptor
	  const char *buffer,		// I - Buffer
	  size_t     length)		// I - Number of bytes
{
  ssize_t	bytes;			// Bytes written


  while (length > 0)
  {
    if ((bytes = write(fd, buffer, length)) < 0)
      return (-1);

    buffer += bytes;
    length -= (size_t)bytes;
  }

  return (0);
}


//
// 'pdfio_output_cb()' - Write the PDFio output to the temporary file.
//

static ssize_t				// O - Bytes written or -1 on error
pdfio_output_cb(void       *ctx,	// I - File descriptor
		const void *data,	// I - Data to write
		size_t     datalen)	// I - Number of bytes
{
  if (write_all(*((int *)ctx), data, datalen))
    return (-1);

  return ((ssize_t)datalen);
}


//
// 'pdfio_error_cb()' - Log an error from the PDFio library.
//

static bool                             // O - `true` for warnings, `false` for errors
pdfio_error_cb(pdfio_file_t *pdf,       // I - PDF file (unused)
               const char   *message,   // I - Error message
               void         *cb_data)   // I - Preparation data
{
  xform_prepare_t       *p = (xform_prepare_t *)cb_data;
                                        // Preparation data
  bool                  warning = !strncmp(message, "WARNING:", 8);
                                        // Recoverable PDFio warning?


  if (p->logfunc)
    p->logfunc(p->logdata, warning ? CF_LOGLEVEL_WARN : CF_LOGLEVEL_ERROR,
               "cfFilterPDFToPDF: %s", message);

  if (pdf != p->pdf)
    prepare_log(p, !warning, "Input Document %d: %s", p->document, message);
  else
    prepare_log(p, !warning, "Output Document: %s", message);

  return (warning);
}

//
// 'resource_dict_cb()' - Merge resource dictionaries from multiple input pages.
//
// This function detects resource conflicts and maps conflicting names as
// needed.
//

static bool
resource_dict_cb(
    pdfio_dict_t *dict,			// I - Dictionary
    const char   *key,			// I - Dictionary key
    xform_page_t *outpage)		// I - Output page
{
  pdfio_array_t	*arrayval;		// Array value
  pdfio_dict_t	*dictval;		// Dictionary value
  const char	*nameval,		// Name value
		*curname;		// Current name value
  pdfio_obj_t	*objval;		// Object value
  char		mapname[256];		// Mapped resource name


  if (outpage->logfunc)
    outpage->logfunc(outpage->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: resource_dict_cb(dict=%p, key=\"%s\", outpage=%p)", (void *)dict, key, (void *)outpage);

  snprintf(mapname, sizeof(mapname), "%c%s", (int)('a' + outpage->layout), key);

  switch (pdfioDictGetType(dict, key))
  {
    case PDFIO_VALTYPE_ARRAY : // Array
        arrayval = pdfioDictGetArray(dict, key);
        if (pdfioDictGetArray(outpage->restype, key))
        {
	  if (!outpage->resmap[outpage->layout])
	    outpage->resmap[outpage->layout] = pdfioDictCreate(outpage->pdf);

	  pdfioDictSetName(outpage->resmap[outpage->layout], pdfioStringCreate(outpage->pdf, key), pdfioStringCreate(outpage->pdf, mapname));
	  key = mapname;
	}

        if (!pdfioDictSetArray(outpage->restype, pdfioStringCreate(outpage->pdf, key), pdfioArrayCopy(outpage->pdf, arrayval)))
          outpage->copy_failed = true;
        break;

    case PDFIO_VALTYPE_DICT : // Dictionary
        dictval = pdfioDictGetDict(dict, key);
        if (pdfioDictGetDict(outpage->restype, key))
        {
	  if (!outpage->resmap[outpage->layout])
	    outpage->resmap[outpage->layout] = pdfioDictCreate(outpage->pdf);

	  pdfioDictSetName(outpage->resmap[outpage->layout], pdfioStringCreate(outpage->pdf, key), pdfioStringCreate(outpage->pdf, mapname));
	  key = mapname;
	}

        if (!pdfioDictSetDict(outpage->restype, pdfioStringCreate(outpage->pdf, key), pdfioDictCopy(outpage->pdf, dictval)))
          outpage->copy_failed = true;
        break;

    case PDFIO_VALTYPE_NAME : // Name
        nameval = pdfioDictGetName(dict, key);

        // Flattened pages without own defaults have the device color spaces,
        // which must not replace the default color space of another page...
        if (!strncmp(key, "Default", 7) && pdfioDictGetType(outpage->restype, key) != PDFIO_VALTYPE_NONE)
          break;

        if ((curname = pdfioDictGetName(outpage->restype, key)) != NULL)
        {
          if (!strcmp(nameval, curname))
            break;

	  if (!outpage->resmap[outpage->layout])
	    outpage->resmap[outpage->layout] = pdfioDictCreate(outpage->pdf);

	  pdfioDictSetName(outpage->resmap[outpage->layout], pdfioStringCreate(outpage->pdf, key), pdfioStringCreate(outpage->pdf, mapname));
	  key = mapname;
	}

        pdfioDictSetName(outpage->restype, pdfioStringCreate(outpage->pdf, key), pdfioStringCreate(outpage->pdf, nameval));
        break;

    case PDFIO_VALTYPE_INDIRECT : // Object reference
        objval = pdfioDictGetObj(dict, key);
        if (pdfioDictGetObj(outpage->restype, key))
        {
	  if (!outpage->resmap[outpage->layout])
	    outpage->resmap[outpage->layout] = pdfioDictCreate(outpage->pdf);

	  pdfioDictSetName(outpage->resmap[outpage->layout], pdfioStringCreate(outpage->pdf, key), pdfioStringCreate(outpage->pdf, mapname));
	  key = mapname;
	}

        if (!pdfioDictSetObj(outpage->restype, pdfioStringCreate(outpage->pdf, key), pdfioObjCopy(outpage->pdf, objval)))
          outpage->copy_failed = true;
        break;

    default :
        break;
  }

  return (true);
}

typedef struct merge_resources_ctx_s
{
  pdfio_file_t *pdf;
  pdfio_dict_t *dest;
} merge_resources_ctx_t;

static bool
merge_resources_cb(pdfio_dict_t *dict,
		   const char   *key,
		   void         *data)
{
  merge_resources_ctx_t *ctx = (merge_resources_ctx_t *)data;
  const char *dest_key = pdfioStringCreate(ctx->pdf, key);

  if (!dest_key)
    return (false);

  switch (pdfioDictGetType(dict, key))
  {
    case PDFIO_VALTYPE_INDIRECT :
    {
      pdfio_obj_t *obj = pdfioDictGetObj(dict, key);
      if (obj)
      {
	pdfio_dict_t *src_sub = pdfioObjGetDict(obj);
	pdfio_dict_t *dst_sub = pdfioDictGetDict(ctx->dest, key);
	if (src_sub && dst_sub)
	{
	  merge_resources_ctx_t sub_ctx = { ctx->pdf, dst_sub };
	  pdfioDictIterateKeys(src_sub, merge_resources_cb, &sub_ctx);
	}
	else if (pdfioDictGetType(ctx->dest, key) == PDFIO_VALTYPE_NONE)
	{
	  pdfio_obj_t *copied = pdfioObjCopy(ctx->pdf, obj);
	  if (copied)
	    pdfioDictSetObj(ctx->dest, dest_key, copied);
	}
      }
      break;
    }

    case PDFIO_VALTYPE_DICT :
    {
      pdfio_dict_t *src_sub = pdfioDictGetDict(dict, key);
      pdfio_dict_t *dst_sub = pdfioDictGetDict(ctx->dest, key);
      if (src_sub && dst_sub)
      {
	merge_resources_ctx_t sub_ctx = { ctx->pdf, dst_sub };
	pdfioDictIterateKeys(src_sub, merge_resources_cb, &sub_ctx);
      }
      else if (src_sub && !dst_sub)
      {
	pdfio_dict_t *copied = pdfioDictCopy(ctx->pdf, src_sub);
	if (copied)
	  pdfioDictSetDict(ctx->dest, dest_key, copied);
      }
      break;
    }

    case PDFIO_VALTYPE_ARRAY :
    {
      if (pdfioDictGetType(ctx->dest, key) == PDFIO_VALTYPE_NONE)
      {
	pdfio_array_t *arr = pdfioDictGetArray(dict, key);
	pdfio_array_t *copied = arr ? pdfioArrayCopy(ctx->pdf, arr) : NULL;
	if (copied)
	  pdfioDictSetArray(ctx->dest, dest_key, copied);
      }
      break;
    }

    case PDFIO_VALTYPE_NAME :
    {
      if (pdfioDictGetType(ctx->dest, key) == PDFIO_VALTYPE_NONE)
      {
	const char *val = pdfioDictGetName(dict, key);
	if (val)
	  pdfioDictSetName(ctx->dest, dest_key, pdfioStringCreate(ctx->pdf, val));
      }
      break;
    }

    default :
      break;
  }

  return (true); // Continue iteration
}


//
// 'page_dict_cb()' - Merge page dictionaries from multiple input pages.
//
// This function detects resource conflicts and maps conflicting names as
// needed.
//

static bool				// O - `true` to continue, `false` to stop
page_dict_cb(pdfio_dict_t *dict,	// I - Dictionary
             const char   *key,		// I - Dictionary key
             xform_page_t *outpage)	// I - Output page
{
  pdfio_array_t	*arrayres;		// Array resource
  pdfio_array_t	*arrayval = NULL;	// Array value
  pdfio_dict_t	*dictval = NULL;	// Dictionary value
  pdfio_obj_t	*objval;		// Object value


  if (outpage->logfunc)
    outpage->logfunc(outpage->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: page_dict_cb(dict=%p, key=\"%s\", outpage=%p), type=%d", (void *)dict, key, (void *)outpage, pdfioDictGetType(dict, key));

  if (strcmp(key, "ColorSpace") && strcmp(key, "ExtGState") && strcmp(key, "Font") && strcmp(key, "Pattern") && strcmp(key, "ProcSet") && strcmp(key, "Properties") && strcmp(key, "Shading") && strcmp(key, "XObject"))
    return (true);

  switch (pdfioDictGetType(dict, key))
  {
    case PDFIO_VALTYPE_ARRAY : // Array resource
        arrayval = pdfioDictGetArray(dict, key);
        break;

    case PDFIO_VALTYPE_DICT : // Dictionary resource
        dictval = pdfioDictGetDict(dict, key);
        break;

    case PDFIO_VALTYPE_INDIRECT : // Object reference to dictionary
        objval   = pdfioDictGetObj(dict, key);
        arrayval = pdfioObjGetArray(objval);
        dictval  = pdfioObjGetDict(objval);

        if (outpage->logfunc)
          outpage->logfunc(outpage->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: page_dict_cb: objval=%p(%u), arrayval=%p, dictval=%p", (void *)objval, (unsigned)pdfioObjGetNumber(objval), (void *)arrayval, (void *)dictval);
        break;

    default :
        break;
  }

  if (arrayval)
  {
    // Copy/merge an array resource...
    if ((arrayres = pdfioDictGetArray(outpage->resdict, key)) == NULL)
    {
      // Copy array
      if (!pdfioDictSetArray(outpage->resdict, pdfioStringCreate(outpage->pdf, key), pdfioArrayCopy(outpage->pdf, arrayval)))
        outpage->copy_failed = true;
    }
    else if (!strcmp(key, "ProcSet"))
    {
      // Merge ProcSet array
      size_t		i, j,		// Looping var
			ic, jc;		// Counts
      const char	*iv, *jv;	// Values

      for (i = 0, ic = pdfioArrayGetSize(arrayval); i < ic; i ++)
      {
	if ((iv = pdfioArrayGetName(arrayval, i)) == NULL)
	  continue;

	for (j = 0, jc = pdfioArrayGetSize(arrayres); j < jc; j ++)
	{
	  if ((jv = pdfioArrayGetName(arrayres, j)) == NULL)
	    continue;

	  if (!strcmp(iv, jv))
	    break;
	}

	if (j >= jc)
	  pdfioArrayAppendName(arrayres, pdfioStringCreate(outpage->pdf, iv));
      }
    }
  }
  else if (dictval)
  {
    // Copy/merge dictionary...
    if ((outpage->restype = pdfioDictGetDict(outpage->resdict, key)) == NULL)
    {
      outpage->restype = pdfioDictCreate(outpage->pdf);
      if (!outpage->restype ||
          !pdfioDictSetDict(outpage->resdict, pdfioStringCreate(outpage->pdf, key), outpage->restype))
      {
        outpage->copy_failed = true;
        return (false);
      }
    }
    pdfioDictIterateKeys(dictval, (pdfio_dict_cb_t)resource_dict_cb, outpage);
  }

  return (true);
}

//
// 'page_ext_dict_cb()' - Merge page dictionaries from multiple input pages.
//
// This function detects resource conflicts and maps conflicting names as
// needed.
//

static bool				// O - `true` to continue, `false` to stop
page_ext_dict_cb(pdfio_dict_t *dict,	// I - Dictionary
             const char   *key,		// I - Dictionary key
             xform_page_ext_t *outpage)	// I - Output page
{
  pdfio_array_t	*arrayres;		// Array resource
  pdfio_array_t	*arrayval = NULL;	// Array value
  pdfio_dict_t	*dictval = NULL;	// Dictionary value
  pdfio_obj_t	*objval;		// Object value


  if (outpage->logfunc)
    outpage->logfunc(outpage->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: page_ext_dict_cb(dict=%p, key=\"%s\", outpage=%p), type=%d", (void *)dict, key, (void *)outpage, pdfioDictGetType(dict, key));

  if (strcmp(key, "ColorSpace") && strcmp(key, "ExtGState") && strcmp(key, "Font") && strcmp(key, "Pattern") && strcmp(key, "ProcSet") && strcmp(key, "Properties") && strcmp(key, "Shading") && strcmp(key, "XObject"))
    return (true);

  switch (pdfioDictGetType(dict, key))
  {
    case PDFIO_VALTYPE_ARRAY : // Array resource
        arrayval = pdfioDictGetArray(dict, key);
        break;

    case PDFIO_VALTYPE_DICT : // Dictionary resource
        dictval = pdfioDictGetDict(dict, key);
        break;

    case PDFIO_VALTYPE_INDIRECT : // Object reference to dictionary
        objval   = pdfioDictGetObj(dict, key);
        arrayval = pdfioObjGetArray(objval);
        dictval  = pdfioObjGetDict(objval);

        if (outpage->logfunc)
          outpage->logfunc(outpage->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: page_ext_dict_cb: objval=%p(%u), arrayval=%p, dictval=%p", (void *)objval, (unsigned)pdfioObjGetNumber(objval), (void *)arrayval, (void *)dictval);
        break;

    default :
        break;
  }

  if (arrayval)
  {
    // Copy/merge an array resource...
    if ((arrayres = pdfioDictGetArray(outpage->resdict, key)) == NULL)
    {
      // Copy array
      pdfioDictSetArray(outpage->resdict, pdfioStringCreate(outpage->pdf, key), pdfioArrayCopy(outpage->pdf, arrayval));
    }
    else if (!strcmp(key, "ProcSet"))
    {
      // Merge ProcSet array
      size_t		i, j,		// Looping var
			ic, jc;		// Counts
      const char	*iv, *jv;	// Values

      for (i = 0, ic = pdfioArrayGetSize(arrayval); i < ic; i ++)
      {
	if ((iv = pdfioArrayGetName(arrayval, i)) == NULL)
	  continue;

	for (j = 0, jc = pdfioArrayGetSize(arrayres); j < jc; j ++)
	{
	  if ((jv = pdfioArrayGetName(arrayres, j)) == NULL)
	    continue;

	  if (!strcmp(iv, jv))
	    break;
	}

	if (j >= jc)
	  pdfioArrayAppendName(arrayres, pdfioStringCreate(outpage->pdf, iv));
      }
    }
  }
  else if (dictval)
  {
    // Copy/merge dictionary...
    if ((outpage->restype = pdfioDictGetDict(outpage->resdict, key)) == NULL)
      pdfioDictSetDict(outpage->resdict, pdfioStringCreate(outpage->pdf, key), pdfioDictCopy(outpage->pdf, dictval));
    else
      pdfioDictIterateKeys(dictval, (pdfio_dict_cb_t)page_ext_dict_cb, outpage);
  }

  return (true);
}


//
// 'pdfio_password_cb()' - Return the password, if any, for the input document.
//

static const char * // O - Document password
pdfio_password_cb(void       *cb_data,  // I - Document number
                  const char *filename) // I - Filename (unused)
{
  int   document = *((int *)cb_data);   // Document number
  char  name[128];                      // Environment variable name


  (void)filename;

  if (document > 1)
  {
    snprintf(name, sizeof(name), "IPP_DOCUMENT_PASSWORD%d", document);
    return (getenv(name));
  }
  else
  {
    return (getenv("IPP_DOCUMENT_PASSWORD"));
  }
}

//
// 'get_layout_turn()' - Get the turn of the pages in the layout cells.
//
// Pages that don't fit the cell shape are turned 90 degrees counter-clockwise
// and the reverse orientations turn the whole sheet upside down.  Only the
// first page is checked, like for the whole sheet layout.
//

static int				// O - Turn in degrees, counter-clockwise
get_layout_turn(xform_prepare_t *p,	// I - Preparation data
                pdfio_obj_t     *page,	// I - First input page or NULL
                double          width,	// I - Width of the cells
                double          height)	// I - Height of the cells
{
  int		turn = 0;		// Turn of the pages
  pdfio_rect_t	prect;			// Input page rectangle
  double	pwidth,			// Input page width
		pheight;		// Input page height


  if (p->options->orientation_requested == CF_FILTER_ORIENT_REVERSE_LANDSCAPE ||
      p->options->orientation_requested == CF_FILTER_ORIENT_REVERSE_PORTRAIT)
    turn = 180;

  if (page &&
      (page_get_rect(page, "CropBox", &prect) || page_get_rect(page, "MediaBox", &prect)))
  {
    pwidth  = prect.x2 - prect.x1;
    pheight = prect.y2 - prect.y1;
    if (page_get_rotate(page) % 180)
    {
      pwidth  = prect.y2 - prect.y1;
      pheight = prect.x2 - prect.x1;
    }

    if ((pwidth > pheight && width < height) || (pwidth < pheight && width > height))
      turn += 90;
  }

  return (turn);
}


//
// 'prepare_number_up()' - Prepare the layout rectangles based on the number-up and orientation-requested values.
//

static void
prepare_number_up(xform_prepare_t *p,	// I - Preparation data
                  pdfio_obj_t     *page)	// I - First input page or NULL
{
  size_t	i, j,			// Looping vars
		cols,			// Number of columns
		rows,			// Number of rows
		rcols,			// Number of columns as read
		rrows,			// Number of rows as read
		col,			// Column as read
		row;			// Row as read
  pdfio_rect_t	*r;			// Current layout rectangle...
  double	width,			// Width of layout rectangle
		height;			// Height of layout rectangle
  const char	*nul = p->options->number_up_layout;
					// "number-up-layout" value


  if (p->options->booklet == CF_PDFTOPDF_BOOKLET_ON)
  {
    // "imposition-template" = 'booklet' forces 2-up output...
    p->num_layout   = 2;
    p->layout[0]    = p->media;
    p->layout[0].y2 = p->media.y2 / 2.0;
    p->layout[1]    = p->media;
    p->layout[1].y1 = p->media.y2 / 2.0;
    p->layout_turn  = get_layout_turn(p, page, p->media.x2, p->media.y2 / 2.0);

    if (p->layout_turn == 0 || p->layout_turn == 270)
    {
      pdfio_rect_t temp = p->layout[0];	// Swapper

      p->layout[0] = p->layout[1];
      p->layout[1] = temp;
    }

    if (p->options->number_up != 1)
      prepare_log(p, false, "Ignoring \"number-up\" = '%d'.", p->options->number_up);

    return;
  }
  else if (p->options->number_up > XFORM_MAX_LAYOUT)
  {
    // More cells than the layout array holds, print 1-up...
    p->num_layout = 1;

    prepare_log(p, false, "Ignoring \"number-up\" = '%d'.", p->options->number_up);
  }
  else
  {
    p->num_layout = (size_t)p->options->number_up;
  }

  // Figure out the number of rows and columns...
  switch (p->num_layout)
  {
    default : // 1-up, or a count with no grid (5, 7, 11, 13, 14): print 1-up
	if (p->num_layout != 1)
	{
	  p->num_layout = 1;
	  prepare_log(p, false, "Ignoring \"number-up\" = '%d'.", p->options->number_up);
	}
	cols = 1;
	rows = 1;
	break;
    case 2 : // 2-up
        cols = 1;
        rows = 2;
        break;
    case 3 : // 3-up
        cols = 1;
        rows = 3;
        break;
    case 4 : // 4-up
        cols = 2;
        rows = 2;
        break;
    case 6 : // 6-up
        cols = 2;
        rows = 3;
        break;
    case 8 : // 8-up
        cols = 2;
        rows = 4;
        break;
    case 9 : // 9-up
        cols = 3;
        rows = 3;
        break;
    case 10 : // 10-up
        cols = 2;
        rows = 5;
        break;
    case 12 : // 12-up
        cols = 3;
        rows = 4;
        break;
    case 15 : // 15-up
        cols = 3;
        rows = 5;
        break;
    case 16 : // 16-up
        cols = 4;
        rows = 4;
        break;
  }
  
  // Then arrange the page rectangles evenly across the page...
  width  = (p->crop.x2 - p->crop.x1) / cols;
  height = (p->crop.y2 - p->crop.y1) / rows;

  // The sheet is read in the direction in which copy_page() turns the pages...
  p->layout_turn = get_layout_turn(p, page, width, height);

  if (strlen(nul) != 4 || !strstr("lrtb lrbt rltb rlbt tblr tbrl btlr btrl", nul))
  {
    prepare_log(p, false, "Unsupported \"number-up-layout\" = '%s', using 'lrtb'.", nul);
    nul = "lrtb";
  }

  // Columns and rows as seen when reading the pages...
  if (p->layout_turn % 180)
  {
    rcols = rows;
    rrows = cols;
  }
  else
  {
    rcols = cols;
    rrows = rows;
  }

  for (i = 0, r = p->layout; i < p->num_layout; i ++, r ++)
  {
    // Map cell i through "number-up-layout" to cell j in 'lrtb' order...
    if (nul[0] == 'l' || nul[0] == 'r')
    {
      col = i % rcols;
      row = i / rcols;
    }
    else
    {
      col = i / rrows;
      row = i % rrows;
    }

    if (strstr(nul, "rl"))
      col = rcols - 1 - col;
    if (strstr(nul, "bt"))
      row = rrows - 1 - row;

    j = p->num_layout == cols * rows ? row * rcols + col : i;

    switch (p->layout_turn)
    {
      default : // Not turned...
          r->x1 = p->crop.x1 + width * (j % cols);
          r->y1 = p->crop.y1 + height * (rows - 1 - j / cols);
          break;

      case 90 : // Counter-clockwise
          r->x1 = p->crop.x1 + width * (j / rows);
          r->y1 = p->crop.y1 + height * (j % rows);
          break;

      case 180 : // Upside down
          r->x1 = p->crop.x1 + width * (cols - 1 - (j % cols));
          r->y1 = p->crop.y1 + height * (j / cols);
          break;

      case 270 : // Clockwise
          r->x1 = p->crop.x1 + width * (cols - 1 - j / rows);
          r->y1 = p->crop.y1 + height * (rows - 1 - (j % rows));
          break;
    }

    r->x2 = r->x1 + width;
    r->y2 = r->y1 + height;
  }
}

//
// 'select_outpages()' - Apply "page-ranges" and "page-set" to the output
//                       pages from 'first' to 'last', after number-up,
//                       booklet, ..., like 2.1.x did.
//

static size_t				// O - New end of the output pages
select_outpages(xform_prepare_t *p,	// I - Preparation data
                size_t          first,	// I - First output page
                size_t          last)	// I - End of the output pages
{
  size_t	i,			// Looping var
		end = first,		// New end of the output pages
		in_range = 0;		// Output pages in "page-ranges"


  for (i = first; i < last; i ++)
  {
    if (!_cfFilterOptionsIsPageInRange(p->options, (int)(i - first + 1)))
      continue;

    // "page-set" counts only the output pages in "page-ranges"...
    in_range ++;
    if ((p->options->page_set == CF_FILTER_PAGESET_ODD && !(in_range & 1)) ||
        (p->options->page_set == CF_FILTER_PAGESET_EVEN && (in_range & 1)))
      continue;

    p->outpages[end ++] = p->outpages[i];
  }

  if (end < last)
    memset(p->outpages + end, 0, (last - end) * sizeof(xform_page_t));

  // The even pages of a manual duplex job get a blank back side for the
  // last odd page, so that both stacks have the same number of sheets...
  if (p->options->page_set == CF_FILTER_PAGESET_EVEN && (in_range & 1) &&
      end < XFORM_MAX_PAGES)
    p->outpages[end ++].pdf = p->pdf;

  return (end);
}


//
// 'prepare_pages()' - Prepare the pages for the output document.
//

static void
prepare_pages(
    xform_prepare_t  *p,		// I - Preparation data
    size_t           num_documents,	// I - Number of documents
    xform_document_t *documents)	// I - Documents
{
  int		page;			// Current page number in output
  size_t	i,			// Looping var
		current,		// Current output page index
		doc_first = 0,		// First output page of the document
		layout;			// Current layout cell
  xform_page_t	*outpage;		// Current output page
  xform_document_t *d;			// Current document
  bool		use_page;		// Use this page?
  bool		reached_max_outpages = false; // Logged the XFORM_MAX_PAGES overflow yet?


  if (p->options->booklet != CF_PDFTOPDF_BOOKLET_OFF)
  {
    pdfio_obj_t *selected_pages[XFORM_MAX_PAGES] = {NULL};
    size_t selected_page_count = 0;
    size_t signature_size;
    size_t shuffled_page_count;
    size_t pages_per_side = p->options->booklet == CF_PDFTOPDF_BOOKLET_ON ? 2 : 1;

    // First collect the selected pages in their normal document order.
    for (page = 1, i = num_documents, d = documents; i > 0; i--, d++)
    {
      while (page <= d->last_page)
      {
        if ((p->options->multiple_document_handling < CF_FILTER_HANDLING_SINGLE_DOCUMENT &&
             _cfFilterOptionsIsInputPageInRange(p->options, page - d->first_page + 1)) ||
            (p->options->multiple_document_handling >= CF_FILTER_HANDLING_SINGLE_DOCUMENT &&
             _cfFilterOptionsIsInputPageInRange(p->options, page)))
        {
          if (selected_page_count < XFORM_MAX_PAGES)
            selected_pages[selected_page_count++] =
                pdfioFileGetPage(d->pdf, (size_t)(page - d->first_page));
          else if (!reached_max_outpages)
          {
            if (p->logfunc)
              p->logfunc(p->logdata, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: Output page count exceeds the supported maximum of %d; later pages are dropped", XFORM_MAX_PAGES);
            reached_max_outpages = true;
          }
        }
        page++;
      }

      if (p->options->multiple_document_handling < CF_FILTER_HANDLING_SINGLE_DOCUMENT)
        page = 1;
    }

    // "booklet-signature" is a number of pages, rounded up to full sheets of
    // 4 pages; without it all pages form one signature.
    signature_size = p->options->booklet_signature > 0 ?
        (size_t)p->options->booklet_signature : selected_page_count;
    signature_size = (signature_size + 3) / 4 * 4;
    if (signature_size == 0)
      signature_size = 4;

    // Add blank pages to complete the last signature.
    shuffled_page_count = (selected_page_count + signature_size - 1) /
        signature_size * signature_size;
    if (shuffled_page_count > XFORM_MAX_PAGES * pages_per_side)
      shuffled_page_count = XFORM_MAX_PAGES * pages_per_side;
    p->num_outpages = shuffled_page_count / pages_per_side;

    // Each signature is ordered from the outside inward:
    // last, first, second, second to last, ...
    for (current = 0; current < shuffled_page_count; current++)
    {
      size_t signature_start = (current / signature_size) * signature_size;
      size_t signature_slot = current % signature_size;
      size_t source_page;

      if (signature_slot % 4 == 0 || signature_slot % 4 == 3)
        source_page = signature_start + signature_size - 1 - signature_slot / 2;
      else
        source_page = signature_start + signature_slot / 2;

      outpage      = p->outpages + current / pages_per_side;
      outpage->pdf = p->pdf;
      if (source_page < selected_page_count)
        outpage->input[current % pages_per_side] = selected_pages[source_page];
    }

    p->num_outpages = select_outpages(p, 0, p->num_outpages);
  }
  else
  {
    // Normal printing lays out N input pages on each output page...
    for (current = 0, outpage = p->outpages, layout = 0, page = 1, i = num_documents, d = documents; i > 0; i --, d ++)
    {
      while (page <= d->last_page)
      {
	if (p->options->multiple_document_handling < CF_FILTER_HANDLING_SINGLE_DOCUMENT)
	  use_page = _cfFilterOptionsIsInputPageInRange(p->options, page - d->first_page + 1);
	else
	  use_page = _cfFilterOptionsIsInputPageInRange(p->options, page);

        if (use_page && current >= XFORM_MAX_PAGES)
        {
          // p->outpages is a fixed xform_page_t[XFORM_MAX_PAGES] array; 'current' is
          // the next slot this iteration would write (outpage == p->outpages +
          // current here, since both only ever advance together). Writing past it
          // corrupts whatever follows the array in xform_prepare_t, including
          // num_layout/num_outpages themselves, which later code trusts blindly.
          // Stop scheduling once the output page count a real print job can use is
          // exhausted, instead of writing out of bounds.
          if (!reached_max_outpages)
          {
            if (p->logfunc)
              p->logfunc(p->logdata, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: Output page count exceeds the supported maximum of %d; later pages are dropped", XFORM_MAX_PAGES);
            reached_max_outpages = true;
          }
          use_page = false;
        }

        if (use_page)
        {
          outpage->pdf           = p->pdf;
          outpage->input[layout] = pdfioFileGetPage(d->pdf, (size_t)(page - d->first_page));

          if (p->logfunc)
	    p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Using page %d (%p) of document %d, cell=%u/%u, current=%u", page, (void *)outpage->input[layout], (int)(d - documents + 1), (unsigned)layout + 1, (unsigned)p->num_layout, (unsigned)current);

          layout ++;
          if (layout == p->num_layout)
          {
            current ++;
            outpage ++;
            layout = 0;
          }
        }

        page ++;
      }

      if (p->options->multiple_document_handling < CF_FILTER_HANDLING_SINGLE_DOCUMENT)
      {
        page = 1;

        if (layout)
        {
	  current ++;
	  outpage ++;
	  layout = 0;
        }

        // Separate documents count their output pages from 1 each...
        current   = select_outpages(p, doc_first, current);
        outpage   = p->outpages + current;
        doc_first = current;
      }
      else if (p->options->multiple_document_handling == CF_FILTER_HANDLING_SINGLE_NEW_SHEET && (current & 1))
      {
	// This slot is counted in num_outpages below but was never reached by
	// the use_page loop above, so outpage->pdf is still unset; mark it as
	// a scheduled blank page the same way the duplex-copies padding and
	// the fast-copy path already recognize, or it is silently skipped
	// there while still occupying a slot in the page count.
	outpage->pdf = p->pdf;
	current ++;
	outpage ++;
	layout = 0;
      }
    }

    if (layout)
      current ++;

    p->num_outpages = select_outpages(p, doc_first, current);

    // The new sheet padding above is done before "page-ranges", which can
    // leave an odd number of pages again...
    if (p->options->multiple_document_handling == CF_FILTER_HANDLING_SINGLE_NEW_SHEET &&
        (p->num_outpages & 1) && p->num_outpages < XFORM_MAX_PAGES)
      p->outpages[p->num_outpages ++].pdf = p->pdf;
  }
}

//
// 'getArrayAsMatrix()' - Convert a PDF array into a transformation matrix.
//
// @private@
//

void
getArrayAsMatrix(pdfio_array_t *array,      // I - PDF array containing 6 matrix values
		 pdfio_matrix_t cm)                     // O - Transformation matrix
{
  size_t array_size = pdfioArrayGetSize(array);
  if(array_size != 6)
    return;
  double items[6];
  for(size_t i = 0; i<array_size; i++)
  {
    items[i] = pdfioArrayGetNumber(array, i);
  }

  cm[0][0] = items[0];
  cm[0][1] = items[1];
  cm[1][0] = items[2];
  cm[1][1] = items[3];
  cm[2][0] = items[4];
  cm[2][1] = items[5];
  return;
}

//
// 'get_flags()' - Get the annotation flags from a PDF annotation dictionary.
//
// @private@
//

double                                            // O - Annotation flags
get_flags(pdfio_dict_t *annots_dict)              // I - PDF annotation dictionary
{
  double val = pdfioDictGetNumber(annots_dict, "F");
  return val;
}

static inline void matrix_set_identity(pdfio_matrix_t m) {
  m[0][0] = 1.0; m[0][1] = 0.0;   // a b
  m[1][0] = 0.0; m[1][1] = 1.0;   // c d
  m[2][0] = 0.0; m[2][1] = 0.0;   // e f
}


static inline void matrix_apply_point(const pdfio_matrix_t m, double x, double y, double *ox, double *oy) {
  *ox = m[0][0]*x + m[1][0]*y + m[2][0];
  *oy = m[0][1]*x + m[1][1]*y + m[2][1];
}



static inline void matrix_translate(pdfio_matrix_t m, double tx, double ty) {
  matrix_set_identity(m);
  m[2][0] = tx;  // e
  m[2][1] = ty;  // f
}

static char *matrix_unparse(const pdfio_matrix_t m) 
{
  // Emit "a b c d e f" with common PDF precision
  char *s = (char*)malloc(128);
  if (!s) 
    return NULL;
  snprintf(s, 128, "%.6f %.6f %.6f %.6f %.6f %.6f",
           m[0][0], m[0][1],  // a b
           m[1][0], m[1][1],  // c d
           m[2][0], m[2][1]); // e f
  return s;
}

static inline void 
matrix_rotatex90(pdfio_matrix_t m, 
		 int degrees) 
{
  int k = ((degrees % 360) + 360) % 360;
  matrix_set_identity(m);
  switch (k) 
  {
    case 90:   
      m[0][0]=0;  
      m[0][1]=1;  
      m[1][0]=-1; 
      m[1][1]=0;  
      break;  		// [0 1 -1 0 0 0]
    case 180:  
      m[0][0]=-1; 
      m[0][1]=0;  
      m[1][0]=0;  
      m[1][1]=-1; 
      break;  		// [-1 0 0 -1 0 0]
    case 270:  
      m[0][0]=0; 
      m[0][1]=-1;
      m[1][0]=1;  
      m[1][1]=0; 
      break;  		// [0 -1 1 0 0 0]
    default: /* 0° */ 
      break;
  }
}

static inline void 
matrix_scale(pdfio_matrix_t m,
	     double sx, double sy) 
{
  matrix_set_identity(m);
  m[0][0] = sx;  // a
  m[1][1] = sy;  // d
}

static inline void 
matrix_copy(pdfio_matrix_t dst, 
	    const pdfio_matrix_t src) 
{
  dst[0][0]=src[0][0]; 
  dst[0][1]=src[0][1];
  dst[1][0]=src[1][0]; 
  dst[1][1]=src[1][1];
  dst[2][0]=src[2][0]; 
  dst[2][1]=src[2][1];
}

static inline void 
matrix_concat(pdfio_matrix_t out, 
	      const pdfio_matrix_t L, 
	      const pdfio_matrix_t R) 
{
  pdfio_matrix_t t;
  t[0][0] = L[0][0]*R[0][0] + L[1][0]*R[0][1];  // a' = La*Ra + Lc*Rb
  t[0][1] = L[0][1]*R[0][0] + L[1][1]*R[0][1];  // b' = Lb*Ra + Ld*Rb
  t[1][0] = L[0][0]*R[1][0] + L[1][0]*R[1][1];  // c' = La*Rc + Lc*Rd
  t[1][1] = L[0][1]*R[1][0] + L[1][1]*R[1][1];  // d' = Lb*Rc + Ld*Rd
  t[2][0] = L[0][0]*R[2][0] + L[1][0]*R[2][1] + L[2][0]; // e' = La*Re + Lc*Rf + Le
  t[2][1] = L[0][1]*R[2][0] + L[1][1]*R[2][1] + L[2][1]; // f' = Lb*Re + Ld*Rf + Lf
  matrix_copy(out, t);
}

static inline pdfio_rect_t 
matrix_transform_rect(const pdfio_matrix_t m, 
		      pdfio_rect_t r) 
{
  double X[4], Y[4];
  matrix_apply_point(m, r.x1, r.y1, &X[0], &Y[0]);
  matrix_apply_point(m, r.x2, r.y1, &X[1], &Y[1]);
  matrix_apply_point(m, r.x2, r.y2, &X[2], &Y[2]);
  matrix_apply_point(m, r.x1, r.y2, &X[3], &Y[3]);

  double minx=X[0], maxx=X[0], miny=Y[0], maxy=Y[0];
  for (int i=1;i<4;i++) 
  {
    if (X[i]<minx) 
      minx=X[i]; 

    if (X[i]>maxx) 
      maxx=X[i];

    if (Y[i]<miny) 
      miny=Y[i]; 
    
    if (Y[i]>maxy) 
      maxy=Y[i];
  }
  pdfio_rect_t out = { minx, miny, maxx, maxy };
  return out;
}

static void
transform_point(const pdfio_matrix_t matrix,
		double x, double y,
		double *xp, double *yp)
{
    *xp = matrix[0][0] * x + matrix[1][0] * y + matrix[2][0];
    *yp = matrix[0][1] * x + matrix[1][1] * y + matrix[2][1];
}

//
// 'transform_rectangle()' - Transform a rectangle using a transformation matrix.
//
// @private@
//

pdfio_rect_t                                              // O - Transformed rectangle
transform_rectangle(const pdfio_matrix_t matrix,          // I - Transformation matrix
		    pdfio_rect_t r)                                   // I - Rectangle to transform
{
  double min_x = DBL_MAX, min_y = DBL_MAX;
  double max_x = -DBL_MAX, max_y = -DBL_MAX;

  const double corners[4][2] = 
  {
    {r.x1, r.y1},  // Lower-left
    {r.x1, r.y2},  // Upper-left
    {r.x2, r.y1},  // Lower-right
    {r.x2, r.y2}   // Upper-right
  };

  for (int i = 0; i < 4; i++)
  {
    double x, y;
    transform_point(matrix, corners[i][0], corners[i][1], &x, &y);

    if (x < min_x) 
      min_x = x;
    if (x > max_x) 
      max_x = x;
    if (y < min_y) 
      min_y = y;
    if (y > max_y) 
      max_y = y;
  }

  pdfio_rect_t transformed = {min_x, min_y, max_x, max_y};
  return transformed;
}

//
// 'unparse_matrix()' - Convert a transformation matrix into a PDF matrix string.
//
// @private@
//

char*                                     // O - Matrix string, or NULL on error
unparse_matrix(pdfio_matrix_t matrix)     // I - Transformation matrix
{
  double comps[6] = {matrix[0][0], matrix[0][1], matrix[1][0],
                     matrix[1][1], matrix[2][0], matrix[2][1]};

  char parts[6][32];
  size_t total_len = 0;

  for (int i = 0; i < 6; i++)
  {
    if (fabs(comps[i]) < 1e-15) comps[i] = 0.0;

    char buf[32];
    snprintf(buf, sizeof(buf), "%.5f", comps[i]);

    char *dot = strchr(buf, '.');
    if (dot)
    {
      char *end = buf + strlen(buf) - 1;
      while (end > dot && *end == '0')
	*end-- = '\0';
      if (end == dot)
	*dot = '\0';
    }

    strcpy(parts[i], buf);
    total_len += strlen(parts[i]);
  }

  total_len += 5 + 1;

  char *result = malloc(total_len);
  if (!result)
    return NULL;

  char *ptr = result;
  for (int i = 0; i < 6; i++)
  {
    size_t part_len = strlen(parts[i]);
    memcpy(ptr, parts[i], part_len);
    ptr += part_len;

    if (i < 5)
      *ptr++ = ' ';
  }
  *ptr = '\0';
  return result;
}

//
// 'getAppearance()' - Get the appearance object for a PDF annotation.
//
// @private@
//

pdfio_obj_t*                                  // O - Appearance object, or NULL if not found
getAppearance(pdfio_dict_t *Annot_dict,       // I - Annotation dictinonary
                           char* value,       // I - Appearance key
              cf_logfunc_t log,               // I - Log function
              void         *ld)               // I - Log function data
{
  pdfio_dict_t *AP_dict = pdfioDictGetDict(Annot_dict, "AP");
  pdfio_obj_t* appearance_obj = pdfioDictGetObj(AP_dict, value);

  if(appearance_obj)
    return appearance_obj;

  const char* desired_state = pdfioDictGetName(Annot_dict, "AS");
  if (desired_state)
  {
    pdfio_dict_t *N_dict = pdfioDictGetDict(AP_dict, value);
    appearance_obj = pdfioDictGetObj(N_dict, desired_state);
    return appearance_obj;
  }
  else
  {
    if (log)
      log(ld, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Key '%s' not found.", value);
  }

  return appearance_obj;
}

static pdfio_dict_t*
dict_get_stream_dict(pdfio_dict_t *d, 
		    const char *key) 
{
  if (!d || !key)
    return NULL;

  pdfio_dict_t *AP = pdfioDictGetDict(d, "AP");
  if (!AP)  
    return NULL;

  const char *as = pdfioDictGetName(d, "AS");  // e.g. "On", "Off", "Yes"
  if (as) 
  {
    pdfio_dict_t *W_dict = pdfioDictGetDict(AP, key);
    if (W_dict) 
    {
      pdfio_obj_t *obj = pdfioDictGetObj(W_dict, as);
      if (obj) 
	return pdfioObjGetDict(obj);
    }
  }

  {
    pdfio_obj_t *obj = pdfioDictGetObj(AP, key);
    if (obj) 
      return pdfioObjGetDict(obj);
  }

  return NULL;
}

static int 
get_pdf_matrix(pdfio_dict_t *d, 
	       const char *key, 
	       pdfio_matrix_t out) 
{
  pdfio_valtype_t v;
  v = pdfioDictGetType(d, key);
  if (v != PDFIO_VALTYPE_ARRAY) 
    return 0;
  pdfio_array_t *a = pdfioDictGetArray(d, key);
  double n[6];
  for (int i=0;i<6;i++) 
  {
    pdfio_valtype_t ai;
    ai = pdfioArrayGetType(a, i);
    if (ai != PDFIO_VALTYPE_NUMBER) 
      return 0;
    n[i] = pdfioArrayGetNumber(a, i);
  }
  // Map [a b c d e f] -> m
  out[0][0] = n[0]; out[0][1] = n[1];
  out[1][0] = n[2]; out[1][1] = n[3];
  out[2][0] = n[4]; out[2][1] = n[5];
  return 1;
}

//
// 'pdfio_annotation_get_content()' - Get the content stream for a PDF annotation.
//
// @private@
//

char*                                                         // O - Content stream string, or NULL on error
special_pdfio_annotation_get_content(pdfio_obj_t  *annot,     // I - PDF annotation object
	       			     const char   *name,                        // I - XObject name
				     int           page_rotate,                       // I - Page rotation angle
				     int           forbidden_flags,                   // I - Annoation flag that must not be set
				     int           required_flags,                    // I - Annoation flag that must be set
				     cf_logfunc_t  log,                               // I - Log function
				     void          *ld)                               // I - Log function data
{
  if (!annot || !name) 
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: No Annot Obj or XObject name");
    return NULL;
  }

  pdfio_dict_t *annot_dict = pdfioObjGetDict(annot);
  if (!annot_dict) 
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: Annot Obj does not have a Dict");
    return NULL;
  }

  pdfio_rect_t rect;
  if(!pdfioDictGetRect(annot_dict, "Rect", &rect))
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: Annotation dict doesn't have a rect");
    return NULL;
  }

  int flags = (int)get_flags(annot_dict);

  if (flags & forbidden_flags)
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: forbidden Flags found");
    return NULL;
  }

  if ((flags & required_flags) != required_flags)
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: missing required flags");
    return NULL;
  }

  pdfio_rect_t BBox;
  BBox.x1 = 0;
  BBox.y1 = 0;
  BBox.x2 = rect.x2 - rect.x1;
  BBox.y2 = rect.y2 - rect.y1;
  
  pdfio_matrix_t M = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
  
  pdfio_rect_t T = matrix_transform_rect(M, BBox);
  double Tw = T.x2 - T.x1, Th = T.y2 - T.y1;
  if (Tw == 0.0 || Th == 0.0) 
    return NULL;

  double rw = rect.x2 - rect.x1, rh = rect.y2 - rect.y1;

  pdfio_matrix_t AA = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
  pdfio_matrix_t t = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
  pdfio_matrix_t s = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
  
  matrix_translate(t, rect.x1, rect.y1);
  matrix_concat(AA, AA, t);

  matrix_scale(s, rw / Tw, rh / Th);
  matrix_concat(AA, AA, s);

  matrix_translate(t, -T.x1, -T.y1);
  matrix_concat(AA, AA, t);

  char *AA_s = matrix_unparse(AA);
  if (!AA_s) 
    return NULL;

  const char *fmt = "q\n%s cm\n/%s Do\nQ\n"; 
  size_t need = strlen(AA_s) + strlen(name) + 20;
  char *out = (char*)malloc(need);
  if (!out) 
  {  
    free(AA_s);
    return NULL; 
  }

  snprintf(out, need, fmt, AA_s, name);
  free(AA_s);
  return out;
}

//
// 'pdfio_annotation_get_content()' - Get the content stream for a PDF annotation.
//
// @private@
//

char*                                                   // O - Content stream string, or NULL on error
pdfio_annotation_get_content(pdfio_obj_t  *annot,       // I - PDF annotation object
			     const char   *name,                          // I - XObject name
			     int           page_rotate,                   // I - Page rotation angle
			     int           forbidden_flags,               // I - Annotation flags that must not be set
			     int           required_flags,                // I - Annotation flags that must be set
			     cf_logfunc_t  log,                           // I - Log function
			     void          *ld)                           // I - Log function data
{
  if (!annot || !name) 
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: No annot obj or XObject name");
    return NULL;
  }

  pdfio_dict_t *annot_dict = pdfioObjGetDict(annot);
  if (!annot_dict) 
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: Annot Obj does not have a Dict");
    return NULL;
  }

  pdfio_rect_t rect;
  if(!pdfioDictGetRect(annot_dict, "Rect", &rect))
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: Annotation dict doesn't have a rect");
    return NULL;
  }

  int flags = (int)get_flags(annot_dict);

  if (flags & forbidden_flags)
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: forbidden Flags found");
    return NULL;
  }

  if ((flags & required_flags) != required_flags)
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: missing required flags");
    return NULL;
  }

  pdfio_dict_t *appearance_N_dict = dict_get_stream_dict(annot_dict, "N");
  if (!appearance_N_dict) 
    return NULL;

  pdfio_rect_t BBox;
  if(!pdfioDictGetRect(appearance_N_dict, "BBox", &BBox))
  {
    BBox.x1 = 0;
    BBox.y1 = 0;
    BBox.x2 = rect.x2 - rect.x1;
    BBox.y2 = rect.y2 - rect.y1;
  }
  
  pdfio_matrix_t M = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
  pdfio_matrix_t tmp = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
  if (get_pdf_matrix(appearance_N_dict, "Matrix", tmp)) 
  {
    matrix_copy(M, tmp);
  }

  int do_rotate = (page_rotate != 0) && (flags & an_no_rotate);
  if (do_rotate) 
  {
    pdfio_matrix_t R = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
    matrix_rotatex90(R, page_rotate);
    pdfio_matrix_t MR = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
    matrix_concat(MR, R, M);
    matrix_copy(M, MR);

    double rw = rect.x2 - rect.x1, rh = rect.y2 - rect.y1;
    pdfio_rect_t r2 = rect;
    switch (((page_rotate % 360) + 360) % 360) 
    {
      case 90:
        r2.x1 = rect.x1;       
	r2.y1 = rect.y2;
        r2.x2 = rect.x1 + rh;  
	r2.y2 = rect.y2 + rw;
        break;
      case 180:
        r2.x1 = rect.x1 - rw;  
	r2.y1 = rect.y2;
        r2.x2 = rect.x1;       
	r2.y2 = rect.y2 + rh;
        break;
      case 270:
        r2.x1 = rect.x1 - rh;  
	r2.y1 = rect.y2 - rw;
        r2.x2 = rect.x1;       
	r2.y2 = rect.y2;
        break;
      default:
        break;
    }
    rect = r2;
  }

  pdfio_rect_t T = matrix_transform_rect(M, BBox);
  double Tw = T.x2 - T.x1, Th = T.y2 - T.y1;
  if (Tw == 0.0 || Th == 0.0) 
    return NULL;

  double rw = rect.x2 - rect.x1, rh = rect.y2 - rect.y1;

  pdfio_matrix_t AA = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
  pdfio_matrix_t t = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
  pdfio_matrix_t s = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
  
  matrix_translate(t, rect.x1, rect.y1);
  matrix_concat(AA, AA, t);

  matrix_scale(s, rw / Tw, rh / Th);
  matrix_concat(AA, AA, s);

  matrix_translate(t, -T.x1, -T.y1);
  matrix_concat(AA, AA, t);

  if (do_rotate) 
  {
    pdfio_matrix_t R = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };
    matrix_rotatex90(R, page_rotate);
    matrix_concat(AA, AA, R);
  }

  char *AA_s = matrix_unparse(AA);
  if (!AA_s) return NULL;

  const char *fmt = "q %s cm /%s Do Q\n"; 

  size_t need = strlen(fmt) + strlen(AA_s) + strlen(name) + 1;
  char *out = (char*)malloc(need);
  if (!out) 
  {  
    free(AA_s);
    return NULL; 
  }

  snprintf(out, need, fmt, AA_s, name);
  free(AA_s);
  return out;
}

//
// 'merge_resources()' - Merge resources from the PDF dictionary into another.
//
// @private@
//

static void
merge_resources(pdfio_file_t *pdf,        // I - Destination PDF file
		pdfio_dict_t *dest,       // I - Destination resource dictionary
		pdfio_dict_t *source)     // I - Source resource dictionary
{
  if (!pdf || !dest || !source)
    return;

  merge_resources_ctx_t ctx = { pdf, dest };
  pdfioDictIterateKeys(source, merge_resources_cb, &ctx);
}

static void
write_pdf_literal_string(pdfio_stream_t *st,	// I - Output PDF stream
			 const char     *s)	// I - Unescaped string
{
  const char	*p;				// Pointer into string


  pdfioStreamPuts(st, "(");
  for (p = s; *p; p ++)
  {
    switch (*p)
    {
      case '\\':
	  pdfioStreamPuts(st, "\\\\");
	  break;
      case '(':
	  pdfioStreamPuts(st, "\\(");
	  break;
      case ')':
	  pdfioStreamPuts(st, "\\)");
	  break;
      case '\r':
	  pdfioStreamPuts(st, "\\r");
	  break;
      case '\n':
	  pdfioStreamPuts(st, "\\n");
	  break;
      default:
	  pdfioStreamWrite(st, p, 1);
	  break;
    }
  }
  pdfioStreamPuts(st, ")");
}

//
// 'extractFontDetails()' - Extract the font key and size from a font description string.
//
// @private@
//

bool                                    // O - Returns true on success, false on failure.
extractFontDetails(const char *da,    // I - input string 
                   char *font_key,    // O - parsed font name output
                   size_t keylen,       // I - buffer size
                   double *font_size)   // O - parsed size output
{
  if (!da || !font_key || keylen == 0 || !font_size)
    return false;

  *font_size = 10.0;

  const char *p = da;
  char last_name[128] = {0};
  bool found_key = false;

  while (*p)
  {
    while (*p && isspace((unsigned char)*p))
      p++;

    if (*p == '/')
    {
      p++;
      const char *start = p;
      while (*p && !isspace((unsigned char)*p))
        p++;
      size_t n = (size_t)(p - start);
      if (n > 0 && n < sizeof(last_name))
      {
        memcpy(last_name, start, n);
       	last_name[n] = '\0';
      }
      continue;
    }
   
    const char *op_start = p;
    while (*p && !isspace((unsigned char)*p))
      p++;
   
    if ((p - op_start) == 2 && op_start[0] == 'T' && op_start[1] == 'f')
    {
      if (last_name[0])
      {
        strncpy(font_key, last_name, keylen - 1);
       	font_key[keylen - 1] = '\0';
       	found_key = true;
       
        const char *num_start = op_start - 1;
        while (num_start > da && isspace((unsigned char)*num_start))
        {
          num_start--;
        }
        const char *num_end = num_start + 1;
        while (num_start > da && (isdigit((unsigned char)*num_start) || *num_start == '.'))
       	{
          num_start--;
        }
        if (num_start != num_end)
        {
          *font_size = atof(num_start);
        }
        return true;
      }
    }
  }
  return found_key;
}

//
// 'field_get_string()' - Get a name or string of a form field. Fields inherit
//                        most of their properties from their parents.
//

static const char *			// O - Value or NULL if there is none
field_get_string(pdfio_dict_t *field,	// I - Form field
		 const char   *key)	// I - Key
{
  const char	*value;			// Value
  int		depth;			// Loop guard against cyclic /Parent


  for (depth = 0; field && depth < 64; depth ++)
  {
    if ((value = pdfioDictGetName(field, key)) != NULL ||
	(value = pdfioDictGetString(field, key)) != NULL)
      return (value);

    field = pdfioObjGetDict(pdfioDictGetObj(field, "Parent"));
  }

  return (NULL);
}

static bool
flatten_pdf(xform_prepare_t *p,			// I - Preparation data
	    xform_page_ext_t *outpage,          // I - Output page
	    size_t 	    pg,			// Page number
	    int 	    required_flags,	//Required_flag
	    int		    forbidden_flags)	//forbidden_flag
{
  pdfio_dict_t	*idict;			// Input page dictionary
  pdfio_array_t *annotsArray;		// Input page Annotation Array
  size_t	i,			// Looping var
		count;			// Number of input page streams
  pdfio_stream_t *st;			// Input page stream
  char		buffer[65536];		// Copy buffer
  ssize_t	bytes;			// Bytes read
  bool		ok = true;		// Return value
  int		next_fx=1,		// Image number for converted Annot Objects
		rotate_val=0,		// Page Rotate value
		noAppearanceobjectCount;// Number of Annot objects with no Appearance(e.g. Btn with state /off)
					
  idict = pdfioObjGetDict(outpage->input[pg]); 
  
  annotsArray = pdfioDictGetArray(idict, "Annots"); 
  rotate_val = page_get_rotate(outpage->input[pg]);
  count = pdfioArrayGetSize(annotsArray); 
  
  p->annotation_contents = (char**)calloc(count, sizeof(char*)); 
  
  int* noAppearanceobjectIndex = (int *)malloc(count * sizeof(int)); 
  noAppearanceobjectCount = 0; 
  
  for(i = 0; i<count; i++) 
  { 
    pdfio_obj_t	  *Annot_obj, 		// Annot object
   		  *N_object; 		// Appearance N-Object
    pdfio_dict_t  *Annot_dict,		// Annot Dictionary
    		  *Appearance_dict,	// Appearance_dict
		  *N_object_dict; 	// Appearance N-Dict
    pdfio_stream_t *N_stream;		// Appearance N-Stream
    bool 	  is_widget,		// is the Annot a Widget?
		  process;		// does the annotation require Appearances?
    size_t 	  obj_no;		// what Annot number are we on?
    const char	  *field_type = NULL,	// Type of a form field
		  *field_value = NULL,	// Text of a text or choice field
		  *da_string = NULL;	// Font, size, and color of this text

    Annot_obj = pdfioArrayGetObj(annotsArray, i); 
    obj_no = pdfioObjGetNumber(Annot_obj); 
    if (p->logfunc)
      p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Opening field stream %u/%u... with obj number %u", (unsigned)i + 1, (unsigned)count, (unsigned)obj_no);

    Annot_dict = pdfioObjGetDict(Annot_obj); 
    Appearance_dict = pdfioDictGetDict(Annot_dict, "AP"); 
    N_object = getAppearance(Annot_dict, "N", p->logfunc, p->logdata); 

    N_object_dict = pdfioObjGetDict(N_object);
    N_stream = NULL;
    is_widget = (pdfioObjGetSubtype(Annot_obj) &&
                 strcmp(pdfioObjGetSubtype(Annot_obj), "Widget") == 0);

    if (is_widget && (field_type = field_get_string(Annot_dict, "FT")) != NULL &&
	(!strcmp(field_type, "Tx") || !strcmp(field_type, "Ch")))
    {
      field_value = field_get_string(Annot_dict, "V");
      if ((da_string = field_get_string(Annot_dict, "DA")) == NULL)
	da_string = pdfioDictGetString(pdfioDictGetDict(pdfioFileGetCatalog(p->inpdf), "AcroForm"), "DA");
    }

    // Only the text of the fields can be drawn anew, buttons, signatures, ...
    // have nothing but the appearance in the file...
    process = true;
    if(p->needAppearances && field_value && da_string)
    { 
      if (p->logfunc)
        p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: skip widget need appearances");
      process = false; 
    } 
    
    if(process && pdfioObjGetLength(N_object) > 0)
    { 
      char 		*content;

      if(is_widget) 
      { 
	pdfio_obj_t 	*as_resources_obj;	// Appearance State Object
	pdfio_dict_t 	*as_resources_dict = NULL, // Appearance State Resource Dictionary
			*page_res,		// Output page Resources Dictionary
			*catalog,		// PDF Catalog Dictionary
			*acroform,		// Acroform Dictionary
			*acroform_dr;		// Acroform Default Resources Dictionary

        if (p->logfunc)
          p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Merge DR");
	page_res = pdfioDictGetDict(outpage->pagedict, "Resources");
	if (!page_res)
	{
	  page_res = outpage->resdict ? outpage->resdict : pdfioDictCreate(outpage->pdf);
	  outpage->resdict = page_res;
	  pdfioDictSetDict(outpage->pagedict, "Resources", page_res);
	}

	if (pdfioDictGetType(N_object_dict, "Resources") == PDFIO_VALTYPE_INDIRECT)
	{
	  as_resources_obj = pdfioDictGetObj(N_object_dict, "Resources");
	  as_resources_dict = pdfioObjGetDict(as_resources_obj);
	}
	else if (pdfioDictGetType(N_object_dict, "Resources") == PDFIO_VALTYPE_DICT)
	{
	  as_resources_dict = pdfioDictGetDict(N_object_dict, "Resources");
	}

	if (as_resources_dict)
	  merge_resources(outpage->pdf, page_res, as_resources_dict);

	catalog = pdfioFileGetCatalog(p->inpdf);
	acroform = pdfioDictGetDict(catalog, "AcroForm");
	acroform_dr = acroform ? pdfioDictGetDict(acroform, "DR") : NULL;
	if (acroform_dr)
	  merge_resources(outpage->pdf, page_res, acroform_dr);
      } 
      else 
      { 
        if (p->logfunc)
          p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Non-widget Annotation");
      } 
      
      char name[32];
      snprintf(name, sizeof(name), "Fxo%d", next_fx);
      content = pdfio_annotation_get_content(Annot_obj, name, rotate_val, 
		      			     forbidden_flags, required_flags,
					     p->logfunc, p->logdata);
      if (p->logfunc)
      {
        if (content)
          p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: %s", content);
        else
          p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Annotation content is NULL");
      }
      
      if(content && content[0] != '\0') 
      { 
	pdfio_obj_t 	*form_xobj;
	pdfio_dict_t 	*page_resources,	// Page Resources Dict
			*xobj_dict,		// Page XObject Dict
			*form_xobj_dict,	// New Form Xobject Dict(For New PDF)
			*resources_to_copy;	// temp file used for copying objects 
						// from old PDF to new PDF
	pdfio_array_t 	*bbox,			// BBox Array 
			*matrix;		// Matrix Array
	pdfio_valtype_t resources_type;		// Page Resource Type(indirect obj, ...)
	pdfio_stream_t *dst_stream;
	ssize_t		bytes;
	bool		copied;

	page_resources = pdfioDictGetDict(outpage->pagedict, "Resources");

	if (!page_resources) 
	{
	  page_resources = pdfioDictCreate(outpage->pdf); 
	  pdfioDictSetDict(outpage->pagedict, "Resources", page_resources);
	} 

	xobj_dict = pdfioDictGetDict(page_resources, "XObject");
	if (!xobj_dict) 
	{ 
	  xobj_dict = pdfioDictCreate(outpage->pdf);
	  pdfioDictSetDict(page_resources, "XObject", xobj_dict); 
	} 
	
	if (!N_object_dict) 
	{ 
	  if (p->logfunc)
	    p->logfunc(p->logdata, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: Annotation appearance object is missing its dictionary.");
	  free(content);
	  noAppearanceobjectCount++;
	  continue;
	} 
	
	form_xobj_dict = pdfioDictCreate(outpage->pdf);
	pdfioDictSetName(form_xobj_dict, "Type", "XObject");
	pdfioDictSetName(form_xobj_dict, "Subtype", "Form");
	  
	bbox = pdfioDictGetArray(N_object_dict, "BBox");
	if (bbox) 
	{ 
	  pdfioDictSetArray(form_xobj_dict, "BBox", pdfioArrayCopy(outpage->pdf, bbox));
	} 
	else 
	{ 
	  if (p->logfunc)
	    p->logfunc(p->logdata, CF_LOGLEVEL_WARN, "cfFilterPDFToPDF: Appearance stream is missing required /BBox.");
	  pdfio_rect_t rect; 
	    
	  if (pdfioDictGetRect(Annot_dict, "Rect", &rect)) 
	  { 
	    pdfioDictSetRect(form_xobj_dict, "BBox", &rect);
	  } 
	} 
	    
	matrix = pdfioDictGetArray(N_object_dict, "Matrix");
	if (matrix) 
	{ 
	  pdfioDictSetArray(form_xobj_dict, "Matrix", pdfioArrayCopy(outpage->pdf, matrix));
	} 
	resources_type = pdfioDictGetType(N_object_dict, "Resources");
	resources_to_copy = NULL;
	if (resources_type == PDFIO_VALTYPE_INDIRECT) 
	{ 
	  pdfio_obj_t *indirect_resource_obj = pdfioDictGetObj(N_object_dict, "Resources");
	  if (indirect_resource_obj) 
	  { 
	    resources_to_copy = pdfioObjGetDict(indirect_resource_obj);
	  } 
	} 
	else if (resources_type == PDFIO_VALTYPE_DICT) 
	{ 
	  resources_to_copy = pdfioDictGetDict(N_object_dict, "Resources");
	} 
	if (resources_to_copy != NULL) 
	{ 
	  pdfioDictSetDict(form_xobj_dict, "Resources", pdfioDictCopy(outpage->pdf, resources_to_copy));
	} 
	   
	form_xobj = pdfioFileCreateObj(outpage->pdf, form_xobj_dict);
	
	// PDFio cannot load other objects of the file (fonts, images, ...) while
	// a stream is open, so open it only after copying the resources...
	N_stream = pdfioObjOpenStream(N_object, true);

	copied = false;
	if (form_xobj && N_stream &&
	    (dst_stream = pdfioObjCreateStream(form_xobj, PDFIO_FILTER_NONE)) != NULL)
	{
	  while ((bytes = pdfioStreamRead(N_stream, buffer, sizeof(buffer))) > 0)
	    if (!pdfioStreamWrite(dst_stream, buffer, (size_t)bytes))
	      break;
	  copied = pdfioStreamClose(dst_stream) && bytes == 0;
	}

	if (copied &&
	    pdfioDictSetObj(xobj_dict, pdfioStringCreate(outpage->pdf, name), form_xobj))
	{
	  p->annotation_contents[i-noAppearanceobjectCount] = content;
	  next_fx++;
	}
	else
	{
	  if (p->logfunc)
	    p->logfunc(p->logdata, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: Unable to copy annotation appearance stream.");
	  free(content);
	  noAppearanceobjectCount++;
	}
    } 
  }
  else if(process && Appearance_dict)
    { 
      // If an annotation has no selected appearance stream, just drop the annotation when 
      // flattening. This can happen for unchecked checkboxes and radio buttons, popup windows 
      // associated with comments that aren't visible, and other types of annotations that 
      // aren't visible. Annotations that have no appearance streams at all, such as Link, 
      // Popup, and Projection, should be preserved. 
      if (p->logfunc)
        p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: ignore annotation with no appearance");
      noAppearanceobjectCount++;
    } 
    else
    {
      // No selected appearance stream (/N).  Link annotations and form
      // fields with no appearance have nothing to paint.  This branch used
      // to build a Form XObject anyway and register it under a
      // heap-allocated name, then free that name.  pdfioDictSetObj() keeps
      // the caller's key pointer, so by the time the flattened file was
      // written every /XObject key was a dangling pointer.  Reopening the
      // file failed and pdftopdf exited 1.  Issue #246.
      //
      // Text and choice fields that still carry a value are synthesized
      // below.  The XObject name is a PDFio-owned string.
      if (!field_value || !da_string)
      {
	if (p->logfunc)
	  p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: special case ignore annotation with no appearance");
	noAppearanceobjectIndex[noAppearanceobjectCount] = (int)i;
	noAppearanceobjectCount++;
      }
      else
      {
	const char	*name;
	char		*content;
	pdfio_dict_t	*page_resources,
			*xobj_dict,
			*form_xobj_dict,
			*resources;
	pdfio_array_t	*procset;
	pdfio_obj_t	*form_xobj;
	pdfio_rect_t	rect,
			bbox;
	char		font_key[64];
	double		font_size = 10.0;

	name = pdfioStringCreatef(outpage->pdf, "Fxo%d", next_fx);
	content = name ? special_pdfio_annotation_get_content(Annot_obj, name,
			    rotate_val, forbidden_flags, required_flags,
			    p->logfunc, p->logdata) : NULL;
	if (!name || !content || content[0] == '\0')
	{
	  free(content);
	  if (p->logfunc)
	    p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: special case ignore annotation with no appearance");
	  noAppearanceobjectIndex[noAppearanceobjectCount] = (int)i;
	  noAppearanceobjectCount++;
	}
	else
	{
	  page_resources = pdfioDictGetDict(outpage->pagedict, "Resources");
	  if (!page_resources)
	  {
	    page_resources = pdfioDictCreate(outpage->pdf);
	    pdfioDictSetDict(outpage->pagedict, "Resources", page_resources);
	  }

	  xobj_dict = pdfioDictGetDict(page_resources, "XObject");
	  if (!xobj_dict)
	  {
	    xobj_dict = pdfioDictCreate(outpage->pdf);
	    pdfioDictSetDict(page_resources, "XObject", xobj_dict);
	  }

	  procset = pdfioArrayCreate(outpage->pdf);
	  pdfioArrayAppendName(procset, "PDF");
	  pdfioArrayAppendName(procset, "Text");

	  resources = pdfioDictCreate(outpage->pdf);
	  pdfioDictSetArray(resources, "ProcSet", procset);

	  form_xobj_dict = pdfioDictCreate(outpage->pdf);
	  pdfioDictSetName(form_xobj_dict, "Type", "XObject");
	  pdfioDictSetName(form_xobj_dict, "Subtype", "Form");

	  if (!pdfioDictGetRect(Annot_dict, "Rect", &rect))
	  {
	    rect.x1 = 0.0;
	    rect.y1 = 0.0;
	    rect.x2 = 0.0;
	    rect.y2 = 0.0;
	  }
	  bbox.x1 = 0.0;
	  bbox.y1 = 0.0;
	  bbox.x2 = rect.x2 - rect.x1;
	  bbox.y2 = rect.y2 - rect.y1;
	  pdfioDictSetRect(form_xobj_dict, "BBox", &bbox);

	  if (extractFontDetails(da_string, font_key, sizeof(font_key), &font_size))
	  {
	    pdfio_obj_t		*font_obj = NULL;
	    pdfio_dict_t	*page_resource_dict,
				*font_dict;

	    page_resource_dict = pdfioDictGetDict(outpage->pagedict, "Resources");
	    font_dict = page_resource_dict ? pdfioDictGetDict(page_resource_dict, "Font") : NULL;
	    if (font_dict)
	      font_obj = pdfioDictGetObj(font_dict, font_key);

	    if (!font_obj)
	    {
	      pdfio_dict_t	*catalog,
				*acroform,
				*acroform_dr,
				*acroform_font_dict;
	      pdfio_obj_t	*in_font_obj = NULL;

	      catalog = pdfioFileGetCatalog(p->inpdf);
	      acroform = catalog ? pdfioDictGetDict(catalog, "AcroForm") : NULL;
	      acroform_dr = acroform ? pdfioDictGetDict(acroform, "DR") : NULL;
	      acroform_font_dict = acroform_dr ? pdfioDictGetDict(acroform_dr, "Font") : NULL;
	      if (acroform_font_dict)
		in_font_obj = pdfioDictGetObj(acroform_font_dict, font_key);

	      if (in_font_obj)
	      {
		// in_font_obj belongs to p->inpdf; copy it into outpage->pdf
		// and cache it in page_resources/Font so subsequent fields on
		// the same page reuse the copied object instead of referencing
		// p->inpdf's object number.
		font_obj = pdfioObjCopy(outpage->pdf, in_font_obj);
		if (font_obj && page_resources)
		{
		  pdfio_dict_t *pg_font_dict = pdfioDictGetDict(page_resources, "Font");
		  if (!pg_font_dict)
		  {
		    pg_font_dict = pdfioDictCreate(outpage->pdf);
		    if (pg_font_dict)
		      pdfioDictSetDict(page_resources, "Font", pg_font_dict);
		  }
		  if (pg_font_dict)
		    pdfioDictSetObj(pg_font_dict, pdfioStringCreate(outpage->pdf, font_key), font_obj);
		}
	      }
	    }
	    if (font_obj)
	    {
	      pdfio_dict_t *sub_font_dict = pdfioDictCreate(outpage->pdf);

	      pdfioDictSetObj(sub_font_dict, pdfioStringCreate(outpage->pdf, font_key), font_obj);
	      pdfioDictSetDict(resources, "Font", sub_font_dict);
	      pdfioDictSetDict(form_xobj_dict, "Resources", resources);
	    }
	    else if (p->logfunc)
	      p->logfunc(p->logdata, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: Font %s not found in page or AcroForm resources.", font_key);
	  }

	  form_xobj = pdfioFileCreateObj(outpage->pdf, form_xobj_dict);

	  if (form_xobj)
	  {
	    pdfio_stream_t *dst_stream = pdfioObjCreateStream(form_xobj, PDFIO_FILTER_NONE);

	    if (dst_stream)
	    {
	      pdfio_rect_t	form_bbox;
	      double		field_height,
				x,
				y;

	      if (pdfioDictGetRect(form_xobj_dict, "BBox", &form_bbox))
	      {
		field_height = form_bbox.y2 - form_bbox.y1;
		x = 2.0;
		y = (field_height / 2.0) - (font_size * 0.35);
		pdfioStreamPuts(dst_stream, "BT\n");
		pdfioStreamPrintf(dst_stream, "%s\n", da_string);
		pdfioStreamPrintf(dst_stream, "%.2f %.2f Td\n", x, y);
		write_pdf_literal_string(dst_stream, field_value);
		pdfioStreamPuts(dst_stream, " Tj\n");
		pdfioStreamPuts(dst_stream, "ET\n");
	      }
	      pdfioStreamClose(dst_stream);
	    }
	  }

	  pdfioDictSetObj(xobj_dict, name, form_xobj);
	  p->annotation_contents[i - noAppearanceobjectCount] = content;
	  next_fx++;
	}
      }
    }
    if(N_stream)
      pdfioStreamClose(N_stream);
  } 
  p->num_annotations = count-noAppearanceobjectCount;
  free(noAppearanceobjectIndex);
 
  // Start output page content.  No back side transform here: this is an
  // intermediate document of input pages, not of output sheet sides.
  if ((outpage->output = _cfPDFCreatePage(outpage->pdf, outpage->pagedict)) == NULL)
  {
    if (p->logfunc)
      p->logfunc(p->logdata, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: not able to create output page stream");
    ok = false;
    goto done;
  }
  pdfioContentSave(outpage->output);

  // Copy content streams...
  for (i = 0, count = pdfioPageGetNumStreams(outpage->input[pg]); i < count; i ++)
  {
    if (p->logfunc)
      p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Opening content stream %u/%u...", (unsigned)i + 1, (unsigned)count);

    if ((st = pdfioPageOpenStream(outpage->input[pg], i, true)) != NULL)
    {
      if (p->logfunc)
        p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Opened stream %u", (unsigned)i + 1);

      // Separate this stream from the previous content so tokens at the
      // boundary don't merge (e.g. "Q" + "Q" -> "QQ", Issue #293)...
      pdfioStreamPuts(outpage->output, "\n");

      bytes = 0;
      while ((bytes = pdfioStreamRead(st, buffer, sizeof(buffer))) > 0)
      {
        pdfioStreamWrite(outpage->output, buffer, (size_t)bytes);
      }

      pdfioStreamClose(st);

      if (bytes < 0)
      {
        ok = false;
        goto done;
      }
    }
    else
    {
      ok = false;
      goto done;
    }
  }


  if (p->num_annotations > 0)
  {
    pdfioStreamPuts(outpage->output, "\n");
    for (i = 0; i < p->num_annotations; i++)
    {
      if (p->annotation_contents[i])
      {
	pdfioContentSave(outpage->output);
       	pdfioStreamPuts(outpage->output, p->annotation_contents[i]);
	pdfioContentRestore(outpage->output);
      }
    }
  }

  // Restore state...
  pdfioStreamPuts(outpage->output, "\n");
  pdfioContentRestore(outpage->output);

  done:

  for (i = 0; i < p->num_annotations; i++)
    free(p->annotation_contents[i]);
  free(p->annotation_contents);
  p->annotation_contents = NULL;
  p->num_annotations = 0;

  return (ok);
}

  
//
// 'draw_page_label()' - Draw the page label at the top and bottom of a
//                       layout cell, like libcupsfilters 2.1.x did.
//

static void
draw_page_label(pdfio_stream_t *st,	// I - Output page content
                const char     *label,	// I - Page label
                pdfio_rect_t   *r)	// I - Layout cell
{
  double	margin = 2.25,		// Space around the label
		height = 12.0;		// Label font size


  pdfioContentSave(st);

  // White boxes with a black outline...
  pdfioContentSetFillColorDeviceGray(st, 1.0);
  pdfioContentSetStrokeColorDeviceGray(st, 0.0);
  pdfioContentSetLineWidth(st, 1.0);
  pdfioContentPathRect(st, r->x1 + margin, r->y2 - height - 2 * margin, r->x2 - r->x1 - 2 * margin, height + 2 * margin);
  pdfioContentFillAndStroke(st, false);
  pdfioContentPathRect(st, r->x1 + margin, r->y1 + height + margin, r->x2 - r->x1 - 2 * margin, height + 2 * margin);
  pdfioContentFillAndStroke(st, false);

  // Black text...
  pdfioContentSetFillColorDeviceGray(st, 0.0);
  pdfioContentTextBegin(st);
  pdfioContentSetTextFont(st, "pagelabel-font", height);
  pdfioContentTextMoveTo(st, r->x1 + 2 * margin, r->y2 - height - margin);
  pdfioContentTextShow(st, false, label);
  pdfioContentTextEnd(st);

  pdfioContentTextBegin(st);
  pdfioContentSetTextFont(st, "pagelabel-font", height);
  pdfioContentTextMoveTo(st, r->x1 + 2 * margin, r->y1 + height + 2 * margin);
  pdfioContentTextShow(st, false, label);
  pdfioContentTextEnd(st);

  pdfioContentRestore(st);
}

//
// 'copy_page()' - Copy the input page to the output page.
//

static void
copy_page(xform_prepare_t *p,		// I - Preparation data
          xform_page_t    *outpage,	// I - Output page
          size_t          layout)	// I - Layout cell
{
  pdfio_rect_t	input_cell,
		*cell = p->layout + layout;
					// Layout cell
  bool		out_turn;		// Output page gets turned via /Rotate
  pdfio_rect_t	irect;			// Input page rectangle
  double	cwidth,			// Cell width
		cheight,		// Cell height
		scaling;		// Scaling factor
  int		page_rotate,		// Input page's own /Rotate (0/90/180/270)
		effective_rotate;	// page_rotate plus any auto-fit 90 degree turn
  pdfio_rect_t	raw_box,		// Input page rect, moved to the origin
		visual_box,		// raw_box after page_rotate only (fit decision)
		final_box;		// raw_box after effective_rotate (layout)
  double	final_iwidth,		// Input page width after effective_rotate
		final_iheight;		// Input page height after effective_rotate
  bool		fit_swap;		// Does an extra 90 degree turn fit the cell better?
  pdfio_matrix_t cm = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } },		// Cell transform matrix
		rotate_m = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } },	// effective_rotate as a rotation matrix
		scale_m = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } },	// Uniform scale by "scaling"
		translate_m = { { 1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, 0.0 } };	// A translation step of the composition below
  size_t	i,			// Looping var
		count;			// Number of input page streams
  pdfio_stream_t *st;			// Input page stream
  char		buffer[65536],		// Copy buffer
		*bufptr,		// Pointer into buffer
		*bufstart,		// Start of current sequence
		*bufend,		// End of buffer
		name[256],		// Name buffer
		*nameptr;		// Pointer into name
  ssize_t	bytes;			// Bytes read
  const char	*resname;		// Resource name


  // Skip if this cell is empty...
  if (!outpage->input[layout])
    return;

  out_turn = p->num_layout == 1 && p->out_rotate != 0 &&
    (turn_matches_page(p->out_rotate, outpage->input[layout]) ||
     keep_page_upright(p, outpage->input[layout], &outpage->media));

  if (out_turn)
  {
    // The output page gets turned via /Rotate (see prepare_documents()):
    // center the input page as it is on the (turned) sheet and let
    // /Rotate do the turn, like libcupsfilters 2.1.x...
    input_cell = outpage->media;
    cell = &input_cell;
  }
  else if ((!p->options->pagesize_requested ||
       p->options->print_scaling == CF_FILTER_SCALING_NONE) &&
      p->num_layout == 1)
  {
    // Single page per sheet with no page size requested or no scaling:
    // place the input page on the whole sheet, not just the printable
    // area, like the fast-copy path does...
    input_cell = outpage->media;
    cell = &input_cell;

    // If the page gets scaled to fit, keep it inside the margins of the
    // sheet, as long as they leave any space.  With the default scaling a
    // page which has the size of its sheet stays 1:1...
    if (p->options->print_scaling == CF_FILTER_SCALING_FIT &&
	outpage->crop.x1 < outpage->crop.x2 &&
	outpage->crop.y1 < outpage->crop.y2 &&
	(!p->auto_fit ||
	 !page_fills_sheet(outpage->input[layout], &outpage->media) ||
	 page_across_sheet(p, outpage->input[layout], &outpage->media)))
      cell = &outpage->crop;
  }

  // Save state for this cell...
  pdfioContentSave(outpage->output);

  // Clip to cell...
  if (getenv("IPPTRANSFORM_DEBUG"))
  {
    // Draw a box around the cell for debugging...
    pdfioContentSetStrokeColorDeviceGray(outpage->output, 0.0);
    pdfioContentPathRect(outpage->output, cell->x1, cell->y1, cell->x2 - cell->x1, cell->y2 - cell->y1);
    pdfioContentStroke(outpage->output);
  }

  if (strcmp(p->options->page_border, "none"))
  {
    pdfioContentSetStrokeColorDeviceGray(outpage->output, 0.0);
    if (!strcmp(p->options->page_border, "single-thick"))
      pdfioContentSetLineWidth(outpage->output, 2.0);
    else if (!strcmp(p->options->page_border, "double"))
    {
      pdfioContentSetLineWidth(outpage->output, 0.5);
      pdfioContentPathRect(outpage->output, cell->x1 + 2, cell->y1 + 2, cell->x2 - cell->x1 - 4, cell->y2 - cell->y1 - 4);
    }
    else if (!strcmp(p->options->page_border, "double-thick"))
    {
      pdfioContentSetLineWidth(outpage->output, 2.0);
      pdfioContentPathRect(outpage->output, cell->x1 + 4, cell->y1 + 4, cell->x2 - cell->x1 - 8, cell->y2 - cell->y1 - 8);
    }
    else // single
      pdfioContentSetLineWidth(outpage->output, 1.0);

    pdfioContentPathRect(outpage->output, cell->x1, cell->y1, cell->x2 - cell->x1, cell->y2 - cell->y1);
    pdfioContentStroke(outpage->output);
  }

  pdfioContentPathRect(outpage->output, cell->x1, cell->y1, cell->x2 - cell->x1, cell->y2 - cell->y1);
  pdfioContentClip(outpage->output, false);
  pdfioContentPathEnd(outpage->output);

  // Transform input page to output cell...
  if (!page_get_rect(outpage->input[layout], "CropBox", &irect))
  {
    // No crop box, use media box...
    if (!page_get_rect(outpage->input[layout], "MediaBox", &irect))
    {
      // No media box, use output page size...
      irect = p->media;
    }
  }

  cwidth  = cell->x2 - cell->x1;
  cheight = cell->y2 - cell->y1;

  // The input page's own /Rotate (inherited from its Pages node) says how a
  // viewer displays it; since this content stream is copied into a fresh
  // output page that doesn't carry that /Rotate along, bake the equivalent
  // rotation into the transform instead, same as the already-established
  // rotation handling for annotations (matrix_rotatex90() et al).
  page_rotate = ((page_get_rotate(outpage->input[layout]) % 360) + 360) % 360;

  raw_box.x1 = 0.0;
  raw_box.y1 = 0.0;
  raw_box.x2 = irect.x2 - irect.x1;
  raw_box.y2 = irect.y2 - irect.y1;

  // Decide whether an additional 90 degree turn fits the cell better, using
  // the page's real (post-/Rotate) visual dimensions -- a landscape page
  // saved with a portrait MediaBox and /Rotate 90 is still landscape for
  // this decision, not portrait.
  // /Rotate turns the page clockwise, matrix_rotatex90() counter-clockwise.
  matrix_rotatex90(rotate_m, -page_rotate);
  visual_box = matrix_transform_rect(rotate_m, raw_box);

  // Turn the content to fit the cell better only when "pdfAutoRotate"
  // allows it (the default, unless an orientation is requested), or when
  // the printer has the size of the page only in the other orientation...
  fit_swap = (p->options->pdf_auto_rotate ||
	      (!p->options->pagesize_requested && p->num_layout == 1)) &&
    (((visual_box.x2 - visual_box.x1) > (visual_box.y2 - visual_box.y1) && cwidth < cheight) ||
     ((visual_box.x2 - visual_box.x1) < (visual_box.y2 - visual_box.y1) && cwidth > cheight));

  effective_rotate = ((fit_swap ? 90 : 0) - page_rotate + 360) % 360;

  if (p->num_layout > 1)
  {
    // Without "pdfAutoRotate" all pages on the sheet get the same turn, see
    // prepare_number_up()...
    if (!p->options->pdf_auto_rotate)
      effective_rotate = (p->layout_turn - page_rotate + 360) % 360;
    else if (p->layout_turn >= 180)
      effective_rotate = (effective_rotate + 180) % 360;
  }

  if (p->num_layout == 1 && p->out_rotate != 0 && !out_turn)
  {
    // The requested orientation does not match the input page, so the
    // sheet could not be turned via /Rotate (prepare_documents()): turn
    // the content the requested way instead, scaled to fit the portrait
    // sheet.  out_rotate is the clockwise sheet turn, the content goes
    // the other way...
    effective_rotate = ((360 - p->out_rotate) - page_rotate + 720) % 360;
    if (fit_swap && p->out_rotate == 180)
      effective_rotate = (effective_rotate + 90) % 360;
  }

  matrix_rotatex90(rotate_m, effective_rotate);
  final_box     = matrix_transform_rect(rotate_m, raw_box);
  final_iwidth  = final_box.x2 - final_box.x1;
  final_iheight = final_box.y2 - final_box.y1;

  scaling = cwidth / final_iwidth;
  if (out_turn && scaling > 1.0)
  {
    // Turned via /Rotate: keep the original size, /Rotate maps the page
    // onto the sheet one-to-one...
    scaling = 1.0;
  }
  else if (p->options->print_scaling == CF_FILTER_SCALING_NONE)
  {
    // No scaling, keep the input page at its original size...
    scaling = 1.0;
  }
  else if (p->options->print_scaling == CF_FILTER_SCALING_FILL &&
	   !(p->auto_fill && page_across_sheet(p, outpage->input[layout], &outpage->media)))
  {
    // Scale to fill, but not a page across the sheet if the job did not ask
    // for it, this would cut off half of the page...
    if ((final_iheight * scaling) < cheight)
      scaling = cheight / final_iheight;
  }
  else
  {
    // Scale to fit...
    if ((final_iheight * scaling) > cheight)
      scaling = cheight / final_iheight;
  }

  // Compose the full transform: move the input page's own box to the
  // origin, apply the rotation, slide the rotated box back so its own
  // lower-left corner is at the origin again (matrix_transform_rect()
  // already told us where that ended up), scale, then center in the
  // cell. Each step is applied in that order (matrix_concat(out, A, B)
  // means "apply B, then A").
  matrix_translate(translate_m, -irect.x1, -irect.y1);
  matrix_concat(cm, rotate_m, translate_m);

  matrix_translate(translate_m, -final_box.x1, -final_box.y1);
  matrix_concat(cm, translate_m, cm);

  matrix_scale(scale_m, scaling, scaling);
  matrix_concat(cm, scale_m, cm);

  matrix_translate(translate_m,
		    cell->x1 + 0.5 * (cwidth - final_iwidth * scaling),
		    cell->y1 + 0.5 * (cheight - final_iheight * scaling));
  matrix_concat(cm, translate_m, cm);

  if (p->logfunc)
    p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Page %u, cell %u/%u, cm=[%g %g %g %g %g %g], input=%p", (unsigned)(outpage - p->outpages + 1), (unsigned)layout + 1, (unsigned)p->num_layout, cm[0][0], cm[0][1], cm[1][0], cm[1][1], cm[2][0], cm[2][1], (void *)outpage->input[layout]);


  pdfioContentMatrixConcat(outpage->output, cm);

  // Clip to the input box, like a viewer does.  The matrix above already
  // moved its lower-left corner to the origin...
  pdfioContentPathRect(outpage->output, irect.x1, irect.y1, irect.x2 - irect.x1, irect.y2 - irect.y1);
  pdfioContentClip(outpage->output, false);
  pdfioContentPathEnd(outpage->output);

  // Copy content streams...
  for (i = 0, count = pdfioPageGetNumStreams(outpage->input[layout]); i < count; i ++)
  {
    if (p->logfunc)
      p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Opening content stream %u/%u...", (unsigned)i + 1, (unsigned)count);

    if ((st = pdfioPageOpenStream(outpage->input[layout], i, true)) != NULL)
    {
      if (p->logfunc)
        p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Opened stream %u, resmap[%u]=%p", (unsigned)i + 1, (unsigned)layout, (void *)outpage->resmap[layout]);

      // Separate this stream from the previous content so tokens at the
      // boundary don't merge (e.g. "Q" + "Q" -> "QQ", Issue #293)...
      pdfioStreamPuts(outpage->output, "\n");

      if (outpage->resmap[layout])
      {
        // Need to map resource names (while skipping literal strings and
        // inline-image payloads between BI..ID..EI)...
        bool in_inline_dict = false;
        bool in_inline_data = false;
        int  bi_match = 0;
        int  id_match = 0;
        int  ei_match = 0;
        char prev_ch = ' ';

	while ((bytes = pdfioStreamRead(st, buffer, sizeof(buffer))) > 0)
	{
	  for (bufptr = buffer, bufstart = buffer, bufend = buffer + bytes; bufptr < bufend;)
	  {
            unsigned char cur = (unsigned char)*bufptr;
            bool is_delim = (cur == '\0' || strchr("<>(){}[]/% \t\n\r\f", cur) != NULL);
            bool is_ws = (cur == ' ' || cur == '\t' || cur == '\n' || cur == '\r' || cur == '\f' || cur == '\0');
            bool prev_delim = (prev_ch == '\0' || strchr("<>(){}[]/% \t\n\r\f", (unsigned char)prev_ch) != NULL);
            bool prev_ws = (prev_ch == ' ' || prev_ch == '\t' || prev_ch == '\n' || prev_ch == '\r' || prev_ch == '\f' || prev_ch == '\0');

            if (in_inline_data)
            {
              if (ei_match == 2)
              {
                if (is_delim)
                {
                  in_inline_data = false;
                  ei_match = 0;
                }
                else
                  ei_match = 0;
              }
              if (in_inline_data)
              {
                if (ei_match == 1)
                {
                  if (cur == 'I')
                    ei_match = 2;
                  else if (prev_ws && cur == 'E')
                    ei_match = 1;
                  else
                    ei_match = 0;
                }
                else if (prev_ws && cur == 'E')
                  ei_match = 1;

                prev_ch = *bufptr++;
                continue;
              }
            }

            if (!in_inline_dict)
            {
              if (bi_match == 2)
              {
                if (is_delim)
                  in_inline_dict = true;
                bi_match = 0;
              }
              if (bi_match == 1 && cur == 'I')
                bi_match = 2;
              else if (!in_inline_dict && prev_delim && cur == 'B')
                bi_match = 1;
              else
                bi_match = 0;
            }
            else
            {
              if (id_match == 2)
              {
                if (is_ws)
                {
                  in_inline_dict = false;
                  in_inline_data = true;
                  id_match = 0;
                  ei_match = 0;
                  prev_ch = *bufptr++;
                  continue;
                }
                id_match = 0;
              }
              if (id_match == 1 && cur == 'D')
                id_match = 2;
              else if (prev_delim && cur == 'I')
                id_match = 1;
              else
                id_match = 0;
            }

	    if (*bufptr == '/')
	    {
              bi_match = 0;
              id_match = 0;
	      // Start of name...
	      bool done = false;		// Done with name?

	      bufptr ++;
	      pdfioStreamWrite(outpage->output, bufstart, (size_t)(bufptr - bufstart));

              nameptr = name;

              do
              {
		if (bufptr >= bufend)
		{
		  // Read another buffer's worth...
		  if ((bytes = pdfioStreamRead(st, buffer, sizeof(buffer))) <= 0)
		    break;

                  bufptr = buffer;
                  bufend = buffer + bytes;
		}

		if (strchr("<>(){}[]/% \t\n\r", *bufptr))
		{
		  // Delimiting character...
		  done = true;
		}
		else if (*bufptr == '#')
		{
		  int	j,			// Looping var
			ch = 0;			// Escaped character

                  for (j = 0; j < 2; j ++)
                  {
		    bufptr ++;
		    if (bufptr >= bufend)
		    {
		      // Read another buffer's worth...
		      if ((bytes = pdfioStreamRead(st, buffer, sizeof(buffer))) <= 0)
			break;

		      bufptr = buffer;
		      bufend = buffer + bytes;
		    }

		    if (!isxdigit(*bufptr & 255))
		      break;
		    else if (isdigit(*bufptr))
		      ch = (ch << 4) | (*bufptr - '0');
		    else
		      ch = (ch << 4) | (tolower(*bufptr) - 'a' + 10);
		  }

                  if (nameptr < (name + sizeof(name) - 1))
                  {
                    // Save escaped character...
                    *nameptr++ = (char)ch;
		    bufptr ++;
		  }
		  else
		  {
		    // Not enough room...
		    break;
		  }
		}
		else if (nameptr < (name + sizeof(name) - 1))
		{
		  // Save literal character...
		  *nameptr++ = *bufptr++;
		}
		else
		{
		  // Not enough room...
		  break;
		}
	      }
	      while (!done);

              bufstart = bufptr;
	      *nameptr = '\0';

	      // See if it needs to be mapped...
	      if ((resname = pdfioDictGetName(outpage->resmap[layout], name)) == NULL)
		resname = name;

	      pdfioStreamPuts(outpage->output, resname);
              prev_ch = ' ';
	    }
	    else if (*bufptr == '(')
	    {
              bi_match = 0;
              id_match = 0;
	      // Skip string...
	      bool	done = false;		// Are we done yet?
	      int	parens = 0;		// Number of parenthesis

	      // Skip the opening parenthesis; each branch below advances past
	      // the character it looked at...
	      bufptr ++;

	      do
	      {
		if (bufptr >= bufend)
		{
		  // Save what has been skipped so far...
		  pdfioStreamWrite(outpage->output, bufstart, (size_t)(bufptr - bufstart));
		  bufstart = bufptr;

                  // Read another buffer's worth...
		  if ((bytes = pdfioStreamRead(st, buffer, sizeof(buffer))) <= 0)
		    break;

		  bufptr   = buffer;
		  bufstart = buffer;
		  bufend   = buffer + bytes;
		}

		if (*bufptr == ')')
		{
		  if (parens > 0)
		    parens --;
		  else
		    done = true;

		  bufptr ++;
		}
		else if (*bufptr == '(')
		{
		  parens ++;
		  bufptr ++;
		}
		else if (*bufptr == '\\')
		{
		  // Skip escaped character...
		  bufptr ++;

		  if (bufptr >= bufend)
		  {
		    // Save what has been skipped so far...
		    pdfioStreamWrite(outpage->output, bufstart, (size_t)(bufptr - bufstart));
		    bufstart = bufptr;

		    // Read another buffer's worth...
		    if ((bytes = pdfioStreamRead(st, buffer, sizeof(buffer))) <= 0)
		      break;

		    bufptr   = buffer;
		    bufstart = buffer;
		    bufend   = buffer + bytes;
		  }

                  bufptr ++;
		}
		else
		{
		  bufptr ++;
		}
	      }
	      while (!done);
              prev_ch = ')';
	    }
	    else
	    {
	      // Skip one character...
              prev_ch = *bufptr++;
	    }
	  }

	  if (bufptr > bufstart)
	  {
	    // Write the remainder...
	    pdfioStreamWrite(outpage->output, bufstart, (size_t)(bufptr - bufstart));
	  }
	}
      }
      else
      {
        // Copy page stream verbatim...
        while ((bytes = pdfioStreamRead(st, buffer, sizeof(buffer))) > 0)
          pdfioStreamWrite(outpage->output, buffer, (size_t)bytes);
      }

      pdfioStreamClose(st);

      if (bytes < 0)
      {
        outpage->copy_failed = true;
        return;
      }
    }
    else
    {
      outpage->copy_failed = true;
      return;
    }
  }

  // Restore state...
  pdfioStreamPuts(outpage->output, "\n");
  pdfioContentRestore(outpage->output);

  if (p->options->page_label[0])
    draw_page_label(outpage->output, p->options->page_label, cell);
}


//
// 'prepare_documents()' - Prepare one or more documents for printing.
//
// This function generates a single PDF file containing the union of the input
// documents and any job sheets.
//

static bool				// O - `true` on success, `false` on failure
prepare_documents(
    size_t           num_documents,	// I - Number of input documents
    xform_document_t *documents,	// I - Input documents
    cf_filter_options_t  *options,	// I - IPP options
    char             *outfile,		// I - Output filename buffer
    size_t           outsize,		// I - Output filename buffer size
    bool             generate_copies,	// I - Generate copies in output PDF?
    int              num_job_options,	// I - Number of job options
    cups_option_t    *job_options,	// I - Job options and attributes
    cf_filter_data_t *data)		// I - Filter data for logging
{
  bool			ret = false;	// Return value
  int			copies;		// Number of copies
  size_t		page_copies,	// Copies of each page
			i;		// Looping var
  xform_prepare_t	*p;		// Preparation data (3.6 MB, so not on
					// the stack: threads have small stacks)
  xform_document_t	*d;		// Current document
  xform_page_t		*outpage;	// Current output page
  int			outdir;		// Output direction
  bool			reverse_order;	// Should output be in reverse order?
  size_t		layout;		// Layout cell
  int			document;	// Document number
  int			page;		// Current page number
  bool			duplex = !strncmp(options->sides, "two-sided-", 10);
					// Doing two-sided printing?
  bool			document_large = false;
					// Any input page larger than the media?
  const char		*val;		// Option value
  pdfio_file_t *flattened_pdf;
  char          flattened_pdf_file[1024];
  int		outfd;			// Output temporary file
  int		out_rotate = 0;		// /Rotate value for the output pages

  // "orientation-requested" and "landscape" turn the output pages, like
  // libcupsfilters 2.1.x did; the content stays upright on the portrait
  // page and a viewer (or rasterizer) turns the sheet...
  if (options->orientation_requested == CF_FILTER_ORIENT_LANDSCAPE)
    out_rotate = 270;
  else if (options->orientation_requested == CF_FILTER_ORIENT_REVERSE_LANDSCAPE)
    out_rotate = 90;
  else if (options->orientation_requested == CF_FILTER_ORIENT_REVERSE_PORTRAIT)
    out_rotate = 180;

  // "landscape" turns in the printer's preferred direction...
  if (out_rotate == 270 &&
      cupsGetOption("landscape", num_job_options, job_options) != NULL &&
      (val = cfIPPAttrEnumValForPrinter(data->printer_attrs, data->job_attrs,
					"landscape-orientation-requested-preferred")) != NULL &&
      !strcmp(val, "5"))
    out_rotate = 90;

  // Initialize data for preparing input files for transform...
  if ((p = calloc(1, sizeof(xform_prepare_t))) == NULL)
  {
    if (data->logfunc)
      data->logfunc(data->logdata, CF_LOGLEVEL_ERROR,
		    "cfFilterPDFToPDF: Unable to allocate memory");
    return (false);
  }

  p->has_form = false;
  p->has_annotations = false;
  p->options = options;
  p->logfunc = data->logfunc;
  p->logdata = data->logdata;
  p->errors  = cupsArrayNew(NULL, NULL, NULL, 0, (cups_acopy_cb_t)strdup, (cups_afree_cb_t)free);
  p->out_rotate = out_rotate;		// copy_page() needs the requested turn

  media_to_rect(&options->media, &p->media, &p->crop);
  if (options->page_width_pt > 0.0f && options->page_height_pt > 0.0f)
  {
    p->media.x2 = options->page_width_pt;
    p->media.y2 = options->page_height_pt;
    p->crop.x1 = options->page_left_pt;
    p->crop.y1 = options->page_bottom_pt;
    p->crop.x2 = options->page_width_pt - options->page_right_pt;
    p->crop.y2 = options->page_height_pt - options->page_top_pt;
  }

  set_page_margins(options, num_job_options, job_options, &p->media, &p->crop);

  // No back side transform here: as in the former QPDF-based implementation
  // (2.1.x), the back side orientation of duplex sheets
  // (cfGetBackSideOrientation()) is applied by the rasterizing filters
  // (Ghostscript, pdftoraster, pwgtoraster, ...), and only for raster PDLs.
  // Applying it here as well would transform the back sides twice.

  // Write via a callback: PDFio then uses a plain cross-reference table,
  // which write_output() can shift when it inserts the pdftopdf comments
  if ((outfd = cupsCreateTempFd(NULL, NULL, outfile, outsize)) < 0)
  {
    cupsArrayDelete(p->errors);
    free(p);
    return (false);
  }

  if ((p->pdf = pdfioFileCreateOutput(pdfio_output_cb, &outfd, "1.7", &p->media, &p->media, pdfio_error_cb, p)) == NULL)
  {
    close(outfd);
    unlink(outfile);
    cupsArrayDelete(p->errors);
    free(p);
    return (false);
  }

  // Loop through the input documents to count pages, etc.
  for (i = num_documents, d = documents, document = 1, page = 1; i > 0; i --, d ++, document ++)
  {
    p->document = document;
    if (p->logfunc)
      p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Preparing document %d: '%s' (%s)", document, d->filename, d->format);

    if (!strcmp(d->format, "application/pdf"))
    {
      // PDF file...
      d->pdf_filename = d->filename;
    }

    if (p->logfunc)
      p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Opening prepared document %d: '%s'.", document, d->pdf_filename);

    if ((d->pdf = pdfioFileOpen(d->pdf_filename, pdfio_password_cb, &document, pdfio_error_cb, p)) == NULL)
      goto done;

    p->inpdf = d->pdf;

    //code for figuring if the File has AcroForm/Annotations
    pdfio_dict_t *catalogDict = pdfioFileGetCatalog(d->pdf);
    if(catalogDict)
    {
      if(pdfioDictGetType(catalogDict, "AcroForm") != PDFIO_VALTYPE_NONE)
      {
	pdfio_dict_t *Acroform_Dict = pdfioDictGetDict(catalogDict, "AcroForm");
	if(pdfioDictGetBoolean(Acroform_Dict, "NeedAppearances") == true)
	{
	  p->needAppearances = true;
 	  if (p->logfunc)
 	    p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: PDF has Acroform, and NeedAppearances value is true");
	}
	else
	{
	  p->needAppearances = false;
 	  if (p->logfunc)
 	    p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: PDF has Acroform, and NeedAppearances value is false");
	}

	if(pdfioDictGetType(Acroform_Dict, "Fields") != PDFIO_VALTYPE_NONE)
	{
	  pdfio_array_t *fieldsArray = pdfioDictGetArray(Acroform_Dict, "Fields");
	  if(fieldsArray && pdfioArrayGetSize(fieldsArray) > 0)
	  {
	    p->has_form = true;
 	    if (p->logfunc)
 	      p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: PDF contains interactive form fields");
	  }
	}
      }

      size_t npages = pdfioFileGetNumPages(d->pdf);
      for (size_t pg = 0; pg < npages; pg++)
      {
	pdfio_obj_t *page = pdfioFileGetPage(d->pdf, pg);
	pdfio_dict_t *page_dict = pdfioObjGetDict(page);
	pdfio_array_t *annots = pdfioDictGetArray(page_dict, "Annots");
	if (annots && pdfioArrayGetSize(annots) > 0)
	{
          if (p->logfunc)
            p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: page %zu: Contains annotations", pg+1);
	  if(p->has_form == true)
          {
            if (p->logfunc)
              p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Page doesn't have form");
          }
          p->has_annotations = true;
       	}
      }
    }

    if (p->has_form || p->has_annotations)
    {
      if ((flattened_pdf = pdfioFileCreateTemporary(flattened_pdf_file, sizeof(flattened_pdf_file), "1.7", &p->media, &p->media, pdfio_error_cb, p)) == NULL)
	goto done;

      xform_page_ext_t *flattened_page = (xform_page_ext_t*)malloc(sizeof(xform_page_ext_t));
      if (!flattened_page)
      {
        pdfioFileClose(flattened_pdf);
        unlink(flattened_pdf_file);
        goto done;
      }
      flattened_page->pdf = flattened_pdf;
      flattened_page->logfunc = p->logfunc;
      flattened_page->logdata = p->logdata;
      size_t npages = pdfioFileGetNumPages(d->pdf);

      flattened_page->input = (pdfio_obj_t**)malloc(npages * sizeof(pdfio_obj_t*));
      if (npages && !flattened_page->input)
      {
        free(flattened_page);
        pdfioFileClose(flattened_pdf);
        unlink(flattened_pdf_file);
        goto done;
      }

      for (size_t pg = 0; pg < npages; pg++)
      {
        flattened_page->input[pg] = pdfioFileGetPage(d->pdf, (size_t)(pg));
      }

      for (size_t pg = 0; pg < npages; pg++)
      {
	pdfio_dict_t	*resdict;	// Resources dictionary
	pdfio_rect_t	mediabox,	// Input page MediaBox
			cropbox;	// Input page CropBox
	int		rotate;		// Input page Rotate

	flattened_page->pagedict = pdfioDictCreate(flattened_pdf);
	flattened_page->resdict  = pdfioDictCreate(flattened_pdf);

	// The flattened page is an intermediate copy of the input page, so it
	// keeps the input page's geometry; the output media size is applied
	// later when the page is laid out on the sheet...
	if (!page_get_rect(flattened_page->input[pg], "MediaBox", &mediabox))
	  mediabox = p->media;
	if (!page_get_rect(flattened_page->input[pg], "CropBox", &cropbox))
	  cropbox = mediabox;
	rotate = page_get_rotate(flattened_page->input[pg]);

	pdfioDictSetRect(flattened_page->pagedict, "CropBox", &cropbox);
	pdfioDictSetRect(flattened_page->pagedict, "MediaBox", &mediabox);
	if (rotate)
	  pdfioDictSetNumber(flattened_page->pagedict, "Rotate", rotate);
	pdfioDictSetDict(flattened_page->pagedict, "Resources", flattened_page->resdict);
	pdfioDictSetName(flattened_page->pagedict, "Type", "Page");

        if (!flattened_page->input[pg])
	  continue;
       
       	flattened_page->restype = NULL;
       
       	if ((resdict = page_get_resources(flattened_page->input[pg])) != NULL)
	    pdfioDictIterateKeys(resdict, (pdfio_dict_cb_t)page_ext_dict_cb, flattened_page);
        else if (p->logfunc)
          p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: No Resources for page %u.", (unsigned)pg);

	flattened_page->output = NULL;
	if (!flatten_pdf(p, flattened_page, pg, an_print, an_hidden))
	{
	  if (flattened_page->output)
	    pdfioStreamClose(flattened_page->output);
	  pdfioFileClose(flattened_pdf);
	  unlink(flattened_pdf_file);
	  free(flattened_page->input);
	  free(flattened_page);
	  if (p->logfunc)
	    p->logfunc(p->logdata, CF_LOGLEVEL_ERROR,
		      "cfFilterPDFToPDF: Unable to flatten content for page %u.",
		      (unsigned)pg + 1);
	  goto done;
	}

	if (flattened_page->output)
	  pdfioStreamClose(flattened_page->output);
      }

      pdfioFileClose(d->pdf);
      pdfioFileClose(flattened_pdf);
      free(flattened_page->input);
      free(flattened_page);
      snprintf(d->tempfile, sizeof(d->tempfile), "%s", flattened_pdf_file);

      if ((d->pdf = pdfioFileOpen(flattened_pdf_file, NULL, &documents, pdfio_error_cb, p)) == NULL)
      goto done;
      p->inpdf = d->pdf;
    }

    if (options->multiple_document_handling < CF_FILTER_HANDLING_SINGLE_DOCUMENT)
    {
      d->first_page = 1;
      d->last_page  = (int)pdfioFileGetNumPages(d->pdf);
    }
    else
    {
      d->first_page = page;
      d->last_page  = page + (int)pdfioFileGetNumPages(d->pdf) - 1;
    }

    if (p->logfunc)
      p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Document %d: pages %d to %d.", document, d->first_page, d->last_page);

    while (page <= d->last_page)
    {
      if (options->multiple_document_handling < CF_FILTER_HANDLING_SINGLE_DOCUMENT)
      {
        if (_cfFilterOptionsIsInputPageInRange(options, page - d->first_page + 1))
          d->num_pages ++;
      }
      else if (_cfFilterOptionsIsInputPageInRange(options, page))
      {
        d->num_pages ++;
      }

      page ++;
    }

    // With separate documents every document (except the last one, after
    // which nothing follows that has to start on a new sheet) has to
    // start on a new sheet when printing two-sided, so pad it to an even
    // number of pages.  Padding the last document would add a blank back
    // side after its last page, which the printer should not print...
    if (i > 1 && (d->last_page & 1) && duplex && options->multiple_document_handling != CF_FILTER_HANDLING_SINGLE_DOCUMENT)
    {
      d->last_page ++;
      page ++;
    }

    if (i > 1 && (d->num_pages & 1) && duplex && options->multiple_document_handling != CF_FILTER_HANDLING_SINGLE_DOCUMENT)
      d->num_pages ++;

    p->num_inpages += d->num_pages;
  }

  prepare_number_up(p, pdfioFileGetPage(documents[0].pdf, 0));

  // Prepare output pages...
  prepare_pages(p, num_documents, documents);

  // Check whether any of the pages that actually get printed is too
  // large for the output media, for the print-scaling=auto/auto-fit
  // decision below, like the QPDF-based pdftopdf of libcupsfilters 2.1.x
  // did. Only the pages left after the page ranges count, and the check
  // is not needed when the scaling mode is fixed anyway...
  if (options->print_scaling == CF_FILTER_SCALING_AUTO ||
      options->print_scaling == CF_FILTER_SCALING_AUTO_FIT)
  {
    for (i = p->num_outpages, outpage = p->outpages; i > 0; i --, outpage ++)
      for (layout = 0; layout < p->num_layout; layout ++)
      {
	if (page_larger_than_media(outpage->input[layout], &p->media))
	  document_large = true;
	else if (p->num_layout == 1 && out_rotate != 0 &&
		 !turn_matches_page(out_rotate, outpage->input[layout]))
	{
	  // The requested orientation does not match this page, so the
	  // content gets turned instead of the sheet: it then counts as
	  // too large when its turned footprint sticks out of the media,
	  // otherwise it would get clipped.  Upside down it can still get
	  // turned by 90 degrees to fit, see copy_page()...
	  pdfio_rect_t media = page_media(p, data->printer_attrs, outpage->input[layout]);

	  if (out_rotate == 180 && (options->pdf_auto_rotate || !options->pagesize_requested))
	  {
	    if (page_larger_than_media(outpage->input[layout], &media))
	      document_large = true;
	  }
	  else if (page_larger_turned(out_rotate, outpage->input[layout], &media))
	    document_large = true;
	}
      }
  }

  // Resolve "print-scaling=auto" and "print-scaling=auto-fit" like the
  // QPDF-based pdftopdf filter of libcupsfilters 2.1.x did: when the
  // pages of the document fit on the output media (with 2% tolerance,
  // in either orientation) and the client did not request exact
  // attribute fidelity, keep them at their original size, only centered
  // on the sheet, and let the printer's hardware margins crop what
  // sticks out. Only scale the pages when the document is too large
  // for the media, or to fill the page when the printer's printable
  // area is the whole page...
  if (options->print_scaling == CF_FILTER_SCALING_AUTO ||
      options->print_scaling == CF_FILTER_SCALING_AUTO_FIT)
  {
    bool	margin_defined =		// Printable area smaller than media?
		  (p->crop.x1 > 0.0 || p->crop.y1 > 0.0 ||
		   p->crop.x2 < p->media.x2 || p->crop.y2 < p->media.y2);
    bool	fidelity =		// Exact attribute fidelity requested?
		  ((val = cupsGetOption("ipp-attribute-fidelity",
					num_job_options, job_options)) != NULL &&
		   is_true(val));

    if (fidelity || document_large)
    {
      if (options->print_scaling == CF_FILTER_SCALING_AUTO && !margin_defined)
      {
	options->print_scaling = CF_FILTER_SCALING_FILL;
	p->auto_fill = true;
      }
      else
      {
	options->print_scaling = CF_FILTER_SCALING_FIT;
	p->auto_fit = !fidelity;
      }

      if (p->logfunc)
	p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG,
		  "cfFilterPDFToPDF: %s, scaling pages to %s the %s.",
		  fidelity ?
		      "Exact attribute fidelity requested" :
		      "Pages too large for output page size",
		  options->print_scaling == CF_FILTER_SCALING_FILL ? "fill" : "fit",
		  options->print_scaling == CF_FILTER_SCALING_FILL ? "page" : "printable area");
    }
    else
    {
      // Do not scale, only center the pages on the sheet and let the
      // printer's hardware margins crop (cropfit). This must not take
      // the fast-copy path below, as there the pages would keep their
      // own size instead of getting centered on the output media...
      options->print_scaling = CF_FILTER_SCALING_NONE;
      p->auto_cropfit = true;

      if (p->logfunc)
	p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG,
		  "cfFilterPDFToPDF: Pages fit output page size, no scaling, centering, crop if needed.");
    }
  }

  // When doing N-up or booklet printing, the default is to scale to fit unless
  // fill is explicitly chosen...
  if (p->num_layout > 1 && options->print_scaling != CF_FILTER_SCALING_FILL)
    options->print_scaling = CF_FILTER_SCALING_FIT;

  // Do the pages need to come out in reverse order?  If the job asks for an
  // output order, page delivery, or output bin, this decides.  Otherwise use
  // the printer's default output bin and how it stacks the pages, as the
  // QPDF-based pdftopdf did, so that printers with only a face-up output bin
  // get the pages in reverse order by default.
  if (output_order_requested(options, num_job_options, job_options))
  {
    reverse_order = !strcmp(options->output_bin, "face-up");
    if (options->page_delivery >= CF_FILTER_DELIVERY_REVERSE_ORDER_FACE_DOWN)
      reverse_order = !reverse_order;

    if (options->reverse_order)
      reverse_order = true;
  }
  else
    reverse_order = cfIPPReverseOutput(data->printer_attrs,
				       data->job_attrs) != 0;

  if (p->logfunc)
    p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG,
	      "cfFilterPDFToPDF: Output order: %s",
	      reverse_order ? "reverse" : "normal");

  // With two-sided printing every copy (and the end job sheet) has to start
  // on a new sheet, so the job needs an even number of sides.  Padding the
  // input pages above does not guarantee that once page ranges or number-up
  // are applied, so pad the output pages with a blank page as needed.
  // Only pad when something follows the last page of the document that has
  // to start on a new sheet: the next copy when pdftopdf generates the
  // copies itself, an end job sheet, or in reverse output order the pages
  // before it, which would get paired wrongly on the sheets otherwise.  The
  // last page of a single copy must not get a blank back side added, the
  // printer ejects its sheet after printing it, like the QPDF-based
  // pdftopdf of libcupsfilters 2.1.x, which only inserted filler pages on
  // request ("even-duplex"), for reverse output order, or for copies
  // collated in software...
  if (duplex && (p->num_outpages & 1) && p->num_outpages < XFORM_MAX_PAGES &&
      (options->even_duplex ||
       (reverse_order && p->num_outpages > 1) ||
       (generate_copies && options->copies > 1) ||
       job_sheet_wanted(options->job_sheets, true)))
  {
    p->outpages[p->num_outpages].pdf = p->pdf;
    p->num_outpages ++;
  }

  // Add job-sheets content...
  if (job_sheet_wanted(options->job_sheets, false))
    generate_job_sheets(p);

  // Uncollated copies repeat each page, like the QPDF-based pdftopdf of
  // libcupsfilters 2.1.x did.  Two-sided copies stay collated, so that no
  // copy starts on the back side of the previous one...
  if (generate_copies && options->copies > 1 && !options->collate && !duplex)
  {
    copies      = 1;
    page_copies = (size_t)options->copies;
  }
  else
  {
    copies      = generate_copies ? options->copies : 1;
    page_copies = 1;
  }

  // Copy pages to the output file...
  for (; copies > 0; copies --)
  {
    if (reverse_order)
    {
      outpage = p->outpages + p->num_outpages - 1;
      outdir  = -1;
    }
    else
    {
      outpage = p->outpages;
      outdir  = 1;
    }

    // The fast copy keeps every page at its own size. That is only right
    // when no page size got requested: with print-scaling=none and a
    // requested page size the pages have to be centered on that media
    // without scaling, turned if their orientation does not match, and
    // cropped if they are larger, like crop-to-fit in libcupsfilters
    // 2.1.x. Otherwise a landscape page goes out as a landscape sheet
    // and the rasterizer shrinks it onto the portrait media (Issues #261,
    // #274)...
    if (p->num_layout == 1 &&
        options->print_scaling == CF_FILTER_SCALING_NONE &&
	!options->pagesize_requested &&
	!p->auto_cropfit &&
	!strcmp(options->page_border, "none") && 
	!options->page_label[0] &&
	options->page_left < 0 &&
	options->page_right < 0 &&
	options->page_top < 0 &&
	options->page_bottom < 0 &&
	!options->mirror && 
	options->orientation_requested == CF_FILTER_ORIENT_NONE &&
        !p->has_form &&
  	!p->has_annotations)
    {
      // Simple path - no layout/scaling/rotation of pages so we can just copy the pages quickly.
      if (p->logfunc)
	p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Doing fast copy of pages.");

      for (i = p->num_outpages * page_copies; i > 0; i --, outpage += i % page_copies ? 0 : outdir)
      {
	if (data->iscanceledfunc && (data->iscanceledfunc)(data->iscanceleddata))
	{
	  if (p->logfunc)
	    p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Job canceled");
	  goto done;
	}

	if (outpage->input[0])
	{
	  if (!pdfioPageCopy(p->pdf, outpage->input[0]))
	  {
	    // Do not silently drop the page and report success...
	    if (p->logfunc)
	      p->logfunc(p->logdata, CF_LOGLEVEL_ERROR,
			"cfFilterPDFToPDF: Unable to copy output page %u.",
			(unsigned)(outpage - p->outpages + 1));
	    goto done;
	  }
	}
	else if (outpage->pdf)
	{
	  // Scheduled blank page (two-sided padding), keep it like the
	  // layout path below does...
	  pdfio_dict_t *pagedict = pdfioDictCreate(p->pdf);
					// Page dictionary

	  pdfio_obj_t  *size_page = sheet_size_page(p, outpage);
					// Page which decides about the size
	  pdfio_rect_t bmedia, bcrop;	// Boxes of that page
	  int	       rotate = page_get_rotate(size_page);
					// /Rotate of that page
	  double       user_unit = pdfioDictGetNumber(pdfioObjGetDict(size_page), "UserUnit");
					// /UserUnit of that page

	  if (!page_get_rect(size_page, "MediaBox", &bmedia))
	    bmedia = p->media;
	  if (!page_get_rect(size_page, "CropBox", &bcrop))
	    bcrop = bmedia;
	  if (rotate)
	    pdfioDictSetNumber(pagedict, "Rotate", (double)rotate);
	  if (user_unit > 0.0)
	    pdfioDictSetNumber(pagedict, "UserUnit", user_unit);

	  pdfioDictSetRect(pagedict, "CropBox", &bcrop);
	  pdfioDictSetRect(pagedict, "MediaBox", &bmedia);
	  pdfioDictSetName(pagedict, "Type", "Page");
	  pdfioStreamClose(_cfPDFCreatePage(p->pdf, pagedict));
	}
      }
    }
    else
    {
      // Layout path - merge page resources and do mapping of resources as needed
      pdfio_obj_t *label_font = options->page_label[0] ?
          pdfioFileCreateFontObjFromBase(p->pdf, "Helvetica") : NULL;

      if (p->logfunc)
	p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Doing full layout of %u pages.", (unsigned)p->num_outpages);

      for (i = p->num_outpages * page_copies; i > 0; i --, outpage += i % page_copies ? 0 : outdir)
      {
	pdfio_obj_t	*size_page = sheet_size_page(p, outpage);
					// Page which decides about the size

	if (data->iscanceledfunc && (data->iscanceledfunc)(data->iscanceleddata))
	{
	  if (p->logfunc)
	    p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Job canceled");
	  goto done;
	}

	// Create a page dictionary that merges the resources from each of the
	// input pages...
	if (p->logfunc)
	  p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: Laying out page %u/%u.", (unsigned)(outpage - p->outpages + 1), (unsigned)p->num_outpages);

	outpage->media = page_media(p, data->printer_attrs, size_page);
	if (options->print_scaling == CF_FILTER_SCALING_FIT)
	  outpage->crop = sheet_crop(p, data->printer_attrs, num_job_options, job_options, &outpage->media);

	outpage->pagedict = pdfioDictCreate(p->pdf);
	outpage->resdict  = pdfioDictCreate(p->pdf);
	outpage->logfunc  = p->logfunc;
	outpage->logdata  = p->logdata;

	if (out_rotate && p->num_layout == 1 &&
	    turn_matches_page(out_rotate, size_page) &&
	    (out_rotate == 180 || outpage->media.x2 < outpage->media.y2))
	{
	  // A requested orientation turns the whole page when the input
	  // page already has the turned orientation: the media box gets
	  // the turned dimensions and /Rotate turns it back for the
	  // viewer, like libcupsfilters 2.1.x did.  Otherwise the content
	  // would stick out of the turned sheet and get clipped, so the
	  // page stays unturned and copy_page() rotates the content
	  // instead.  A landscape page on a landscape sheet needs no
	  // turn at all...
	  if (out_rotate != 180)
	  {
	    double tmp = outpage->media.x2;
	    outpage->media.x2 = outpage->media.y2;
	    outpage->media.y2 = tmp;
	  }

	  pdfioDictSetNumber(outpage->pagedict, "Rotate", (double)out_rotate);
	}
	else if (!data->printer_attrs && !options->pagesize_requested &&
		 keep_page_upright(p, size_page, &outpage->media))
	{
	  // The sheet is as large as the page and not known to be portrait
	  // only, so /Rotate can do the turn, like in libcupsfilters 2.1.x...
	  pdfioDictSetNumber(outpage->pagedict, "Rotate", (double)out_rotate);
	}

	pdfioDictSetRect(outpage->pagedict, "CropBox", &outpage->media);
	pdfioDictSetRect(outpage->pagedict, "MediaBox", &outpage->media);
	pdfioDictSetDict(outpage->pagedict, "Resources", outpage->resdict);
	pdfioDictSetName(outpage->pagedict, "Type", "Page");

	for (layout = 0; layout < p->num_layout; layout ++)
	{
	  pdfio_dict_t	*resdict;	// Resources dictionary

	  if (!outpage->input[layout])
	    continue;

	  outpage->layout  = layout;
	  outpage->restype = NULL;

          if ((resdict = page_get_resources(outpage->input[layout])) != NULL)
	    pdfioDictIterateKeys(resdict, (pdfio_dict_cb_t)page_dict_cb, outpage);
          else if (p->logfunc)
            p->logfunc(p->logdata, CF_LOGLEVEL_DEBUG, "cfFilterPDFToPDF: No Resources for cell %u.", (unsigned)layout);
	}

	if (outpage->copy_failed)
	{
	  // Do not silently drop page content and report success...
	  if (p->logfunc)
	    p->logfunc(p->logdata, CF_LOGLEVEL_ERROR,
		      "cfFilterPDFToPDF: Unable to copy resources for output page %u.",
		      (unsigned)(outpage - p->outpages + 1));
	  goto done;
	}

	if (label_font)
	{
	  pdfio_dict_t	*fonts;		// Font resources

	  if ((fonts = pdfioDictGetDict(outpage->resdict, "Font")) == NULL)
	  {
	    fonts = pdfioDictCreate(p->pdf);
	    pdfioDictSetDict(outpage->resdict, "Font", fonts);
	  }

	  pdfioDictSetObj(fonts, "pagelabel-font", label_font);
	}

	// Now copy the content streams to build the composite page, using the
	// resource map for any named resources...
	outpage->output = _cfPDFCreatePage(p->pdf, outpage->pagedict);

	// Mirror the whole sheet, so that the cells with their clips, the
	// page borders and the page labels move with the pages...
	if (p->options->mirror)
	{
	  pdfio_matrix_t mirror_matrix = { {-1.0, 0.0}, {0.0, 1.0}, {outpage->media.x2, 0.0} };
	  pdfioContentMatrixConcat(outpage->output, mirror_matrix);
	}

	for (layout = 0; layout < p->num_layout; layout ++)
	{
	  copy_page(p, outpage, layout);
	  if (outpage->copy_failed)
	    break;
	}

	pdfioStreamClose(outpage->output);
	outpage->output = NULL;

	if (outpage->copy_failed)
	{
	  // Do not silently drop page content and report success...
	  if (p->logfunc)
	    p->logfunc(p->logdata, CF_LOGLEVEL_ERROR,
		      "cfFilterPDFToPDF: Unable to copy content for output page %u.",
		      (unsigned)(outpage - p->outpages + 1));
	  goto done;
	}
      }
    }
  }

  // Log the pages in page_log ("PAGE: <page> <copies>") when we are asked
  // to, like the QPDF-based pdftopdf of libcupsfilters 2.1.x did...
  if (p->logfunc && page_logging_wanted(data, num_job_options, job_options))
    for (i = 0; i < p->num_outpages; i ++)
      p->logfunc(p->logdata, CF_LOGLEVEL_CONTROL, "PAGE: %u %d",
		 (unsigned)i + 1, data->copies);

  // Add final job-sheets content...
  if (job_sheet_wanted(options->job_sheets, true))
    generate_job_sheets(p);

  // Add job-error-sheet content as needed...
  if (options->job_error_sheet.report == CF_FILTER_ERROR_REPORT_ALWAYS || (options->job_error_sheet.report == CF_FILTER_ERROR_REPORT_ON_ERROR && p->has_errors))
    generate_job_error_sheet(p);

  ret = true;

  // Finalize the output and return...
  done:
  cupsArrayDelete(p->errors);

  for (i = p->num_outpages, outpage = p->outpages; i > 0; i --, outpage ++)
  {
    if (outpage->output)
      pdfioStreamClose(outpage->output);
  }

  if (!pdfioFileClose(p->pdf))
    ret = false;

  free(p);

  close(outfd);

  if (!ret)
  {
    // Remove temporary file...
    unlink(outfile);
    *outfile = '\0';
  }

  // Close and delete intermediate files...
  for (i = num_documents, d = documents; i > 0; i --, d ++)
  {
    pdfioFileClose(d->pdf);
    if (d->tempfile[0])
      unlink(d->tempfile);
  }

  // Return success/fail status...
  return (ret);
}

//
// 'copy_fd_to_tempfile()' - Coping inputfp data to temp_fp, so that we have a filename, 
//                         as it is required in pdfioFileOpen API.
//
// @private@
//

int                                   // O - 0 on success, -1 on failure
copy_fd_to_tempfile(int inputfd,      // I - Input file descriptor
		    FILE *temp_file,              // I - Temporary output file
		    cf_logfunc_t log,             // I - Log function
		    void *ld)                     // I - Log function data
{
  char buffer[BUFSIZ];
  ssize_t bytes_read, bytes_written;

  while ((bytes_read = read(inputfd, buffer, sizeof(buffer))) > 0)
  {
    bytes_written = fwrite(buffer, 1, bytes_read, temp_file);
    if (bytes_written != bytes_read)
    {
      if (log)
        log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: write to temporary file failed");
      return -1;
    }
  }

  if (bytes_read == -1)
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: Read from inputfd failed");
    return -1;
  }

  return 0;
}

//
// 'write_output()' - Copy the generated PDF to the output, inserting the
//                    comments for the following filters after the header.
//
// PDFio cannot write comments into the header, so they are inserted here,
// and as they move everything behind them, the cross-reference table and
// the "startxref" pointer are shifted by their length.
//

static int				// O - 0 on success, 1 on failure
write_output(const char   *filename,	// I - Generated PDF file
	     int          outputfd,	// I - Output file descriptor
	     int          device_copies,// I - Copies to be made by the device
	     bool         device_collate,// I - Device collates?
	     cf_logfunc_t log,		// I - Log function
	     void         *ld)		// I - Log function data
{
  FILE		*fp;			// Generated PDF file
  char		buffer[8192],		// Line/copy buffer
		comments[256],		// Comments to insert
		*ptr;			// Pointer into buffer
  size_t	bytes,			// Bytes in buffer
		delta;			// Bytes inserted
  long		xref_offset,		// Offset of the cross-reference table
		remaining;		// Bytes before the cross-reference table
  unsigned long	offset;			// Object offset
  unsigned	generation;		// Object generation
  int		startxref = 0;		// Next line holds the xref offset?


  if ((fp = fopen(filename, "rb")) == NULL)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPDFToPDF: Unable to open the generated PDF");
    return (1);
  }

  // Locate the cross-reference table via the pointer at the end of the file
  if (fseek(fp, -64L, SEEK_END) ||
      (bytes = fread(buffer, 1, 64, fp)) < 20)
    goto corrupt;

  buffer[bytes] = '\0';
  for (ptr = buffer + bytes - 9; ptr > buffer; ptr --)
    if (!memcmp(ptr, "startxref", 9))
      break;

  xref_offset = strtol(ptr + 9, NULL, 10);
  if (ptr == buffer || xref_offset <= 0 || fseek(fp, xref_offset, SEEK_SET) ||
      !fgets(buffer, sizeof(buffer), fp) || strcmp(buffer, "xref\n"))
    goto corrupt;

  // Header line and the comments
  rewind(fp);
  if (!fgets(buffer, sizeof(buffer), fp) || strncmp(buffer, "%PDF-", 5))
    goto corrupt;

  snprintf(comments, sizeof(comments),
	   "%% This file was generated by pdftopdf\n"
	   "%%%%PDFTOPDFNumCopies : %d\n"
	   "%%%%PDFTOPDFCollate : %s\n",
	   device_copies, device_collate ? "true" : "false");
  delta = strlen(comments);

  if (write_all(outputfd, buffer, strlen(buffer)) ||
      write_all(outputfd, comments, delta))
    goto fail;

  // Objects: Copied unchanged
  for (remaining = xref_offset - (long)strlen(buffer); remaining > 0;
       remaining -= (long)bytes)
  {
    bytes = (size_t)remaining < sizeof(buffer) ? (size_t)remaining :
                                                 sizeof(buffer);
    if (fread(buffer, 1, bytes, fp) != bytes)
      goto corrupt;
    if (write_all(outputfd, buffer, bytes))
      goto fail;
  }

  // Cross-reference table and trailer: Shift the offsets
  while (fgets(buffer, sizeof(buffer), fp))
  {
    if (strlen(buffer) == 20 && buffer[10] == ' ' && buffer[17] == 'n' &&
	isdigit(buffer[0] & 255))
    {
      offset = strtoul(buffer, NULL, 10) + delta;
      generation = (unsigned)atoi(buffer + 11);
      snprintf(buffer, sizeof(buffer), "%010lu %05u n \n", offset, generation);
    }
    else if (startxref)
    {
      snprintf(buffer, sizeof(buffer), "%ld\n", xref_offset + (long)delta);
      startxref = 0;
    }
    else if (!strcmp(buffer, "startxref\n"))
      startxref = 1;

    if (write_all(outputfd, buffer, strlen(buffer)))
      goto fail;
  }

  fclose(fp);
  return (0);

  corrupt:
  if (log) log(ld, CF_LOGLEVEL_ERROR,
	       "cfFilterPDFToPDF: Generated PDF has no cross-reference table");
  fclose(fp);
  return (1);

  fail:
  if (log) log(ld, CF_LOGLEVEL_ERROR,
	       "cfFilterPDFToPDF: Unable to write the output");
  fclose(fp);
  return (1);
}


//
// 'should_rasterize_output()' - Should cfFilterPDFToPDF() rasterize its output
//                               PDF via "print-as-image"?
//

static bool
should_rasterize_output(
    const cf_filter_options_t *filter_options,
    const cf_filter_data_t    *data)
{
  const char *t;

  if (!filter_options || !filter_options->print_as_image)
    return (false);

  // Match filter.h: only rasterize for PDF/PostScript (or unspecified) output
  // so vendor driver formats (e.g. cupsFilter2 after gstoraster) are left alone.
  t = data ? data->final_content_type : NULL;
  if (!t || !t[0] ||
      !strcasecmp(t, "application/pdf") ||
      !strcasecmp(t, "application/vnd.cups-pdf") ||
      !strcasecmp(t, "application/postscript") ||
      !strcasecmp(t, "application/vnd.cups-postscript"))
    return (true);

  if (data->logfunc)
    data->logfunc(data->logdata, CF_LOGLEVEL_DEBUG,
		  "cfFilterPDFToPDF: print-as-image skipped for final output format (%s)",
		  t);
  return (false);
}


//
// 'needs_pdftopdf_comments()' - Does downstream require %%PDFTOPDF* comments?
//
// application/pdf goes straight to IPP backends (which carry copies=N in IPP),
// whereas application/vnd.cups-pdf, application/postscript, and
// application/vnd.cups-postscript feed another CUPS filter (such as libppd's
// pdftops) that expects "% This file was generated by pdftopdf" and
// "%%PDFTOPDFNumCopies"/"%%PDFTOPDFCollate".
//

static bool
needs_pdftopdf_comments(const cf_filter_data_t *data)
{
  const char *t = data ? data->final_content_type : NULL;

  return (t &&
	  (!strcasecmp(t, "application/vnd.cups-pdf") ||
	   !strcasecmp(t, "application/postscript") ||
	   !strcasecmp(t, "application/vnd.cups-postscript")));
}


//
// 'rasterize_pdf_to_fd()' - Convert a prepared PDF file into a raster-only PDF
//                           written to target_fd (takes ownership of target_fd).
//

static int
rasterize_pdf_to_fd(
    const char                *in_pdf_file,
    int                       target_fd,
    const cf_filter_options_t *filter_options,
    cf_filter_data_t          *data,
    int                       num_options,
    cups_option_t             *options)
{
  cf_logfunc_t	log = data->logfunc;
  void		*ld = data->logdata;
  int		infd = -1,
		ret = 1;

  if (target_fd < 0)
    return (1);

  if ((infd = open(in_pdf_file, O_RDONLY)) < 0)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPDFToPDF: Unable to open prepared PDF \"%s\" for print-as-image: %s",
		 in_pdf_file, strerror(errno));
    close(target_fd);
    return (1);
  }

#ifdef HAVE_GHOSTSCRIPT
  {
    cf_filter_data_t		gs_data = *data;
    cf_filter_out_format_t	outformat = CF_FILTER_OUT_FORMAT_PDF_IMAGE;

    (void)filter_options;
    gs_data.content_type = (char *)"application/pdf";
    gs_data.final_content_type = (char *)"application/pdf";
    gs_data.num_options = num_options;
    gs_data.options = options;

    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterPDFToPDF: Rasterizing PDF via cfFilterGhostscript (PDF_IMAGE)");

    // cfFilterGhostscript() closes both infd and target_fd.
    ret = cfFilterGhostscript(infd, target_fd, 1, &gs_data, &outformat);
    infd = -1;
    target_fd = -1;
  }
#else
  {
    cf_filter_data_t		raster_data = *data;
    cf_filter_out_format_t	pdf_fmt = CF_FILTER_OUT_FORMAT_PDF;
    cups_option_t		*raster_options = NULL;
    int				raster_num_options = 0;
    cups_page_header_t		sample_header;
    cups_array_t		*filter_chain = NULL;
    cf_filter_filter_in_chain_t	pdftoraster_filter = {
      cfFilterPDFToRaster, NULL, (char *)"pdftoraster"
    };
    cf_filter_filter_in_chain_t	pwgtopdf_filter = {
      cfFilterPWGToPDF, &pdf_fmt, (char *)"pwgtopdf"
    };

    for (int i = 0; i < num_options; i ++)
    {
      // Match cfFilterPDFToPDF() / Ghostscript when printer_attrs is NULL:
      // keep the input page size instead of letting pdftoraster resize it.
      if (!data->printer_attrs &&
	  (!strcasecmp(options[i].name, "media") ||
	   !strcasecmp(options[i].name, "media-col") ||
	   !strcasecmp(options[i].name, "media-size") ||
	   !strcasecmp(options[i].name, "PageSize") ||
	   !strcasecmp(options[i].name, "MediaSize")))
	continue;
      raster_num_options = cupsAddOption(options[i].name, options[i].value,
					 raster_num_options, &raster_options);
    }

    if (filter_options->print_as_image_resolution[0] > 0 &&
	filter_options->print_as_image_resolution[1] > 0)
    {
      char resbuf[64];

      snprintf(resbuf, sizeof(resbuf), "%dx%ddpi",
	       filter_options->print_as_image_resolution[0],
	       filter_options->print_as_image_resolution[1]);
      raster_num_options = cupsAddOption("printer-resolution", resbuf,
					 raster_num_options, &raster_options);
    }

    // The pages go into a PDF file, do not turn the back sides
    raster_num_options = cupsAddOption("sides", "one-sided",
				       raster_num_options, &raster_options);

    raster_data.content_type = (char *)"application/pdf";
    raster_data.final_content_type = (char *)"image/pwg-raster";
    raster_data.job_attrs = NULL;
    raster_data.num_options = raster_num_options;
    raster_data.options = raster_options;

    if (data->header)
    {
      // "sides" is not read if there is a sample header
      sample_header = *data->header;
      sample_header.Duplex = CUPS_FALSE;
      raster_data.header = &sample_header;
    }
    else if (!data->printer_attrs)
    {
      ipp_t *tmp_printer_attrs = ippNew();

      if (tmp_printer_attrs)
      {
	cf_filter_data_t	hdr_data = raster_data;
	cups_cspace_t		cspace = -1;

	ippAddBoolean(tmp_printer_attrs, IPP_TAG_PRINTER, "color-supported", 1);
	hdr_data.printer_attrs = tmp_printer_attrs;

	// Resolve color/resolution defaults via cfRasterPrepareHeader() using
	// the temporary color-supported attribute, then keep
	// raster_data.printer_attrs = NULL so cfFilterPDFToRaster() keeps the
	// prepared PDF's own page size (e.g. A4, A4 landscape, or Letter).
	if (cfRasterPrepareHeader(&sample_header, &hdr_data,
				  CF_FILTER_OUT_FORMAT_PWG_RASTER,
				  CF_FILTER_OUT_FORMAT_PWG_RASTER,
				  0, &cspace) == 0)
	{
	  sample_header.cupsPageSize[0] = 0.0f;
	  sample_header.cupsPageSize[1] = 0.0f;
	  sample_header.PageSize[0] = 0;
	  sample_header.PageSize[1] = 0;
	  sample_header.cupsImagingBBox[0] = 0.0f;
	  sample_header.cupsImagingBBox[1] = 0.0f;
	  sample_header.cupsImagingBBox[2] = 0.0f;
	  sample_header.cupsImagingBBox[3] = 0.0f;
	  sample_header.ImagingBoundingBox[0] = 0;
	  sample_header.ImagingBoundingBox[1] = 0;
	  sample_header.ImagingBoundingBox[2] = 0;
	  sample_header.ImagingBoundingBox[3] = 0;
	  sample_header.cupsPageSizeName[0] = '\0';
	  sample_header.cupsWidth = 0;
	  sample_header.cupsHeight = 0;
	  sample_header.cupsBytesPerLine = 0;
	  raster_data.header = &sample_header;
	}
	ippDelete(tmp_printer_attrs);
      }
    }

    filter_chain = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
    if (filter_chain &&
	cupsArrayAdd(filter_chain, &pdftoraster_filter) &&
	cupsArrayAdd(filter_chain, &pwgtopdf_filter))
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterPDFToPDF: Rasterizing PDF via cfFilterChain(pdftoraster -> pwgtopdf)");
      // cfFilterChain() closes both infd and target_fd.
      ret = cfFilterChain(infd, target_fd, 1, &raster_data, filter_chain);
      infd = -1;
      target_fd = -1;
    }

    cupsArrayDelete(filter_chain);
    cupsFreeOptions(raster_num_options, raster_options);
  }
#endif // HAVE_GHOSTSCRIPT

  if (infd >= 0)
    close(infd);
  if (target_fd >= 0)
    close(target_fd);

  if (ret != 0)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPDFToPDF: print-as-image rasterization failed");
    return (1);
  }

  return (0);
}


//
// 'cfFilterPDFToPDF()' - Filter a PDF file and write the processed 
//                      PDF to the output.
//

int                                 // O - Returns 0 on success, 1 on failure
cfFilterPDFToPDF(int inputfd,       // I - Input file descriptor 
		 int outputfd,                  // I - Output file descriptor
		 int inputseekable,             // I - Whether input is seekable
		 cf_filter_data_t *data,        // I - Filter data
		 void *parameters)              // I - Filter parameters 
{
  cf_logfunc_t       log = data->logfunc;
  void               *ld = data->logdata;

  // Temporary output file
  char          pdf_file[1024];

  // Filter configuration and document state
  cf_filter_options_t *filter_options;
  xform_document_t file;

  // Copy/collation behaviour - Hardware(printer) dependent
  bool          device_collate;         // Is collating left to the device?
  int           device_copies;          // Copies delegated to the device
  bool          rasterize;              // Rasterize output PDF ("print-as-image")?

  // General filter State
  int	          ret;                    // Return value 
  int		        num_options = 0;        // Number of job options
  cups_option_t	*options = NULL;        // Job options and attributes

  memset(&file, 0, sizeof(file));

  // Options can come as CUPS options or as job IPP attributes, look at both,
  // as the QPDF-based pdftopdf did
  num_options = cfJoinJobOptionsAndAttrs(data, num_options, &options);

  filter_options = _cfFilterOptionsCreate(data, num_options, options);
  if (!filter_options)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPDFToPDF: Unable to allocate filter options");
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0 && outputfd != inputfd)
      close(outputfd);
    cupsFreeOptions(num_options, options);
    return (1);
  }

  rasterize = should_rasterize_output(filter_options, data);
  device_copies = get_device_copies(data, filter_options, num_options, options,
				    &device_collate);

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterPDFToPDF: copies: %d, device copies: %d, device collate: %s",
	       filter_options->copies, device_copies,
	       device_collate ? "true" : "false");

  char temp_filename[1024];
  int temp_fd = cupsCreateTempFd(NULL, NULL, temp_filename,
				 sizeof(temp_filename));
  if (temp_fd == -1)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPDFToPDF: Unable to create temporary file: %s",
		 strerror(errno));
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0 && outputfd != inputfd)
      close(outputfd);
    _cfFilterOptionsDelete(filter_options);
    cupsFreeOptions(num_options, options);
    return 1;
  }

  // Convert the temp_fd to a FILE* stream
  FILE *inputfp = fdopen(temp_fd, "wb+");
  if (!inputfp) {
      if (log) log(ld, CF_LOGLEVEL_ERROR, "Couldn't convert temp_fd to FILE* stream");
      close(temp_fd);
      if (inputfd >= 0)
        close(inputfd);
      if (outputfd >= 0 && outputfd != inputfd)
        close(outputfd);
      unlink(temp_filename);
      _cfFilterOptionsDelete(filter_options);
      cupsFreeOptions(num_options, options);
      return 1;
  }
  if (copy_fd_to_tempfile(inputfd, inputfp, log, ld) == -1) {
        if (log)
          log(ld, CF_LOGLEVEL_ERROR, "cfFilterPDFToPDF: Failed to copy inputfd to temp file");
        fclose(inputfp);
        if (inputfd >= 0)
          close(inputfd);
        if (outputfd >= 0 && outputfd != inputfd)
          close(outputfd);
        unlink(temp_filename); // Clean up temporary file
        _cfFilterOptionsDelete(filter_options);
        cupsFreeOptions(num_options, options);
        return 1;
    }

  rewind(inputfp); // Rewind the temp_file for reading

  file.filename = temp_filename;
  file.format = "application/pdf";
  file.pdf_filename = temp_filename;

  if (prepare_documents(1, &file, filter_options, pdf_file, sizeof(pdf_file),
			device_copies == 1, num_options, options, data))
  {
    if (rasterize)
    {
      if (needs_pdftopdf_comments(data))
      {
	char		raster_pdf_file[1024];
	struct stat	st;
	int		raster_outfd;

	raster_pdf_file[0] = '\0';
	raster_outfd = cupsCreateTempFd(NULL, NULL, raster_pdf_file,
					sizeof(raster_pdf_file));
	if (raster_outfd < 0)
	{
	  if (log) log(ld, CF_LOGLEVEL_ERROR,
		       "cfFilterPDFToPDF: Unable to create temporary file for print-as-image: %s",
		       strerror(errno));
	  ret = 1;
	}
	else
	{
	  ret = rasterize_pdf_to_fd(pdf_file, raster_outfd, filter_options,
				    data, num_options, options);
	  if (ret == 0 && (stat(raster_pdf_file, &st) != 0 || st.st_size == 0))
	  {
	    if (log) log(ld, CF_LOGLEVEL_ERROR,
			 "cfFilterPDFToPDF: print-as-image produced empty PDF");
	    ret = 1;
	  }
	  if (ret == 0)
	    ret = write_output(raster_pdf_file, outputfd, device_copies,
			       device_collate, log, ld);
	  unlink(raster_pdf_file);
	}
      }
      else
      {
	int dup_outfd = dup(outputfd);

	if (dup_outfd < 0)
	{
	  if (log) log(ld, CF_LOGLEVEL_ERROR,
		       "cfFilterPDFToPDF: Unable to duplicate output descriptor for print-as-image: %s",
		       strerror(errno));
	  ret = 1;
	}
	else
	  ret = rasterize_pdf_to_fd(pdf_file, dup_outfd, filter_options,
				    data, num_options, options);
      }
      unlink(pdf_file);
    }
    else
    {
      ret = write_output(pdf_file, outputfd, device_copies, device_collate,
			 log, ld);
      unlink(pdf_file);
    }
  }
  else
  {
    if (log && (!data->iscanceledfunc ||
		!(data->iscanceledfunc)(data->iscanceleddata)))
      log(ld, CF_LOGLEVEL_ERROR,
	  "cfFilterPDFToPDF: Unable to prepare the document");
    ret = 1;
  }

  // Close inputfd only now: if it is fd 0 (a CUPS filter reading a pipe),
  // closing it early frees fd 0 for print-as-image's output descriptor,
  // which cfFilterGhostscript() cannot couple with stdout
  if (inputfd >= 0 && inputfd != outputfd)
    close(inputfd);
  if (outputfd >= 0)
    close(outputfd);
  fclose(inputfp);
  unlink(temp_filename);
  _cfFilterOptionsDelete(filter_options);
  cupsFreeOptions(num_options, options);

  return (ret);
}
// }}}
