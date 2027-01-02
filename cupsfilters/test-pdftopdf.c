#include <config.h>
#include <cupsfilters/filter.h>
#include <pdfio.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <pthread.h>
#include <math.h>
#include <pdfio-content.h>
#include <ctype.h>
#include <stdarg.h>

/* === cupsfilters/test-pdftopdf-null-value.c === */
//
// pdftopdf regression test for pages that PDFio cannot copy (Issue #287).
//
// pdfjam wraps every input page in a Form XObject whose /PTEX.InfoDict
// points to the original document information dictionary.  When that
// dictionary contains a null value (pdfCropMargins writes "/Title null"),
// PDFio fails to copy the XObject.  pdftopdf ignored the failure, dropped
// the first page (or its content) and still reported success.
//
// The filter must either reproduce every page with its content or fail
// with an error, never silently drop content.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//



//
// 'null_value_write_pdf()' - Write a two-page pdfjam-like PDF.
//
// Objects 4 and 6 are the per-page Form XObjects, both referencing the
// information dictionary (object 7) that contains null values.
//

static int				// O - 0 on success, 1 on error
null_value_write_pdf(const char *filename)		// I - PDF file to write
{
  FILE		*fp;			// PDF file
  long		offsets[10],		// Object offsets
		xref;			// Cross-reference table offset
  int		i,			// Looping var
		failed;			// Write failed?
  static const char * const form[2] =	// Form XObject contents
  {
    "0 0 1 rg 10 10 50 50 re f\n",
    "1 0 0 rg 20 20 50 50 re f\n"
  };
  static const char * const content[2] =// Page contents
  {
    "q /Im1 Do Q\n",
    "q /Im2 Do Q\n"
  };


  if ((fp = fopen(filename, "wb")) == NULL)
    return (1);

  fputs("%PDF-1.5\n", fp);
  offsets[1] = ftell(fp);
  fputs("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n", fp);
  offsets[2] = ftell(fp);
  fputs("2 0 obj\n<< /Type /Pages /Kids [3 0 R 5 0 R] /Count 2 >>\nendobj\n", fp);

  for (i = 0; i < 2; i ++)
  {
    int page = 3 + 2 * i;		// Page object number

    offsets[page] = ftell(fp);
    fprintf(fp, "%d 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
                "/Resources << /ProcSet [/PDF] /XObject << /Im%d %d 0 R >> >> "
                "/Contents %d 0 R >>\nendobj\n", page, i + 1, page + 1, 8 + i);
    offsets[page + 1] = ftell(fp);
    fprintf(fp, "%d 0 obj\n<< /Type /XObject /Subtype /Form /FormType 1 "
                "/BBox [0 0 100 100] /PTEX.PageNumber %d /PTEX.InfoDict 7 0 R "
                "/Length %zu >>\nstream\n%sendstream\nendobj\n",
            page + 1, i + 1, strlen(form[i]), form[i]);
  }

  offsets[7] = ftell(fp);
  fputs("7 0 obj\n<< /Producer (test) /Title null /Author null >>\nendobj\n", fp);

  for (i = 0; i < 2; i ++)
  {
    offsets[8 + i] = ftell(fp);
    fprintf(fp, "%d 0 obj\n<< /Length %zu >>\nstream\n%sendstream\nendobj\n",
            8 + i, strlen(content[i]), content[i]);
  }

  xref = ftell(fp);
  fputs("xref\n0 10\n0000000000 65535 f \n", fp);
  for (i = 1; i < 10; i ++)
    fprintf(fp, "%010ld 00000 n \n", offsets[i]);
  fprintf(fp, "trailer\n<< /Size 10 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n", xref);

  failed = ferror(fp);
  if (fclose(fp))
    failed = 1;

  return (failed);
}


//
// 'count_xobjects()' - Count the pages and the XObjects drawn on them.
//

