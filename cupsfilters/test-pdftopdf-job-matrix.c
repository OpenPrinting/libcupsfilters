//
// Regression test: run cfFilterPDFToPDF() on a 4-page document with a
// range of job options, printer defaults and environment variables, and
// print what each job produced, so that test-pdftopdf-job-matrix.sh can
// compare it with test-pdftopdf-job-matrix.expected.
//
// The jobs cover copies and collating, duplex, job sheets with job name
// and user from options, attributes and the environment, page sizes,
// margins, scaling, number-up, booklets, page sets and ranges, page
// labels, mirroring and orientation.  For each job the output shows the
// "%%PDFTOPDFNumCopies" and "%%PDFTOPDFCollate" comments and, for every
// page, the media size, the transformation matrices, the input pages
// placed on it (none for a blank page) and the text pdftopdf wrote on it.
//
// After an intended change of the output, update the expected file with
//
//   ./test-pdftopdf-job-matrix > cupsfilters/test-pdftopdf-job-matrix.expected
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
		*mdh_default;		// Printer's
					// "multiple-document-handling-default"
					// or NULL
  int		printer_attrs;		// Give printer attributes?
  const char	*title,			// Job title or NULL
		*user,			// Job user or NULL
		*job_attr,		// Job attribute ("name=value") or NULL
		*options,		// Job options
		*env;			// Environment variable ("NAME=value")
					// or NULL
} job_t;


//
// Text of one page...
//

static void	add(char *summary, size_t size, const char *format, ...);
static void	add_content(char *summary, size_t size, pdfio_stream_t *st);
static int	make_input(const char *filename);
static void	print_output(const char *filename);
static int	run_job(const job_t *job, int number, const char *input, const char *output);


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
    { 1, "application/pdf", NULL, NULL, 0, NULL, NULL, NULL, "", NULL },
    { 3, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "", NULL },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "", NULL },
    { 3, "application/pdf", NULL, NULL, 1, NULL, NULL, NULL, "", NULL },
    { 3, "application/pdf", NULL, "separate-documents-uncollated-copies", 1, NULL, NULL, NULL, "", NULL },
    { 3, "application/vnd.cups-raster", NULL, "separate-documents-uncollated-copies", 1, NULL, NULL, NULL, "hardware-copies=true hardware-collate=false", NULL },
    { 3, "application/vnd.cups-raster", NULL, "separate-documents-collated-copies", 1, NULL, NULL, NULL, "hardware-copies=true hardware-collate=false", NULL },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, "multiple-document-handling=separate-documents-uncollated-copies", "hardware-copies=true", NULL },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "copies=2", NULL },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "Collate=false sheet-collate=uncollated hardware-copies=true hardware-collate=false", NULL },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "Collate=yes hardware-copies=true hardware-collate=false", NULL },
    { 3, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "Collate=ON hardware-copies=true", NULL },
    { 3, "application/pdf", NULL, NULL, 1, NULL, NULL, NULL, "Collate=True", NULL },
    { 3, "image/pwg-raster", NULL, NULL, 1, NULL, NULL, NULL, "hardware-copies=true sheet-collate=collated", NULL },
    { 3, "application/pdf", NULL, "separate-documents-collated-copies", 1, NULL, NULL, NULL, "", NULL },

    // Duplex from the printer default, options, attributes and environment
    { 1, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "", NULL },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "page-ranges=1-3", NULL },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "sides=one-sided page-ranges=1-3", NULL },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "Duplex=None page-ranges=1-3", NULL },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, "sides=one-sided", "page-ranges=1-3", NULL },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "page-ranges=1-3", "IPP_SIDES=one-sided" },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "page-ranges=1-3", "IPP_SIDES_DEFAULT=one-sided" },
    { 3, "application/vnd.cups-raster", "two-sided-long-edge", NULL, 1, NULL, NULL, NULL, "page-ranges=1-3", "IPP_DUPLEX=None" },
    { 3, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "page-ranges=1-3", "IPP_SIDES=two-sided-long-edge" },
    { 2, "image/urf", "two-sided-short-edge", NULL, 1, NULL, NULL, NULL, "page-ranges=1-3 Collate=True", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "multiple-document-handling=single-document-new-sheet sides=two-sided-long-edge", NULL },

    // Job sheets with the job name and user from all sources
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "My Title", "alice", NULL, "job-sheets=standard,standard", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "My Title", "alice", NULL, "job-sheets=standard,none job-name=OptName job-originating-user-name=bob", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "", "", NULL, "job-sheets=standard,none", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "job-sheets=standard,none", "IPP_JOB_NAME=EnvName" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "My Title", "alice", NULL, "job-sheets=standard,none", "IPP_JOB_NAME=EnvName" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "My Title", "alice", NULL, "job-sheets=standard,none", "IPP_JOB_NAME_DEFAULT=EnvDef" },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, "My Title", "alice", NULL, "job-sheets=standard,none", "IPP_JOB_ORIGINATING_USER_NAME=envuser" },

    // Page size, margins and scaling
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "media=na_letter_8.5x11in", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "media=na_letter_8.5x11in", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "PageSize=Letter print-scaling=fit", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "media-left-margin=2000 media-bottom-margin=1000 media-right-margin=500 media-top-margin=300", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "media-left-margin=2000", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "print-scaling=fill", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "fit-to-page=true", NULL },

    // Page layout and selection
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "number-up=2", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 0, NULL, NULL, NULL, "booklet=on", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "number-up=6 number-up-layout=tblr page-border=double-thick", NULL },
    { 1, "image/pwg-raster", NULL, NULL, 1, NULL, NULL, NULL, "outputorder=reverse page-set=even", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "page-label=Secret mirror=true", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "input-page-ranges=2-3", NULL },
    { 1, "application/vnd.cups-raster", NULL, NULL, 1, NULL, NULL, NULL, "orientation-requested=4", NULL }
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
    puts("unable to create the test document");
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
// 'add()' - Append to a page summary.
//

