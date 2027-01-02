//
// Regression test: run cfFilterPDFToPDF() on a 4-page document with a
// range of options, printer defaults and environment variables, and check
// the copies comments and the output pages.
//
// Each output is summarized as
//
//   "COPIES COLLATE; GEOMETRY; PAGES[; TEXT]"
//
// COPIES and COLLATE are the values of the "%%PDFTOPDFNumCopies" and
// "%%PDFTOPDFCollate" comments, GEOMETRY lists the different media sizes,
// "cm" matrices and page borders ("border[RECTANGLES LINE-WIDTH]") of
// the pages, PAGES lists the input pages on each output page (0 for
// none), and TEXT lists the text pdftopdf added, such as job sheets and
// page labels.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <config.h>
#include <cupsfilters/filter.h>
#include <cupsfilters/libcups2-private.h>
#include <ctype.h>
#include <fcntl.h>
#include <pdfio.h>
#include <pdfio-content.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


//
// One job...
//

typedef struct
{
  int		copies;			// Number of copies
  const char	*final_type;		// Final content type
  const char	*sides_default,		// Printer's "sides-default" or NULL
		*mdh_default;		// Printer's "multiple-document-handling-default" or NULL
  int		printer_attrs;		// Give printer attributes?
  const char	*title,			// Job title or NULL
		*user,			// Job user or NULL
		*job_attr,		// Job attribute ("name=value") or NULL
		*options,		// Job options
		*env,			// Environment variable ("NAME=value") or NULL
		*expected;		// Expected output summary
} job_t;


//
// One output page...
//

typedef struct
{
  char		geometry[1024],		// Media size and "cm" matrices
		pages[256],		// Input pages
		text[1024];		// Text added by pdftopdf
} page_t;


static void	add(char *s, size_t size, const char *format, ...);
static void	add_content(page_t *page, pdfio_stream_t *st);
static void	add_unique(char *s, size_t size, const char *item);
static int	make_input(const char *filename);
static int	run_job(const job_t *job, int number, const char *input, const char *output);
static void	summarize(const char *filename, char *s, size_t size);


//
// 'main()' - Run the jobs.
//