static int				// O - 0 on success, 1 on error
count_xobjects(const char *filename,	// I - PDF file
               size_t     *num_pages,	// O - Number of pages
               size_t     *num_xobjects)// O - Number of XObjects
{
  pdfio_file_t	*pdf;			// PDF file
  size_t	i;			// Looping var


  *num_pages    = 0;
  *num_xobjects = 0;

  if ((pdf = pdfioFileOpen(filename, NULL, NULL, NULL, NULL)) == NULL)
    return (1);

  *num_pages = pdfioFileGetNumPages(pdf);

  for (i = 0; i < *num_pages; i ++)
  {
    pdfio_dict_t *resources,		// Page resources
		 *xobjects;		// XObject resources

    resources = pdfioDictGetDict(pdfioObjGetDict(pdfioFileGetPage(pdf, i)), "Resources");
    if (!resources)
      resources = pdfioObjGetDict(pdfioDictGetObj(pdfioObjGetDict(pdfioFileGetPage(pdf, i)), "Resources"));

    if ((xobjects = pdfioDictGetDict(resources, "XObject")) != NULL)
      *num_xobjects += pdfioDictGetNumPairs(xobjects);
  }

  pdfioFileClose(pdf);

  return (0);
}


//
// 'run_case()' - Run pdftopdf with the given options and check the output.
//

static int				// O - 0 on success, 1 on failure
run_case(const char *input,		// I - Input PDF
         const char *output,		// I - Output PDF
         const char *options,		// I - Job options
         size_t     expected_pages)	// I - Expected number of output pages
{
  cf_filter_data_t data;		// Filter data
  int		inputfd,		// Input file
		outputfd,		// Output file
		status,			// Filter status
		failed;			// Test failed?
  size_t	num_pages,		// Number of output pages
		num_xobjects;		// Number of XObjects in output


  if ((inputfd = open(input, O_RDONLY)) < 0)
    return (1);

  if ((outputfd = open(output, O_CREAT | O_TRUNC | O_WRONLY, 0600)) < 0)
  {
    close(inputfd);
    return (1);
  }

  memset(&data, 0, sizeof(data));
  data.copies             = 1;
  data.content_type       = "application/pdf";
  data.final_content_type = "application/vnd.cups-pdf";
  data.back_pipe[0]       = data.back_pipe[1] = -1;
  data.side_pipe[0]       = data.side_pipe[1] = -1;
#if CUPS_VERSION_MAJOR >= 3
  data.num_options        = cupsParseOptions(options, /*end*/NULL, 0, &data.options);
#else
  data.num_options        = cupsParseOptions(options, 0, &data.options);
#endif // CUPS_VERSION_MAJOR >= 3

  status = cfFilterPDFToPDF(inputfd, outputfd, 1, &data, NULL);

  close(inputfd);
  close(outputfd);
  cupsFreeOptions(data.num_options, data.options);

  if (status)
  {
    // Failing with an error is acceptable when PDFio cannot copy the page...
    printf("%s: status=%d (reported failure): PASS\n", options, status);
    unlink(output);
    return (0);
  }

  failed = count_xobjects(output, &num_pages, &num_xobjects) ||
           num_pages != expected_pages || num_xobjects != 2;

  printf("%s: status=0, pages=%u (expected %u), xobjects=%u (expected 2): %s\n",
         options, (unsigned)num_pages, (unsigned)expected_pages,
         (unsigned)num_xobjects, failed ? "FAIL" : "PASS");

  unlink(output);

  return (failed);
}


//
// 'main()' - Main entry.
//

