//
// Regression test: cfFilterPDFToPDF() must take the output order and duplex
// mode from the printer's defaults when the job does not ask for them.
//
// The QPDF-based pdftopdf (up to 2.1.1) used cfIPPReverseOutput() and the
// printer's "sides" default for jobs without an output order or duplex
// mode.  The PDFio-based rewrite only looked at the job's options, so
// printers with a face-up output bin stacked every job last page on top,
// and queues defaulting to duplex printed documents and copies with odd
// page counts without padding them to whole sheets.
//
// Each test runs a 3-page document whose pages are tagged "/CFPage1" to
// "/CFPage3" through cfFilterPDFToPDF() and checks the order of the pages
// in the output, with 0 standing for a blank page inserted by pdftopdf.
//
// The media tests run a mixed-size document (A4, A3, A4, A4 landscape)
// on printers with Letter+A4, A4+A3 or Letter+Ledger in their
// "media-col-database", the first size being the default.  Without a requested page size every page keeps
// its own size if the printer supports it, otherwise it goes on the
// closest size the printer lists.  The sheet always has the orientation in
// which the printer lists the size, the page is turned if needed.  If the
// size is listed in both orientations the page does not get turned, also not
// if the job requests landscape.  The square on each page has to stay on the
// sheet.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <config.h>
#include <cupsfilters/filter.h>
#include <cupsfilters/libcups2-private.h>
#include <fcntl.h>
#include <math.h>
#include <pdfio.h>
#include <pdfio-content.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


//
// Printer output bins...
//

typedef enum
{
  BIN_NONE,				// No printer attributes
  BIN_STACKING_LAST_TO_FIRST,		// Face-up bin that reports
					// "stackingorder=lastToFirst" (as an
					// Epson ET-4950 does)
  BIN_FACE_UP,				// "face-up" bin without
					// "printer-output-tray"
  BIN_FACE_DOWN				// "face-down" bin
} bin_t;


//
// One test case...
//

typedef struct
{
  const char	*name;			// Description
  bin_t		bin;			// Printer's default output bin
  const char	*sides_default;		// Printer's "sides-default" or NULL
  const char	*option;		// Job option ("name=value") or NULL
  int		copies;			// Number of copies
  const char	*expected;		// Expected pages in output order
  int		job_attr;		// Pass option as job IPP attribute?
} test_case_t;


//
// 'make_input()' - Create the 3-page test document.
//

static int				// O - 1 on success, 0 on failure
make_input(const char *filename)	// I - Output filename
{
  pdfio_rect_t	media = { 0.0, 0.0, 612.0, 792.0 };
					// US Letter
  pdfio_file_t	*pdf;			// Output file
  pdfio_obj_t	*font;			// Helvetica
  int		i;			// Looping var


  if ((pdf = pdfioFileCreate(filename, "1.7", &media, &media, NULL, NULL)) == NULL)
    return (0);

  font = pdfioFileCreateFontObjFromBase(pdf, "Helvetica");

  for (i = 1; i <= 3; i ++)
  {
    pdfio_dict_t	*dict = pdfioDictCreate(pdf);
					// Page dictionary
    pdfio_stream_t	*st;		// Page content

    pdfioPageDictAddFont(dict, "F1", font);

    if ((st = pdfioFileCreatePage(pdf, dict)) == NULL)
    {
      pdfioFileClose(pdf);
      return (0);
    }

    pdfioStreamPrintf(st, "/CFPage%d BMC\n", i);
    pdfioContentTextBegin(st);
    pdfioContentSetTextFont(st, "F1", 36.0);
    pdfioContentTextMoveTo(st, 72.0, 690.0);
    pdfioContentTextShowf(st, false, "Page %d", i);
    pdfioContentTextEnd(st);
    pdfioStreamPuts(st, "EMC\n");
    pdfioStreamClose(st);
  }

  return (pdfioFileClose(pdf));
}


//
// 'find_tag()' - Find the "/CFPageN" tag in a stream.
//

static int				// O - Page number or 0 if none
find_tag(pdfio_stream_t *st)		// I - Stream
{
  char		buffer[65536];		// Stream data
  size_t	total = 0;		// Bytes read
  ssize_t	bytes;			// Bytes read this time
  char		*ptr;			// Tag in buffer


  if (!st)
    return (0);

  while (total < sizeof(buffer) - 1 &&
         (bytes = pdfioStreamRead(st, buffer + total, sizeof(buffer) - 1 - total)) > 0)
    total += (size_t)bytes;

  pdfioStreamClose(st);

  buffer[total] = '\0';

  if ((ptr = strstr(buffer, "/CFPage")) != NULL)
    return (atoi(ptr + 7));

  return (0);
}