static void
add(char       *summary,		// I - Page summary
    size_t     size,			// I - Size of summary buffer
    const char *format,			// I - printf() format
    ...)				// I - Arguments
{
  size_t	len = strlen(summary);	// Current length
  va_list	ap;			// Arguments


  va_start(ap, format);
  vsnprintf(summary + len, size - len, format, ap);
  va_end(ap);
}


//
// 'add_content()' - Add the matrices, input pages and text of a content
//                   stream to a page summary.
//
// pdftopdf copies the content of the input pages into the output page, so
// their "/CFPageN" tags show which input pages a page holds, in order.
//

static void
add_content(char           *summary,	// I - Page summary
            size_t         size,	// I - Size of summary buffer
            pdfio_stream_t *st)		// I - Content stream
{
  char		buffer[65536],		// Stream data
		*ptr,			// Pointer into data
		*start,			// Start of token
		number[6][32],		// Last numbers
		text[1024];		// Text string
  int		num_numbers = 0;	// Number of numbers
  size_t	total = 0,		// Bytes read
		len;			// Length of token or string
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
    }
    else if (*ptr == '(')
    {
      // Text string, add all but the "Page N" of the input pages
      int nest = 0;			// Nesting of parentheses

      for (ptr ++, len = 0; *ptr && (nest || *ptr != ')'); ptr ++)
      {
        if (*ptr == '\\' && ptr[1])
          ptr ++;
        else if (*ptr == '(')
          nest ++;
        else if (*ptr == ')')
          nest --;

        if (len < sizeof(text) - 1)
          text[len ++] = *ptr;
      }

      if (*ptr)
        ptr ++;

      text[len] = '\0';
      if (strncmp(text, "Page ", 5) || !isdigit(text[5] & 255))
        add(summary, size, " \"%s\"", text);

      num_numbers = 0;
    }
    else
    {
      for (start = ptr; *ptr && !isspace(*ptr & 255) && *ptr != '('; ptr ++);

      len = (size_t)(ptr - start);

      if (len < sizeof(number[0]) && (isdigit(*start & 255) || *start == '-' || *start == '.'))
      {
        // Keep the last 6 numbers for the "cm" operator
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
      {
        int  i;				// Looping var
        char value[32];			// Rounded value

        add(summary, size, " cm[");
        for (i = 0; i < 6; i ++)
        {
          snprintf(value, sizeof(value), "%.2f", strtod(number[i], NULL));
          add(summary, size, "%s%s", i ? " " : "", strcmp(value, "-0.00") ? value : "0.00");
        }
        add(summary, size, "]");
      }
      else if (len > 7 && !strncmp(start, "/CFPage", 7))
      {
        add(summary, size, " %.*s", (int)(len - 7), start + 7);
      }

      num_numbers = 0;
    }
  }
}