static int
test_pdftopdf_null_value_run(void)
{
  char	directory[] = "pdftopdf-null-value.XXXXXX",
	input[1024],			// Input PDF
	output[1024];			// Output PDF
  int	failed = 0;			// Test failed?
  int	major = 0,			// PDFio version numbers
	minor = 0,
	patch = 0;


  // PDFio before 1.6.5 crashes in pdfioPageCopy() when a value cannot be
  // copied, which pdftopdf cannot prevent, so skip the test there...
  sscanf(PDFIO_VERSION, "%d.%d.%d", &major, &minor, &patch);
  if (major < 1 || (major == 1 && (minor < 6 || (minor == 6 && patch < 5))))
  {
    printf("SKIP: PDFio %s crashes on failed page copies, need 1.6.5 or later.\n", PDFIO_VERSION);
    return (77);
  }

  if (!mkdtemp(directory))
    return (1);

  snprintf(input, sizeof(input), "%s/input.pdf", directory);
  snprintf(output, sizeof(output), "%s/output.pdf", directory);

  if (null_value_write_pdf(input))
  {
    unlink(input);
    rmdir(directory);
    return (1);
  }

  failed |= run_case(input, output, "PageSize=Letter", 2);
  failed |= run_case(input, output, "PageSize=Letter number-up=2", 1);

  unlink(input);
  if (rmdir(directory))
    failed = 1;

  return (failed);
}

/* === cupsfilters/test-pdftopdf-cancel.c === */
//
// Regression test: cfFilterPDFToPDF() must stop when the job gets
// canceled, both when it copies the pages as they are and when it lays
// them out (number-up).
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <cupsfilters/libcups2-private.h>


#define PAGES	8			// Pages in the input document


static int	cancel_after;		// Calls before reporting cancel
static int	cancel_calls;		// Calls of canceled() so far
static int	errors;			// Error messages logged


//
// 'canceled()' - Report the job as canceled after "cancel_after" calls.
//

static int				// O - 1 = canceled
canceled(void *data)			// I - Unused
{
  (void)data;

  return (++ cancel_calls > cancel_after);
}


//
// 'logfunc()' - Count the error messages.
//

static void
logfunc(void             *data,		// I - Unused
        cf_loglevel_t    level,		// I - Log level
        const char       *message,	// I - Unused
        ...)
{
  (void)data;
  (void)message;

  if (level == CF_LOGLEVEL_ERROR)
    errors ++;
}


//
// 'cancel_write_pdf()' - Write a PDF document with PAGES pages.
//

static int				// O - 0 on success
cancel_write_pdf(const char *filename)		// I - File name
{
  FILE		*fp;			// PDF file
  long		offsets[3 + 2 * PAGES],	// Object offsets
		xref;			// Cross-reference table offset
  int		i,			// Looping var
		count = 3 + 2 * PAGES,	// Number of objects + 1
		failed;			// Write failed?
  static const char content[] = "0 0 1 rg 10 10 50 50 re f\n";
					// Page content


  if ((fp = fopen(filename, "wb")) == NULL)
    return (1);

  fputs("%PDF-1.4\n", fp);
  offsets[1] = ftell(fp);
  fputs("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n", fp);
  offsets[2] = ftell(fp);
  fputs("2 0 obj\n<< /Type /Pages /Kids [", fp);
  for (i = 0; i < PAGES; i ++)
    fprintf(fp, " %d 0 R", 3 + 2 * i);
  fprintf(fp, " ] /Count %d >>\nendobj\n", PAGES);

  for (i = 0; i < PAGES; i ++)
  {
    offsets[3 + 2 * i] = ftell(fp);
    fprintf(fp, "%d 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
                "/Resources << >> /Contents %d 0 R >>\nendobj\n",
	    3 + 2 * i, 4 + 2 * i);
    offsets[4 + 2 * i] = ftell(fp);
    fprintf(fp, "%d 0 obj\n<< /Length %zu >>\nstream\n%sendstream\nendobj\n",
	    4 + 2 * i, strlen(content), content);
  }

  xref = ftell(fp);
  fprintf(fp, "xref\n0 %d\n0000000000 65535 f \n", count);
  for (i = 1; i < count; i ++)
    fprintf(fp, "%010ld 00000 n \n", offsets[i]);
  fprintf(fp, "trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
          count, xref);

  failed = ferror(fp);
  if (fclose(fp))
    failed = 1;

  return (failed);
}


//
// 'cancel_run_test()' - Run cfFilterPDFToPDF() and check that it stopped.
//