//
// 'page_number()' - Get the input page number shown on an output page.
//
// The page content and the form XObjects used by the page are searched.
//

static int				// O - Input page number or 0 if blank
page_number(pdfio_obj_t *page)		// I - Output page
{
  size_t	i;			// Looping var
  int		number;			// Page number
  pdfio_dict_t	*resources,		// Page resources
		*xobjects;		// Form XObjects
  pdfio_obj_t	*xobj;			// Current XObject


  for (i = 0; i < pdfioPageGetNumStreams(page); i ++)
  {
    if ((number = find_tag(pdfioPageOpenStream(page, i, true))) > 0)
      return (number);
  }

  if ((resources = pdfioDictGetDict(pdfioObjGetDict(page), "Resources")) == NULL ||
      (xobjects = pdfioDictGetDict(resources, "XObject")) == NULL)
    return (0);

  for (i = 0; i < pdfioDictGetNumPairs(xobjects); i ++)
  {
    if ((xobj = pdfioDictGetObj(xobjects, pdfioDictGetKey(xobjects, i))) != NULL &&
        (number = find_tag(pdfioObjOpenStream(xobj, true))) > 0)
      return (number);
  }

  return (0);
}


//
// 'printer_attributes()' - Create the printer attributes for a test case.
//

static ipp_t *				// O - Printer attributes or NULL
printer_attributes(
    const test_case_t *test)		// I - Test case
{
  ipp_t		*attrs;			// Printer attributes
  static const char * const sides[] =	// "sides-supported" values
  {
    "one-sided",
    "two-sided-long-edge",
    "two-sided-short-edge"
  };
  static const char tray[] =		// "printer-output-tray" value
    "type=unRemovableBin;maxcapacity=30;remaining=-3;status=0;"
    "name=Face-up Tray;stackingorder=lastToFirst;pagedelivery=faceUp;";


  if (test->bin == BIN_NONE)
    return (NULL);

  attrs = ippNew();

  ippAddString(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "output-bin-default", NULL, test->bin == BIN_FACE_DOWN ? "face-down" : "face-up");
  ippAddString(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "output-bin-supported", NULL, test->bin == BIN_FACE_DOWN ? "face-down" : "face-up");

  if (test->bin == BIN_STACKING_LAST_TO_FIRST)
    ippAddOctetString(attrs, IPP_TAG_PRINTER, "printer-output-tray", tray, sizeof(tray) - 1);

  ippAddStrings(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "sides-supported", 3, NULL, sides);
  ippAddString(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "sides-default", NULL, test->sides_default ? test->sides_default : "one-sided");

  return (attrs);
}


//
// 'run_test()' - Run cfFilterPDFToPDF() for one test case.
//

static int				// O - 1 if passed, 0 if failed
run_test(const test_case_t *test,	// I - Test case
         const char        *input,	// I - Input document
         const char        *output)	// I - Output document
{
  cf_filter_data_t	data;		// Filter data
  ipp_t			*printer_attrs,	// Printer attributes
			*job_attrs = NULL;
					// Job attributes
  int			infd,		// Input file
			outfd,		// Output file
			ret;		// Filter status
  pdfio_file_t		*pdf;		// Output document
  size_t		i;		// Looping var
  char			got[256] = "";	// Pages in output order


  memset(&data, 0, sizeof(data));

  printer_attrs           = printer_attributes(test);
  data.printer            = (char *)"test";
  data.job_id             = 1;
  data.job_user           = (char *)"user";
  data.job_title          = (char *)"title";
  data.copies             = test->copies;
  data.content_type       = (char *)"application/pdf";
  data.final_content_type = (char *)"image/urf";
  data.printer_attrs      = printer_attrs;
  data.back_pipe[0]       = data.back_pipe[1] = -1;
  data.side_pipe[0]       = data.side_pipe[1] = -1;

  if (test->option)
  {
    char	name[256],		// Option name
		*value;			// Option value

    snprintf(name, sizeof(name), "%s", test->option);
    if ((value = strchr(name, '=')) != NULL)
    {
      *value++ = '\0';
      if (test->job_attr)
      {
        job_attrs = ippNew();
        ippAddString(job_attrs, IPP_TAG_JOB, IPP_TAG_KEYWORD, name, NULL, value);
        data.job_attrs = job_attrs;
      }
      else
        data.num_options = cupsAddOption(name, value, data.num_options, &data.options);
    }
  }

  infd  = open(input, O_RDONLY);
  outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644);

  ret = cfFilterPDFToPDF(infd, outfd, 1, &data, NULL);

  close(infd);
  close(outfd);
  cupsFreeOptions(data.num_options, data.options);
  ippDelete(job_attrs);
  ippDelete(printer_attrs);

  if (ret)
  {
    printf("FAIL: %s: cfFilterPDFToPDF() returned %d\n", test->name, ret);
    return (0);
  }

  if ((pdf = pdfioFileOpen(output, NULL, NULL, NULL, NULL)) == NULL)
  {
    printf("FAIL: %s: unable to open output\n", test->name);
    return (0);
  }

  for (i = 0; i < pdfioFileGetNumPages(pdf); i ++)
    snprintf(got + strlen(got), sizeof(got) - strlen(got), "%s%d", i ? "," : "", page_number(pdfioFileGetPage(pdf, i)));

  pdfioFileClose(pdf);

  if (strcmp(got, test->expected))
  {
    printf("FAIL: %s: expected pages %s, got %s\n", test->name, test->expected, got);
    return (0);
  }

  printf("PASS: %s\n", test->name);
  return (1);
}