int					// O - Exit status
main(void)
{
  int		i,			// Looping var
		failed = 0;		// Number of failed jobs
  char		input[] = "/tmp/test-pdftopdf-job-matrix-in.XXXXXX",
		output[] = "/tmp/test-pdftopdf-job-matrix-out.XXXXXX";
  int		fd;			// Temporary file
  static const job_t jobs[] =		// Jobs
  {
    // Copies and collating
    { 1, "application/pdf", NULL, NULL, 0, NULL, NULL, NULL, "", NULL,
      "1 false; 595x842; 1 2 3 4" },
    { 3, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "", NULL,
      "1 false; 595x842; 1 1 1 2 2 2 3 3 3 4 4 4" },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 1 1 2 2 2 3 3 3 4 4 4" },
    { 3, "application/pdf", NULL, NULL, 1, NULL, NULL, NULL, "", NULL,
      "3 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },
    { 3, "application/pdf", NULL, "separate-documents-uncollated-copies", 1, NULL, NULL, NULL, "", NULL,
      "3 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },
    { 3, "application/vnd.cups-raster", NULL, "separate-documents-uncollated-copies", 1, NULL, NULL, NULL, "hardware-copies=true hardware-collate=false", NULL,
      "3 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },
    { 3, "application/vnd.cups-raster", NULL, "separate-documents-collated-copies", 1, NULL, NULL, NULL, "hardware-copies=true hardware-collate=false", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4 1 2 3 4 1 2 3 4" },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, "multiple-document-handling=separate-documents-uncollated-copies", "hardware-copies=true", NULL,
      "3 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "copies=2", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 1 2 2 3 3 4 4" },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "Collate=false sheet-collate=uncollated hardware-copies=true hardware-collate=false", NULL,
      "3 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "Collate=yes hardware-copies=true hardware-collate=false", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4 1 2 3 4 1 2 3 4" },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "Collate=ON hardware-copies=true", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4 1 2 3 4 1 2 3 4" },
    { 3, "application/pdf", NULL, NULL, 1, NULL, NULL, NULL, "Collate=True", NULL,
      "3 true; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },
    { 3, "image/pwg-raster", NULL, NULL, 1, NULL, NULL, NULL, "hardware-copies=true sheet-collate=collated", NULL,
      "3 true; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },
    { 3, "application/pdf", NULL, "separate-documents-collated-copies", 1, NULL, NULL, NULL, "", NULL,
      "3 true; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },

    // Duplex
    { 1, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "page-ranges=1-3", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00] / 595x842; 1 2 3 0 1 2 3 0 1 2 3 0" },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "sides=one-sided page-ranges=1-3", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 1 1 2 2 2 3 3 3" },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "Duplex=None page-ranges=1-3", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 1 1 2 2 2 3 3 3" },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, "sides=one-sided", "page-ranges=1-3", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 1 1 2 2 2 3 3 3" },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "page-ranges=1-3", "IPP_SIDES=one-sided",
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 1 1 2 2 2 3 3 3" },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "page-ranges=1-3", "IPP_SIDES_DEFAULT=one-sided",
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 1 1 2 2 2 3 3 3" },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "page-ranges=1-3", "IPP_DUPLEX=None",
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 1 1 2 2 2 3 3 3" },
    { 3, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "page-ranges=1-3", "IPP_SIDES=two-sided-long-edge",
      "1 false; 595x842; 1 2 3 0 1 2 3 0 1 2 3 0" },
    { 2, "image/urf", "two-sided-short-edge", NULL, 1, NULL, NULL, NULL, "page-ranges=1-3 Collate=True", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00] / 595x842; 1 2 3 0 1 2 3 0" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "multiple-document-handling=single-document-new-sheet sides=two-sided-long-edge", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },

    // Job sheets
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "My Title", "alice", NULL, "job-sheets=standard,standard", NULL,
      "1 false; 612x792 / 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 0 1 2 3 4 0;   Title: My Title /    User: alice /   Pages: 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "My Title", "alice", NULL, "job-sheets=standard,none job-name=OptName job-originating-user-name=bob", NULL,
      "1 false; 612x792 / 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 0 1 2 3 4;   Title: OptName /    User: bob /   Pages: 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "", "", NULL, "job-sheets=standard,none", NULL,
      "1 false; 612x792 / 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 0 1 2 3 4;   Title: Untitled /    User: Guest /   Pages: 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "job-sheets=standard,none", "IPP_JOB_NAME=EnvName",
      "1 false; 612x792 / 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 0 1 2 3 4;   Title: EnvName /    User: Guest /   Pages: 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "My Title", "alice", NULL, "job-sheets=standard,none", "IPP_JOB_NAME=EnvName",
      "1 false; 612x792 / 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 0 1 2 3 4;   Title: My Title /    User: alice /   Pages: 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "My Title", "alice", NULL, "job-sheets=standard,none", "IPP_JOB_NAME_DEFAULT=EnvDef",
      "1 false; 612x792 / 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 0 1 2 3 4;   Title: My Title /    User: alice /   Pages: 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "My Title", "alice", NULL, "job-sheets=standard,none", "IPP_JOB_ORIGINATING_USER_NAME=envuser",
      "1 false; 612x792 / 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 0 1 2 3 4;   Title: My Title /    User: alice /   Pages: 4" },

    // Page size, margins and scaling
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "media=na_letter_8.5x11in", NULL,
      "1 false; 595x842; 1 2 3 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "media=na_letter_8.5x11in", NULL,
      "1 false; 612x792 cm[0.86 0.00 0.00 0.86 51.61 36.00]; 1 2 3 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "PageSize=Letter print-scaling=fit", NULL,
      "1 false; 612x792 cm[0.86 0.00 0.00 0.86 51.61 36.00]; 1 2 3 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "media-left-margin=2000 media-bottom-margin=1000 media-right-margin=500 media-top-margin=300", NULL,
      "1 false; 612x792 cm[0.90 0.00 0.00 0.90 60.45 28.35]; 1 2 3 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "media-left-margin=2000", NULL,
      "1 false; 595x842; 1 2 3 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "print-scaling=fill", NULL,
      "1 false; 595x842; 1 2 3 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "fit-to-page=true", NULL,
      "1 false; 595x842 cm[0.91 0.00 0.00 0.91 25.44 36.00]; 1 2 3 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "ipp-attribute-fidelity=true", NULL,
      "1 false; 595x842 cm[0.91 0.00 0.00 0.91 25.44 36.00]; 1 2 3 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "print-scaling=fit page-left=72 page-top=144", NULL,
      "1 false; 595x842 cm[0.79 0.00 0.00 0.79 90.60 36.00]; 1 2 3 4" },

    // Page layout and selection
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "number-up=2", NULL,
      "1 false; 595x842 cm[0.00 0.65 -0.65 0.00 570.41 35.43] cm[0.00 0.65 -0.65 0.00 570.41 420.94]; 1,2 3,4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "number-up=2 orientation-requested=3", NULL,
      "1 false; 595x842 cm[0.00 0.65 -0.65 0.00 570.41 35.43] cm[0.00 0.65 -0.65 0.00 570.41 420.94]; 1,2 3,4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "number-up=2 orientation-requested=6", NULL,
      "1 false; 595x842 cm[0.00 -0.65 0.65 0.00 24.86 806.46] cm[0.00 -0.65 0.65 0.00 24.86 420.94]; 1,2 3,4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "booklet=on", NULL,
      "1 false; 595x842 cm[0.00 0.71 -0.71 0.00 595.28 0.15] cm[0.00 0.71 -0.71 0.00 595.28 421.09]; 4,1 2,3" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "booklet=on orientation-requested=3", NULL,
      "1 false; 595x842 cm[0.00 0.71 -0.71 0.00 595.28 0.15] cm[0.00 0.71 -0.71 0.00 595.28 421.09]; 4,1 2,3" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "booklet=on media=custom_strip_100x300mm", NULL,
      "1 false; 283x850 cm[0.48 0.00 0.00 0.48 0.00 437.23] cm[0.48 0.00 0.00 0.48 0.00 12.03]; 4,1 2,3" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "number-up=6 number-up-layout=tblr page-border=double-thick", NULL,
      "1 false; 612x792 border[2 2.00] cm[0.00 0.34 -0.34 0.00 306.00 54.24] border[2 2.00] cm[0.00 0.34 -0.34 0.00 594.00 54.24] border[2 2.00] cm[0.00 0.34 -0.34 0.00 306.00 294.24] border[2 2.00] cm[0.00 0.34 -0.34 0.00 594.00 294.24]; 1,2,3,4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "page-border=dobule", NULL,
      "1 false; 595x842; 1 2 3 4" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "page-border=Double", NULL,
      "1 false; 595x842 border[2 0.50] cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },
    { 1, "image/pwg-raster", NULL, NULL, 1, NULL, NULL, NULL, "outputorder=reverse page-set=even", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 4 2" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "page-label=Secret mirror=true", NULL,
      "1 false; 595x842 cm[-1.00 0.00 0.00 1.00 595.00 0.00] cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4; Secret" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "input-page-ranges=2-3", NULL,
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 2 3" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "orientation-requested=4", NULL,
      "1 false; 595x842 cm[0.00 0.66 -0.66 0.00 577.00 223.49]; 1 2 3 4" }
  };


  // The boxes pdftopdf draws with IPPTRANSFORM_DEBUG set would count as
  // page borders
  unsetenv("IPPTRANSFORM_DEBUG");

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
    for (i = 0; i < (int)(sizeof(jobs) / sizeof(jobs[0])); i ++)
    {
      if (!run_job(jobs + i, i + 1, input, output))
        failed ++;
    }
  }

  unlink(input);
  unlink(output);

  return (failed ? 1 : 0);
}