static int				// O - 1 if passed, 0 if failed
cancel_run_test(const char *name,		// I - Test name
         const char *input,		// I - Input file
         const char *output,		// I - Output file
         const char *number_up,		// I - "number-up" value or NULL
         int        after)		// I - Calls before cancel
{
  cf_filter_data_t	data;		// Filter data
  int			infd,		// Input file
			outfd,		// Output file
			ret;		// Filter status
  struct stat		st;		// Output file information


  memset(&data, 0, sizeof(data));
  data.printer            = "test";
  data.job_id             = 1;
  data.job_user           = "user";
  data.job_title          = "title";
  data.copies             = 1;
  data.content_type       = "application/pdf";
  data.final_content_type = "application/pdf";
  data.logfunc            = logfunc;
  data.iscanceledfunc     = canceled;
  if (number_up)
    data.num_options = cupsAddOption("number-up", number_up, 0, &data.options);

  cancel_after = after;
  cancel_calls = 0;
  errors       = 0;

  infd  = open(input, O_RDONLY);
  outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (infd < 0 || outfd < 0)
  {
    printf("FAIL: %s: unable to open files\n", name);
    return (0);
  }

  ret = cfFilterPDFToPDF(infd, outfd, 1, &data, NULL);

  close(infd);
  close(outfd);
  cupsFreeOptions(data.num_options, data.options);

  if (stat(output, &st))
    st.st_size = -1;

  if (!ret || cancel_calls == 0 || errors || st.st_size != 0)
  {
    printf("FAIL: %s: status=%d, canceled() called %d times, %d errors, "
           "%ld bytes of output\n", name, ret, cancel_calls, errors,
	   (long)st.st_size);
    return (0);
  }

  printf("PASS: %s\n", name);
  return (1);
}


//
// 'main()' - Run the tests.
//

static int
test_pdftopdf_cancel_run(void)
{
  char	input[] = "/tmp/pdftopdf-cancel-XXXXXX.pdf",
	output[] = "/tmp/pdftopdf-cancel-XXXXXX.out";
  int	fd,				// Temporary file
	passed = 1;			// All tests passed?


  if ((fd = mkstemps(input, 4)) < 0)
    return (1);
  close(fd);
  if ((fd = mkstemps(output, 4)) < 0)
    return (1);
  close(fd);

  if (cancel_write_pdf(input))
  {
    puts("FAIL: unable to write the input file");
    return (1);
  }

  passed &= cancel_run_test("fast copy, canceled at once", input, output, NULL, 0);
  passed &= cancel_run_test("fast copy, canceled after 2 pages", input, output,
		     NULL, 2);
  passed &= cancel_run_test("number-up=2, canceled after 1 page", input, output,
		     "2", 1);

  unlink(input);
  unlink(output);

  return (passed ? 0 : 1);
}

/* === cupsfilters/test-pdftopdf-thread-stack.c === */
//
// Regression test: cfFilterPDFToPDF() must work in a thread with a small
// stack.  Printer Applications run filters in their job threads (or in
// children fork()ed from them), and threads get small stacks, for
// example 2 MB with glibc when the stack limit is "unlimited", or 128 kB
// with musl.  pdftopdf used to keep 3.6 MB of data on the stack and
// crashed there.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//


#define TEST_PAGES	2		// Pages in the input document
#define STACK_SIZE	(1024 * 1024)	// Stack size of the filter thread

typedef struct test_s			// Filter thread data
{
  int		infd,			// Input file
		outfd,			// Output file
		ret;			// Filter status
} test_t;


//
// 'thread_stack_write_pdf()' - Write a PDF document with TEST_PAGES pages.
//