//
// 'make_mixed_input()' - Create the mixed-size test document, or one with
//                        only some of the pages.
//

static int				// O - 1 on success, 0 on failure
make_mixed_input(const char *filename,	// I - Output filename
                 int        first,	// I - First page (0 - 9)
                 int        num_pages)	// I - Number of pages
{
  static const double sizes[10][2] =	// Page sizes
  {
    { 595.28, 841.89 },			// A4
    { 841.89, 1190.55 },		// A3
    { 595.28, 841.89 },			// A4
    { 841.89, 595.28 },			// A4 landscape
    { 841.89, 595.28 },			// A4 via /Rotate 90
    { 400.0, 300.0 },			// Small landscape page
    { 360.0, 504.0 },			// 5x7" photo
    { 419.53, 595.28 },			// A5
    { 595.28, 841.89 },			// A4
    { 841.89, 1190.55 }			// A3
  };
  pdfio_rect_t	media = { 0.0, 0.0, 595.28, 841.89 };
					// Page rectangle
  pdfio_file_t	*pdf;			// Output file
  int		i;			// Looping var


  if ((pdf = pdfioFileCreate(filename, "1.7", &media, &media, NULL, NULL)) == NULL)
    return (0);

  for (i = first; i < first + num_pages; i ++)
  {
    pdfio_dict_t	*dict = pdfioDictCreate(pdf);
					// Page dictionary
    pdfio_stream_t	*st;		// Page content

    media.x2 = sizes[i][0];
    media.y2 = sizes[i][1];
    pdfioDictSetRect(dict, "MediaBox", &media);
    pdfioDictSetRect(dict, "CropBox", &media);
    if (i == 4)
      pdfioDictSetNumber(dict, "Rotate", 90);

    if ((st = pdfioFileCreatePage(pdf, dict)) == NULL)
    {
      pdfioFileClose(pdf);
      return (0);
    }

    pdfioStreamPuts(st, "0 0 0 RG 2 w 100 100 200 200 re S\n");
    pdfioStreamClose(st);
  }

  return (pdfioFileClose(pdf));
}


//
// 'media_col()' - Create a "media-col" value.
//