//
// 'add()' - Append to a string.
//

static void
add(char       *s,			// I - String
    size_t     size,			// I - Size of string
    const char *format,			// I - printf() format
    ...)				// I - Arguments
{
  size_t	len = strlen(s);	// Current length
  va_list	ap;			// Arguments


  va_start(ap, format);
  vsnprintf(s + len, size - len, format, ap);
  va_end(ap);
}


//
// 'add_content()' - Add the "cm" matrices, borders, input pages and text
//                   of a content stream to a page.
//
// pdftopdf copies the input pages into the output page, so their
// "/CFPageN" tags tell which input pages an output page holds.
//

static void
add_content(page_t         *page,	// I - Page
            pdfio_stream_t *st)		// I - Content stream
{
  char		buffer[65536],		// Stream data
		*ptr,			// Pointer into data
		*start,			// Start of token
		number[6][32];		// Last 6 numbers
  int		num_numbers = 0,	// Number of numbers
		num_rects = 0;		// Rectangles in the current path
  double	width = 1.0;		// Line width
  size_t	total = 0,		// Bytes read
		len;			// Length of token
  ssize_t	bytes;			// Bytes read this time


  if (!st)
    return;

  while (total < sizeof(buffer) - 1 &&
         (bytes = pdfioStreamRead(st, buffer + total, sizeof(buffer) - 1 - total)) > 0)
    total += (size_t)bytes;

  pdfioStreamClose(st);
  buffer[total] = '\0';

  for (ptr = buffer; *ptr;)
  {
    if (isspace(*ptr & 255))
    {
      ptr ++;
      continue;
    }

    if (*ptr == '(')
    {
      char text[1024];			// Text string

      for (start = ++ ptr; *ptr && *ptr != ')'; ptr ++)
        if (*ptr == '\\' && ptr[1])
          ptr ++;

      snprintf(text, sizeof(text), "%.*s", (int)(ptr - start), start);

      // The input pages show "Page N", their tags already tell that
      if (strncmp(text, "Page ", 5) || !isdigit(text[5] & 255))
        add_unique(page->text, sizeof(page->text), text);

      if (*ptr)
        ptr ++;

      num_numbers = 0;
      continue;
    }

    for (start = ptr; *ptr && !isspace(*ptr & 255) && *ptr != '('; ptr ++);

    len = (size_t)(ptr - start);

    if (len < sizeof(number[0]) && (isdigit(*start & 255) || *start == '-' || *start == '.'))
    {
      if (num_numbers == 6)
      {
        memmove(number[0], number[1], sizeof(number[0]) * 5);
        num_numbers = 5;
      }

      memcpy(number[num_numbers], start, len);
      number[num_numbers ++][len] = '\0';
      continue;
    }

    if (len == 2 && !strncmp(start, "cm", 2) && num_numbers == 6)
      add(page->geometry, sizeof(page->geometry), " cm[%.2f %.2f %.2f %.2f %.2f %.2f]", strtod(number[0], NULL), strtod(number[1], NULL), strtod(number[2], NULL), strtod(number[3], NULL), strtod(number[4], NULL), strtod(number[5], NULL));
    else if (len > 7 && !strncmp(start, "/CFPage", 7))
      add(page->pages, sizeof(page->pages), "%s%.*s", page->pages[0] ? "," : "", (int)(len - 7), start + 7);
    else if (len == 1 && *start == 'w' && num_numbers > 0)
      width = strtod(number[num_numbers - 1], NULL);
    else if (len == 1 && *start == 'S' && num_rects > 0)
      add(page->geometry, sizeof(page->geometry), " border[%d %.2f]", num_rects, width);

    // Only stroked rectangles ("re ... re S") are borders
    num_rects   = (len == 2 && !strncmp(start, "re", 2)) ? num_rects + 1 : 0;
    num_numbers = 0;
  }
}