static int				// O - 0 on success
thread_stack_write_pdf(const char *filename)		// I - File name
{
  FILE		*fp;			// PDF file
  long		offsets[3 + 2 * TEST_PAGES],	// Object offsets
		xref;			// Cross-reference table offset
  int		i,			// Looping var
		count = 3 + 2 * TEST_PAGES,	// Number of objects + 1
		failed;			// Write failed?
  static const char content[] = "0 0 1 rg 10 10 50 50 re f\n";
					// Page content


  if ((fp = fopen(filename, "wb")) == NULL)
    return (1);

  fputs("%PDF-1.4\n", fp);
  offsets[1] = ftell(fp);
  fputs("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n", fp);
  offsets[2] = ftell(fp);
  fputs("2 0 obj\n<< /Type /Pages /Kids [", fp);
  for (i = 0; i < TEST_PAGES; i ++)
    fprintf(fp, " %d 0 R", 3 + 2 * i);
  fprintf(fp, " ] /Count %d >>\nendobj\n", TEST_PAGES);

  for (i = 0; i < TEST_PAGES; i ++)
  {
    offsets[3 + 2 * i] = ftell(fp);
    fprintf(fp, "%d 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
                "/Resources << >> /Contents %d 0 R >>\nendobj\n",
	    3 + 2 * i, 4 + 2 * i);
    offsets[4 + 2 * i] = ftell(fp);
    fprintf(fp, "%d 0 obj\n<< /Length %zu >>\nstream\n%sendstream\nendobj\n",
	    4 + 2 * i, strlen(content), content);
  }

  xref = ftell(fp);
  fprintf(fp, "xref\n0 %d\n0000000000 65535 f \n", count);
  for (i = 1; i < count; i ++)
    fprintf(fp, "%010ld 00000 n \n", offsets[i]);
  fprintf(fp, "trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
          count, xref);

  failed = ferror(fp);
  if (fclose(fp))
    failed = 1;

  return (failed);
}


//
// 'run_filter()' - Run cfFilterPDFToPDF() (thread function).
//

static void *				// O - Unused
run_filter(void *arg)			// I - Test data
{
  test_t		*t = (test_t *)arg;
  cf_filter_data_t	data;		// Filter data


  memset(&data, 0, sizeof(data));
  data.printer            = "test";
  data.job_id             = 1;
  data.job_user           = "user";
  data.job_title          = "title";
  data.copies             = 1;
  data.content_type       = "application/pdf";
  data.final_content_type = "application/pdf";

  t->ret = cfFilterPDFToPDF(t->infd, t->outfd, 1, &data, NULL);

  return (NULL);
}


//
// 'main()' - Run the test.
//

static int
test_pdftopdf_thread_stack_run(void)
{
  char		input[] = "/tmp/test-pdftopdf-stack-in-XXXXXX",
		output[] = "/tmp/test-pdftopdf-stack-out-XXXXXX";
  int		fd;			// Temporary file
  test_t	t;			// Test data
  pthread_t	thread;			// Filter thread
  pthread_attr_t attr;			// Thread attributes
  struct stat	st;			// Output file information
  int		status = 1;		// Exit status


  if ((fd = mkstemp(input)) < 0 || close(fd) || thread_stack_write_pdf(input))
  {
    puts("FAIL: unable to write the input PDF");
    return (1);
  }

  if ((fd = mkstemp(output)) < 0)
  {
    puts("FAIL: unable to create the output file");
    unlink(input);
    return (1);
  }
  close(fd);

  t.infd  = open(input, O_RDONLY);
  t.outfd = open(output, O_WRONLY | O_TRUNC);
  t.ret   = -1;

  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, STACK_SIZE);

  if (t.infd < 0 || t.outfd < 0 ||
      pthread_create(&thread, &attr, run_filter, &t))
    puts("FAIL: unable to start the filter thread");
  else
  {
    pthread_join(thread, NULL);
    close(t.infd);
    close(t.outfd);

    if (stat(output, &st))
      st.st_size = 0;

    if (t.ret != 0 || st.st_size == 0)
      printf("FAIL: status=%d, %ld bytes of output\n", t.ret,
	     (long)st.st_size);
    else
    {
      printf("PASS: cfFilterPDFToPDF() in a thread with a %d kB stack\n",
	     STACK_SIZE / 1024);
      status = 0;
    }
  }

  pthread_attr_destroy(&attr);
  unlink(input);
  unlink(output);

  return (status);
}