static ipp_t *				// O - "media-col" collection
media_col(const char *name,		// I - Size name
          int        width,		// I - Width in 1/2540"
          int        length)		// I - Length in 1/2540"
{
  ipp_t	*col = ippNew(),		// "media-col" collection
	*size = ippNew();		// "media-size" collection


  ippAddInteger(size, IPP_TAG_ZERO, IPP_TAG_INTEGER, "x-dimension", width);
  ippAddInteger(size, IPP_TAG_ZERO, IPP_TAG_INTEGER, "y-dimension", length);
  ippAddCollection(col, IPP_TAG_ZERO, "media-size", size);
  ippAddString(col, IPP_TAG_ZERO, IPP_TAG_KEYWORD, "media-size-name", NULL, name);
  ippAddInteger(col, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-left-margin", 423);
  ippAddInteger(col, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-right-margin", 423);
  ippAddInteger(col, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-top-margin", 423);
  ippAddInteger(col, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-bottom-margin", 423);
  ippDelete(size);

  return (col);
}


//
// 'media_printer_attributes()' - Create the printer attributes for the
//                                media tests: two supported sizes, the
//                                first one is the default, or US Letter
//                                and custom sizes.
//

static ipp_t *				// O - Printer attributes
media_printer_attributes(int printer)	// I - 1 = Letter+A4, 2 = A4+A3, 3 = Letter+Ledger,
					//     4 = A4+A3 with A4 in "media-col-ready",
					//     5 = A4+A3 with A4 in "media-ready",
					//     6 = A4+A3 with both in "media-col-ready",
					//     7 = A4+A3 with A3 wider than high,
					//     8 = A4 in both orientations,
					//     9 = Letter+custom sizes up to Legal,
					//     10 = A3+A4,
					//     11 = Letter+5x7" without margins,
					//     12 = A4+A3 with larger margins,
					//     13 = A4+A3 wider than high with
					//          uneven margins
{
  ipp_t			*attrs = ippNew(),
					// Printer attributes
			*col,		// "media-col" value
			*size;		// "media-size" value
  ipp_attribute_t	*db;		// "media-col-database"
  static const struct
  {
    const char	*name;			// Size name
    int		width,			// Width in 1/2540"
		length;			// Length in 1/2540"
  }			sizes[10][2] =	// Supported sizes per printer
  {
    { { "na_letter_8.5x11in", 21590, 27940 }, { "iso_a4_210x297mm", 21000, 29700 } },
    { { "iso_a4_210x297mm", 21000, 29700 }, { "iso_a3_297x420mm", 29700, 42000 } },
    { { "na_letter_8.5x11in", 21590, 27940 }, { "na_ledger_11x17in", 27940, 43180 } },
    { { "iso_a4_210x297mm", 21000, 29700 }, { "custom_a3-wide_420x297mm", 42000, 29700 } },
    { { "iso_a4_210x297mm", 21000, 29700 }, { "custom_a4-wide_297x210mm", 29700, 21000 } },
    { { "na_letter_8.5x11in", 21590, 27940 }, { "custom_max_8.5x14in", 21590, 35560 } },
    { { "iso_a3_297x420mm", 29700, 42000 }, { "iso_a4_210x297mm", 21000, 29700 } },
    { { "na_letter_8.5x11in", 21590, 27940 }, { "na_5x7_5x7in", 12700, 17780 } },
    { { "iso_a4_210x297mm", 21000, 29700 }, { "iso_a3_297x420mm", 29700, 42000 } },
    { { "iso_a4_210x297mm", 21000, 29700 }, { "custom_a3-wide_420x297mm", 42000, 29700 } }
  };
  static const int	margins[3][4] =	// Left, bottom, right, top margin of the
					// second size of printers 11 to 13
  {
    { 0, 0, 0, 0 },
    { 1200, 1200, 1200, 1200 },
    { 300, 500, 1000, 2000 }
  };
  const char		*media[2];	// "media-supported" values
  int			loaded = printer >= 4 && printer <= 6 ? printer : 0;
					// Loaded paper case


  if (loaded)
    printer = 2;
  else if (printer > 6)
    printer -= 3;

  printer --;
  media[0] = sizes[printer][0].name;
  media[1] = sizes[printer][1].name;

  ippAddString(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "media-default", NULL, media[0]);
  ippAddStrings(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "media-supported", 2, NULL, media);

  col = media_col(media[0], sizes[printer][0].width, sizes[printer][0].length);
  ippAddCollection(attrs, IPP_TAG_PRINTER, "media-col-default", col);
  db = ippAddCollection(attrs, IPP_TAG_PRINTER, "media-col-database", col);
  ippDelete(col);

  col = media_col(media[1], sizes[printer][1].width, sizes[printer][1].length);
  if (printer == 5)
  {
    ippDeleteAttribute(col, ippFindAttribute(col, "media-size-name", IPP_TAG_ZERO));
    size = ippGetCollection(ippFindAttribute(col, "media-size", IPP_TAG_BEGIN_COLLECTION), 0);
    ippDeleteAttribute(size, ippFindAttribute(size, "x-dimension", IPP_TAG_INTEGER));
    ippDeleteAttribute(size, ippFindAttribute(size, "y-dimension", IPP_TAG_INTEGER));
    ippAddRange(size, IPP_TAG_ZERO, "x-dimension", 7620, 21590);
    ippAddRange(size, IPP_TAG_ZERO, "y-dimension", 12700, 35560);
  }
  else if (printer >= 7)
  {
    ippDeleteAttribute(col, ippFindAttribute(col, "media-left-margin", IPP_TAG_ZERO));
    ippDeleteAttribute(col, ippFindAttribute(col, "media-bottom-margin", IPP_TAG_ZERO));
    ippDeleteAttribute(col, ippFindAttribute(col, "media-right-margin", IPP_TAG_ZERO));
    ippDeleteAttribute(col, ippFindAttribute(col, "media-top-margin", IPP_TAG_ZERO));
    ippAddInteger(col, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-left-margin", margins[printer - 7][0]);
    ippAddInteger(col, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-bottom-margin", margins[printer - 7][1]);
    ippAddInteger(col, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-right-margin", margins[printer - 7][2]);
    ippAddInteger(col, IPP_TAG_ZERO, IPP_TAG_INTEGER, "media-top-margin", margins[printer - 7][3]);
  }
  ippSetCollection(attrs, &db, 1, col);
  ippDelete(col);

  if (loaded == 5)
  {
    ippAddString(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "media-ready", NULL, media[0]);
  }
  else if (loaded)
  {
    col = media_col(media[0], sizes[printer][0].width, sizes[printer][0].length);
    db  = ippAddCollection(attrs, IPP_TAG_PRINTER, "media-col-ready", col);
    ippDelete(col);

    if (loaded == 6)
    {
      col = media_col(media[1], sizes[printer][1].width, sizes[printer][1].length);
      ippSetCollection(attrs, &db, 1, col);
      ippDelete(col);
    }
  }

  return (attrs);
}


//
// 'square_state()' - Check whether the square drawn on each input page is
//                    completely and in its original size on the output page.
//

static const char *			// O - "", " cut", or " scaled"
square_state(pdfio_obj_t  *page,	// I - Output page
             pdfio_rect_t *box,		// I - Media box of the output page
             double       m[6])		// O - Matrix which places the input page
{
  pdfio_stream_t *st;			// Page content
  char		token[1024];		// Token of the page content
  double	x, y;			// Corner of the square on the output page
  int		i,			// Looping var
		found;			// Matrix found?


  memset(m, 0, 6 * sizeof(double));

  if ((st = pdfioPageOpenStream(page, 0, true)) == NULL)
    return (" cut");

  while ((found = pdfioStreamGetToken(st, token, sizeof(token))) != 0 && strcmp(token, "cm"))
  {
    memmove(m, m + 1, 5 * sizeof(double));
    m[5] = atof(token);
  }

  pdfioStreamClose(st);

  if (!found)
    return ("");			// Page copied as it is

  for (i = 100; found && i <= 300; i += 200)
  {
    x     = m[0] * i + m[2] * i + m[4];
    y     = m[1] * i + m[3] * i + m[5];
    found = x >= box->x1 && x <= box->x2 && y >= box->y1 && y <= box->y2;
  }

  if (!found)
    return (" cut");

  // Turned by multiples of 90 degrees only, so this is the scaling factor...
  x = fabs(m[0]) + fabs(m[1]);

  return (x < 0.99 || x > 1.01 ? " scaled" : "");
}


//
// 'run_media_test()' - Run cfFilterPDFToPDF() on the mixed-size document
//                      and check the output page sizes, with " turned" for
//                      a /Rotate by 90 or 270 degrees and the result of
//                      square_state() behind each size.  The matrix which
//                      places the input page follows if it is expected.
//

static int				// O - 1 if passed, 0 if failed
run_media_test(const char *name,	// I - Description
               int        printer,	// I - Printer (0 = no attributes, see media_printer_attributes())
               const char *options,	// I - Job options or NULL
               const char *expected,	// I - Expected page sizes in points
               const char *input,	// I - Input document
               const char *output)	// I - Output document
{
  cf_filter_data_t	data;		// Filter data
  int			infd,		// Input file
			outfd,		// Output file
			ret;		// Filter status
  pdfio_file_t		*pdf;		// Output document
  pdfio_dict_t		*dict;		// Output page dictionary
  pdfio_rect_t		box;		// Output page media box
  size_t		i;		// Looping var
  double		m[6];		// Matrix which places the input page
  char			got[512] = "";	// Page sizes in output order


  memset(&data, 0, sizeof(data));

  data.printer            = (char *)"test";
  data.job_id             = 1;
  data.job_user           = (char *)"user";
  data.job_title          = (char *)"title";
  data.copies             = 1;
  data.content_type       = (char *)"application/pdf";
  data.final_content_type = (char *)"image/urf";
  data.printer_attrs      = printer ? media_printer_attributes(printer) : NULL;
  data.back_pipe[0]       = data.back_pipe[1] = -1;
  data.side_pipe[0]       = data.side_pipe[1] = -1;

  if (options)
    data.num_options = cupsParseOptions(options, NULL, 0, &data.options);

  infd  = open(input, O_RDONLY);
  outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644);

  ret = cfFilterPDFToPDF(infd, outfd, 1, &data, NULL);

  close(infd);
  close(outfd);
  cupsFreeOptions(data.num_options, data.options);
  ippDelete(data.printer_attrs);

  if (ret)
  {
    printf("FAIL: %s: cfFilterPDFToPDF() returned %d\n", name, ret);
    return (0);
  }

  if ((pdf = pdfioFileOpen(output, NULL, NULL, NULL, NULL)) == NULL)
  {
    printf("FAIL: %s: unable to open output\n", name);
    return (0);
  }

  for (i = 0; i < pdfioFileGetNumPages(pdf); i ++)
  {
    dict = pdfioObjGetDict(pdfioFileGetPage(pdf, i));
    if (!pdfioDictGetRect(dict, "MediaBox", &box))
      memset(&box, 0, sizeof(box));

    snprintf(got + strlen(got), sizeof(got) - strlen(got), "%s%.0fx%.0f%s%s", i ? "," : "", box.x2 - box.x1, box.y2 - box.y1, (int)pdfioDictGetNumber(dict, "Rotate") % 180 ? " turned" : "", square_state(pdfioFileGetPage(pdf, i), &box, m));
    if (strchr(expected, '['))
      snprintf(got + strlen(got), sizeof(got) - strlen(got), "[%.2f %.2f %.2f %.2f %.2f %.2f]", m[0], m[1], m[2], m[3], m[4], m[5]);
  }

  pdfioFileClose(pdf);

  if (strcmp(got, expected))
  {
    printf("FAIL: %s: expected page sizes %s, got %s\n", name, expected, got);
    return (0);
  }

  printf("PASS: %s\n", name);
  return (1);
}


//
// 'main()' - Run the tests.
//

int					// O - Exit status
main(void)
{
  int		i,			// Looping var
		failed = 0;		// Number of failed tests
  char		input[] = "/tmp/test-pdftopdf-printer-defaults-in.XXXXXX",
		output[] = "/tmp/test-pdftopdf-printer-defaults-out.XXXXXX";
  int		fd;			// Temporary file
  static const test_case_t tests[] =	// Test cases
  {
    // No output order requested: the printer's default output bin decides
    { "lastToFirst bin, no options", BIN_STACKING_LAST_TO_FIRST, NULL, NULL, 1, "3,2,1" },
    { "face-up bin, no options", BIN_FACE_UP, NULL, NULL, 1, "3,2,1" },
    { "face-down bin, no options", BIN_FACE_DOWN, NULL, NULL, 1, "1,2,3" },
    { "no printer attributes, no options", BIN_NONE, NULL, NULL, 1, "1,2,3" },

    // Requested output order, page delivery, or output bin wins
    { "lastToFirst bin, outputorder=normal", BIN_STACKING_LAST_TO_FIRST, NULL, "outputorder=normal", 1, "1,2,3" },
    { "face-down bin, outputorder=reverse", BIN_FACE_DOWN, NULL, "outputorder=reverse", 1, "3,2,1" },
    { "face-up bin, output-bin=face-down", BIN_FACE_UP, NULL, "output-bin=face-down", 1, "1,2,3" },
    { "face-down bin, output-bin=face-up", BIN_FACE_DOWN, NULL, "output-bin=face-up", 1, "3,2,1" },
    { "face-up bin, page-delivery=same-order-face-down", BIN_FACE_UP, NULL, "page-delivery=same-order-face-down", 1, "1,2,3" },

    // No duplex mode requested: the printer's "sides" default decides,
    // copies are padded to whole sheets, single copies only in reverse order
    { "duplex default, face-down bin", BIN_FACE_DOWN, "two-sided-long-edge", NULL, 1, "1,2,3" },
    { "duplex default, lastToFirst bin", BIN_STACKING_LAST_TO_FIRST, "two-sided-long-edge", NULL, 1, "0,3,2,1" },
    { "duplex default, face-down bin, 2 copies", BIN_FACE_DOWN, "two-sided-long-edge", NULL, 2, "1,2,3,0,1,2,3,0" },
    { "duplex default, sides=one-sided", BIN_FACE_DOWN, "two-sided-long-edge", "sides=one-sided", 1, "1,2,3" },
    { "duplex default, Duplex=None", BIN_FACE_DOWN, "two-sided-long-edge", "Duplex=None", 1, "1,2,3" },
    { "simplex default, sides=two-sided-long-edge", BIN_FACE_DOWN, NULL, "sides=two-sided-long-edge", 1, "1,2,3" },

    // Options supplied as job IPP attributes count like CUPS options
    { "lastToFirst bin, page-delivery=same-order-face-down attribute", BIN_STACKING_LAST_TO_FIRST, NULL, "page-delivery=same-order-face-down", 1, "1,2,3", 1 },
    { "face-down bin, page-delivery=reverse-order-face-down attribute", BIN_FACE_DOWN, NULL, "page-delivery=reverse-order-face-down", 1, "3,2,1", 1 },
    { "duplex default, sides=one-sided attribute", BIN_FACE_DOWN, "two-sided-long-edge", "sides=one-sided", 1, "1,2,3", 1 },
    { "simplex default, sides=two-sided-long-edge attribute", BIN_FACE_DOWN, NULL, "sides=two-sided-long-edge", 1, "1,2,3", 1 }
  };


  if ((fd = mkstemp(input)) < 0)
  {
    perror(input);
    return (1);
  }
  close(fd);

  if ((fd = mkstemp(output)) < 0)
  {
    perror(output);
    unlink(input);
    return (1);
  }
  close(fd);

  if (!make_input(input))
  {
    puts("FAIL: unable to create the test document");
    failed ++;
  }
  else
  {
    for (i = 0; i < (int)(sizeof(tests) / sizeof(tests[0])); i ++)
    {
      if (!run_test(tests + i, input, output))
        failed ++;
    }
  }

  // Mixed page sizes: A4, A3, A4, A4 landscape...
  if (!make_mixed_input(input, 0, 4))
  {
    puts("FAIL: unable to create the mixed-size test document");
    failed ++;
  }
  else
  {
    if (!run_media_test("mixed sizes, Letter+A4 printer, no media", 1, NULL, "595x842,595x842 scaled,595x842,595x842", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, Letter+A4 printer, print-scaling=fit", 1, "print-scaling=fit", "595x842 scaled,595x842 scaled,595x842 scaled,595x842 scaled", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, Letter+A4 printer, media=na_letter_8.5x11in", 1, "media=na_letter_8.5x11in", "612x792 scaled,612x792 scaled,612x792 scaled,612x792 scaled", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, Letter+A4 printer, padded duplex job", 1, "sides=two-sided-long-edge even-duplex=true page-ranges=1-3", "595x842,595x842 scaled,595x842,595x842", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, Letter+A4 printer, padded duplex job, print-scaling=none", 1, "sides=two-sided-long-edge even-duplex=true page-ranges=1-3 print-scaling=none", "595x842,842x1191,595x842,595x842", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, Letter+A4 printer, padded duplex job in reverse order", 1, "sides=two-sided-long-edge outputorder=reverse page-ranges=1-3", "595x842,595x842,595x842 scaled,595x842", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, no printer attributes, no media", 0, NULL, "595x842,842x1191,595x842,842x595", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, no printer attributes, number-up=5", 0, "number-up=5", "595x842,842x1191,595x842,842x595", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, no printer attributes, number-up=17", 0, "number-up=17", "595x842,842x1191,595x842,842x595", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, no printer attributes, number-up=0", 0, "number-up=0", "595x842,842x1191,595x842,842x595", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, no printer attributes, number-up=abc", 0, "number-up=abc", "595x842,842x1191,595x842,842x595", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A4+A3 printer, no media", 2, NULL, "595x842,842x1191,595x842,595x842", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, Letter+Ledger printer, no media", 3, NULL, "612x792 scaled,792x1224 scaled,612x792 scaled,612x792 scaled", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A4+A3 printer, A4 in media-col-ready", 4, NULL, "595x842,595x842 scaled,595x842,595x842", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A4+A3 printer, A4 in media-ready", 5, NULL, "595x842,595x842 scaled,595x842,595x842", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A4+A3 printer, A4 and A3 in media-col-ready", 6, NULL, "595x842,842x1191,595x842,595x842", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A4+A3 printer, A3 wider than high", 7, NULL, "595x842,1191x842,595x842,595x842", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A4 in both orientations", 8, NULL, "595x842,595x842 scaled,595x842,842x595", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A4 in both orientations, landscape", 8, "orientation-requested=4", "595x842 scaled,595x842 scaled,595x842 scaled,842x595", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A4 in both orientations, landscape size and landscape", 8, "media=custom_a4-wide_297x210mm orientation-requested=4", "842x595 scaled,842x595 scaled,842x595 scaled,842x595", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A3+A4 printer, portrait", 10, "orientation-requested=3", "595x842,842x1191,595x842,595x842", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A4+A3 printer, landscape", 2, "orientation-requested=4", "595x842 scaled,842x1191 scaled,595x842 scaled,842x595 turned", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A4+A3 printer, landscape, no margins", 2, "orientation-requested=4 media-bottom-margin=0 media-left-margin=0 media-right-margin=0 media-top-margin=0", "595x842 scaled,595x842 scaled,595x842 scaled,842x595 turned", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, A4+A3 printer, landscape, print-scaling=fill", 2, "orientation-requested=4 print-scaling=fill", "595x842 cut,842x1191 cut,595x842 cut,842x595 turned", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, no printer attributes, landscape", 0, "orientation-requested=4", "595x842 turned,842x1191 turned,595x842 turned,842x595", input, output))
      failed ++;
    if (!run_media_test("mixed sizes, Letter+custom sizes printer", 9, NULL, "595x842,612x792 scaled,595x842,595x842", input, output))
      failed ++;
  }

  // Only the A4 page, turned it has to fit on A4 and not on the default size...
  if (!make_mixed_input(input, 0, 1))
  {
    puts("FAIL: unable to create the A4 test document");
    failed ++;
  }
  else if (!run_media_test("A4 page, A3+A4 printer, landscape", 10, "orientation-requested=4", "595x842 scaled", input, output))
    failed ++;

  // Every sheet has its own margins...
  if (!make_mixed_input(input, 6, 1))
  {
    puts("FAIL: unable to create the 5x7 test document");
    failed ++;
  }
  else if (!run_media_test("5x7 page, Letter+borderless 5x7 printer, print-scaling=fit", 11, "print-scaling=fit", "360x504[1.00 0.00 0.00 1.00 0.00 0.00]", input, output))
    failed ++;

  if (!make_mixed_input(input, 1, 1))
  {
    puts("FAIL: unable to create the A3 test document");
    failed ++;
  }
  else
  {
    if (!run_media_test("A3 page, A4+A3 printer, larger margins on A3, print-scaling=fit", 12, "print-scaling=fit", "842x1191 scaled[0.92 0.00 0.00 0.92 34.02 48.10]", input, output))
      failed ++;
    if (!run_media_test("A3 page, A4+A3 printer, larger margins on A3, print-scaling=fit page-left=100", 12, "print-scaling=fit page-left=100", "842x1191 scaled[0.84 0.00 0.00 0.84 100.00 94.76]", input, output))
      failed ++;
    if (!run_media_test("A3 page, A4+A3 printer, A3 wider than high with uneven margins, print-scaling=fit", 13, "print-scaling=fit", "1191x842 scaled[0.00 0.92 -0.92 0.00 1130.52 14.17]", input, output))
      failed ++;
  }

  // The A3 page makes the job scale to fit, so the A5 page gets scaled, too...
  if (!make_mixed_input(input, 7, 3))
  {
    puts("FAIL: unable to create the A5, A4, A3 test document");
    failed ++;
  }
  else if (!run_media_test("A5, A4 and A3 page, A4 printer, no media", 4, NULL, "595x842 scaled[1.36 0.00 0.00 1.36 11.99 15.63],595x842[1.00 0.00 0.00 1.00 0.00 0.00],595x842 scaled[0.68 0.00 0.00 0.68 11.99 17.00]", input, output))
    failed ++;

  // The landscape page, the one which is portrait by its /Rotate, and the
  // small one, which has to keep its size...
  if (!make_mixed_input(input, 3, 3))
  {
    puts("FAIL: unable to create the test document with /Rotate");
    failed ++;
  }
  else
  {
    if (!run_media_test("/Rotate and small page, A4 in both orientations", 8, NULL, "842x595,595x842,842x595", input, output))
      failed ++;
    if (!run_media_test("/Rotate and small page, A4+A3 printer, landscape, print-scaling=none", 2, "orientation-requested=4 print-scaling=none", "842x595 turned,595x842,842x595 turned", input, output))
      failed ++;
    if (!run_media_test("/Rotate and small page, A3+A4 printer, reverse portrait", 10, "orientation-requested=6", "595x842,595x842,595x842", input, output))
      failed ++;
  }

  unlink(input);
  unlink(output);

  return (failed ? 1 : 0);
}