//
// 'add_unique()' - Append an item to a " / "-separated list unless it is
//                  already there.
//

static void
add_unique(char       *s,		// I - List
           size_t     size,		// I - Size of list
           const char *item)		// I - Item
{
  const char	*ptr;			// Pointer into list
  size_t	len = strlen(item);	// Length of item


  if (!len)
    return;

  for (ptr = s; (ptr = strstr(ptr, item)) != NULL; ptr += len)
  {
    if ((ptr == s || (ptr - s >= 3 && !strncmp(ptr - 3, " / ", 3))) && (!ptr[len] || !strncmp(ptr + len, " / ", 3)))
      return;
  }

  add(s, size, "%s%s", s[0] ? " / " : "", item);
}


//
// 'make_input()' - Create the 4-page A4 test document, each page showing
//                  "Page N" tagged "/CFPageN".
//

static int				// O - 1 on success, 0 on failure
make_input(const char *filename)	// I - Output filename
{
  pdfio_rect_t	media = { 0.0, 0.0, 595.0, 842.0 };
					// A4
  pdfio_file_t	*pdf;			// Output file
  pdfio_obj_t	*font;			// Helvetica
  int		i;			// Looping var


  if ((pdf = pdfioFileCreate(filename, "1.7", &media, &media, NULL, NULL)) == NULL)
    return (0);

  font = pdfioFileCreateFontObjFromBase(pdf, "Helvetica");

  for (i = 1; i <= 4; i ++)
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
    pdfioContentTextMoveTo(st, 72.0, 740.0);
    pdfioContentTextShowf(st, false, "Page %d", i);
    pdfioContentTextEnd(st);
    pdfioStreamPuts(st, "EMC\n");
    pdfioStreamClose(st);
  }

  return (pdfioFileClose(pdf));
}