/* === cupsfilters/test-pdftopdf-printer-defaults.c === */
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

#include <cupsfilters/libcups2-private.h>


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
                 int        first,	// I - First page (0 - 5)
                 int        num_pages)	// I - Number of pages
{
  static const double sizes[6][2] =	// Page sizes
  {
    { 595.28, 841.89 },			// A4
    { 841.89, 1190.55 },		// A3
    { 595.28, 841.89 },			// A4
    { 841.89, 595.28 },			// A4 landscape
    { 841.89, 595.28 },			// A4 via /Rotate 90
    { 400.0, 300.0 }			// Small landscape page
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
					//     10 = A3+A4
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
  }			sizes[7][2] =	// Supported sizes per printer
  {
    { { "na_letter_8.5x11in", 21590, 27940 }, { "iso_a4_210x297mm", 21000, 29700 } },
    { { "iso_a4_210x297mm", 21000, 29700 }, { "iso_a3_297x420mm", 29700, 42000 } },
    { { "na_letter_8.5x11in", 21590, 27940 }, { "na_ledger_11x17in", 27940, 43180 } },
    { { "iso_a4_210x297mm", 21000, 29700 }, { "custom_a3-wide_420x297mm", 42000, 29700 } },
    { { "iso_a4_210x297mm", 21000, 29700 }, { "custom_a4-wide_297x210mm", 29700, 21000 } },
    { { "na_letter_8.5x11in", 21590, 27940 }, { "custom_max_8.5x14in", 21590, 35560 } },
    { { "iso_a3_297x420mm", 29700, 42000 }, { "iso_a4_210x297mm", 21000, 29700 } }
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
             pdfio_rect_t *box)		// I - Media box of the output page
{
  pdfio_stream_t *st;			// Page content
  char		token[1024];		// Token of the page content
  double	m[6] = { 0.0 },		// Matrix which places the input page
		x, y;			// Corner of the square on the output page
  int		i,			// Looping var
		found;			// Matrix found?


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
//                      square_state() behind each size.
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
  char			got[256] = "";	// Page sizes in output order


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

    snprintf(got + strlen(got), sizeof(got) - strlen(got), "%s%.0fx%.0f%s%s", i ? "," : "", box.x2 - box.x1, box.y2 - box.y1, (int)pdfioDictGetNumber(dict, "Rotate") % 180 ? " turned" : "", square_state(pdfioFileGetPage(pdf, i), &box));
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

static int
test_pdftopdf_printer_defaults_run(void)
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
    if (!run_media_test("mixed sizes, Letter+A4 printer, print-scaling=fit", 1, "print-scaling=fit", "595x842,595x842 scaled,595x842,595x842", input, output))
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

/* === cupsfilters/test-pdftopdf-job-matrix.c === */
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

#include <cupsfilters/libcups2-private.h>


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
static int	job_matrix_make_input(const char *filename);
static int	run_job(const job_t *job, int number, const char *input, const char *output);
static void	summarize(const char *filename, char *s, size_t size);


//
// 'main()' - Run the jobs.
//

static int
test_pdftopdf_job_matrix_run(void)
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
      "1 false; 595x842 cm[1.00 0.00 0.00 1.00 0.00 0.00]; 1 2 3 4" },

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
      "1 false; 595x842 cm[0.00 0.71 -0.71 0.00 595.00 210.77]; 1 2 3 4" }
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

  if (!job_matrix_make_input(input))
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
// 'job_matrix_make_input()' - Create the 4-page A4 test document, each page showing
//                  "Page N" tagged "/CFPageN".
//

static int				// O - 1 on success, 0 on failure
job_matrix_make_input(const char *filename)	// I - Output filename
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

int
main(void)
{
  int status = 0;

  status |= test_pdftopdf_null_value_run();
  status |= test_pdftopdf_cancel_run();
  status |= test_pdftopdf_thread_stack_run();
  status |= test_pdftopdf_printer_defaults_run();
  status |= test_pdftopdf_job_matrix_run();

  return (status ? 1 : 0);
}