//
// 'make_input()' - Create the 4-page test document.
//
// Each A4 page shows "Page N" in a section tagged "/CFPageN".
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
// 'print_output()' - Print the comments and pages of a job's output.
//

static void
print_output(const char *filename)	// I - Output document
{
  FILE		*fp;			// Output as text
  char		line[256];		// Header line
  int		i;			// Looping var
  pdfio_file_t	*pdf;			// Output document
  size_t	p, j;			// Looping vars
  static char	summary[65536];		// Page summary


  if ((fp = fopen(filename, "r")) != NULL)
  {
    for (i = 0; i < 10 && fgets(line, sizeof(line), fp); i ++)
    {
      if (!strncmp(line, "%%PDFTOPDF", 10))
        printf("  %s", line + 2);
    }

    fclose(fp);
  }

  if ((pdf = pdfioFileOpen(filename, NULL, NULL, NULL, NULL)) == NULL)
  {
    puts("  output could not be opened");
    return;
  }

  for (p = 0; p < pdfioFileGetNumPages(pdf); p ++)
  {
    pdfio_obj_t		*page = pdfioFileGetPage(pdf, p);
					// Output page
    pdfio_dict_t	*dict = pdfioObjGetDict(page);
					// Page dictionary
    pdfio_rect_t	box;		// Media box
    double		rotate;		// Page rotation

    summary[0] = '\0';

    if (pdfioDictGetRect(dict, "MediaBox", &box))
      add(summary, sizeof(summary), " %.0fx%.0f", box.x2 - box.x1, box.y2 - box.y1);

    if ((rotate = pdfioDictGetNumber(dict, "Rotate")) != 0.0)
      add(summary, sizeof(summary), " rotate=%.0f", rotate);

    for (j = 0; j < pdfioPageGetNumStreams(page); j ++)
      add_content(summary, sizeof(summary), pdfioPageOpenStream(page, j, true));

    printf("  page %u:%s\n", (unsigned)p + 1, summary);
  }

  pdfioFileClose(pdf);
}

//
// 'run_job()' - Run one job and print its output.
//

static int				// O - 1 if the job worked, 0 if not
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
  char			env[256] = "";	// Environment variable name


  printf("job %d: %d %s, %s", number, job->copies, job->copies == 1 ? "copy" : "copies", job->final_type);
  if (job->printer_attrs)
    printf(", printer attributes");
  if (job->sides_default)
    printf(", sides-default=%s", job->sides_default);
  if (job->mdh_default)
    printf(", multiple-document-handling-default=%s", job->mdh_default);
  printf(", title=%s, user=%s", job->title ? job->title : "(none)", job->user ? job->user : "(none)");
  if (job->env)
    printf(", %s", job->env);
  putchar('\n');  if (job->job_attr)
    printf("  attribute: %s\n", job->job_attr);
  if (job->options[0])
    printf("  options: %s\n", job->options);

  memset(&data, 0, sizeof(data));

  data.printer            = (char *)"test";
  data.job_id             = 1;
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
    char	name[256],		// Attribute name
		*value;			// Attribute value

    snprintf(name, sizeof(name), "%s", job->job_attr);
    if ((value = strchr(name, '=')) != NULL)
    {
      *value++ = '\0';
      job_attrs = ippNew();
      ippAddString(job_attrs, IPP_TAG_JOB, IPP_TAG_KEYWORD, name, NULL, value);
      data.job_attrs = job_attrs;
    }
  }

  if (job->env)
  {
    char *value;			// Variable value

    snprintf(env, sizeof(env), "%s", job->env);
    if ((value = strchr(env, '=')) != NULL)
    {
      *value++ = '\0';
      setenv(env, value, 1);
    }
  }

  infd  = open(input, O_RDONLY);
  outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644);

  ret = cfFilterPDFToPDF(infd, outfd, 1, &data, NULL);

  close(infd);
  close(outfd);

  if (env[0])
    unsetenv(env);

  cupsFreeOptions(data.num_options, data.options);
  ippDelete(job_attrs);
  ippDelete(printer_attrs);

  if (ret)
  {
    printf("  cfFilterPDFToPDF() returned %d\n", ret);
    return (0);
  }

  print_output(output);

  return (1);
}