//
// 'run_job()' - Run one job and check its output.
//

static int				// O - 1 if passed, 0 if failed
run_job(const job_t *job,		// I - Job
        int         number,		// I - Job number
        const char  *input,		// I - Input document
        const char  *output)		// I - Output document
{
  cf_filter_data_t	data;		// Filter data
  ipp_t			*printer_attrs = NULL,
					// Printer attributes
			*job_attrs = NULL;
					// Job attributes
  int			infd,		// Input file
			outfd,		// Output file
			ret;		// Filter status
  char			name[256],	// Attribute or variable name
			*value,		// Attribute or variable value
			got[8192] = "";	// Output summary


  memset(&data, 0, sizeof(data));

  data.job_user           = (char *)job->user;
  data.job_title          = (char *)job->title;
  data.copies             = job->copies;
  data.content_type       = (char *)"application/pdf";
  data.final_content_type = (char *)job->final_type;
  data.back_pipe[0]       = data.back_pipe[1] = -1;
  data.side_pipe[0]       = data.side_pipe[1] = -1;
  data.num_options        = cupsParseOptions(job->options, NULL, 0, &data.options);

  if (job->printer_attrs)
  {
    static const char * const media[] =	// "media-supported" values
    {
      "iso_a4_210x297mm",
      "na_letter_8.5x11in"
    };
    static const char * const sides[] =	// "sides-supported" values
    {
      "one-sided",
      "two-sided-long-edge",
      "two-sided-short-edge"
    };

    printer_attrs = ippNew();
    ippAddString(printer_attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "media-default", NULL, "iso_a4_210x297mm");
    ippAddStrings(printer_attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "media-supported", 2, NULL, media);
    ippAddStrings(printer_attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "sides-supported", 3, NULL, sides);
    if (job->sides_default)
      ippAddString(printer_attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "sides-default", NULL, job->sides_default);
    if (job->mdh_default)
      ippAddString(printer_attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "multiple-document-handling-default", NULL, job->mdh_default);
    data.printer_attrs = printer_attrs;
  }

  if (job->job_attr)
  {
    snprintf(name, sizeof(name), "%s", job->job_attr);
    value    = strchr(name, '=');
    *value++ = '\0';
    job_attrs = ippNew();
    ippAddString(job_attrs, IPP_TAG_JOB, IPP_TAG_KEYWORD, name, NULL, value);
    data.job_attrs = job_attrs;
  }

  if (job->env)
  {
    snprintf(name, sizeof(name), "%s", job->env);
    value    = strchr(name, '=');
    *value++ = '\0';
    setenv(name, value, 1);
  }

  infd  = open(input, O_RDONLY);
  outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644);

  ret = cfFilterPDFToPDF(infd, outfd, 1, &data, NULL);

  close(infd);
  close(outfd);

  if (job->env)
    unsetenv(name);

  cupsFreeOptions(data.num_options, data.options);
  ippDelete(job_attrs);
  ippDelete(printer_attrs);

  if (ret)
  {
    printf("FAIL: job %d: cfFilterPDFToPDF() returned %d\n", number, ret);
    return (0);
  }

  summarize(output, got, sizeof(got));

  if (strcmp(got, job->expected))
  {
    printf("FAIL: job %d: expected \"%s\", got \"%s\"\n", number, job->expected, got);
    return (0);
  }

  printf("PASS: job %d\n", number);
  return (1);
}


//
// 'summarize()' - Summarize the output of a job.
//

static void
summarize(const char *filename,		// I - Output document
          char       *s,		// O - Summary
          size_t     size)		// I - Size of summary
{
  FILE		*fp;			// Output as text
  char		line[256],		// Header line
		copies[32] = "?",	// "%%PDFTOPDFNumCopies" value
		collate[32] = "?",	// "%%PDFTOPDFCollate" value
		geometry[2048] = "",	// Different page geometries
		pages[2048] = "",	// Input pages of all pages
		text[2048] = "";	// Different texts
  int		i;			// Looping var
  pdfio_file_t	*pdf;			// Output document
  size_t	p, j;			// Looping vars


  if ((fp = fopen(filename, "r")) != NULL)
  {
    for (i = 0; i < 10 && fgets(line, sizeof(line), fp); i ++)
    {
      sscanf(line, "%%%%PDFTOPDFNumCopies : %31s", copies);
      sscanf(line, "%%%%PDFTOPDFCollate : %31s", collate);
    }

    fclose(fp);
  }

  if ((pdf = pdfioFileOpen(filename, NULL, NULL, NULL, NULL)) == NULL)
  {
    snprintf(s, size, "output could not be opened");
    return;
  }

  for (p = 0; p < pdfioFileGetNumPages(pdf); p ++)
  {
    pdfio_obj_t		*obj = pdfioFileGetPage(pdf, p);
					// Output page
    pdfio_rect_t	box;		// Media box
    page_t		page;		// Page summary

    memset(&page, 0, sizeof(page));

    if (pdfioDictGetRect(pdfioObjGetDict(obj), "MediaBox", &box))
      snprintf(page.geometry, sizeof(page.geometry), "%.0fx%.0f", box.x2 - box.x1, box.y2 - box.y1);

    for (j = 0; j < pdfioPageGetNumStreams(obj); j ++)
      add_content(&page, pdfioPageOpenStream(obj, j, true));

    add_unique(geometry, sizeof(geometry), page.geometry);
    add(pages, sizeof(pages), "%s%s", p ? " " : "", page.pages[0] ? page.pages : "0");
    if (page.text[0])
      add_unique(text, sizeof(text), page.text);
  }

  pdfioFileClose(pdf);

  snprintf(s, size, "%s %s; %s; %s%s%s", copies, collate, geometry, pages, text[0] ? "; " : "", text);
}
