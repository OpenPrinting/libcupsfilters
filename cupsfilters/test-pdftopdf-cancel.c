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

#include <config.h>
#include <cupsfilters/filter.h>
#include <cupsfilters/libcups2-private.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>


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
// 'write_pdf()' - Write a PDF document with PAGES pages.
//

static int				// O - 0 on success
write_pdf(const char *filename)		// I - File name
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
// 'run_test()' - Run cfFilterPDFToPDF() and check that it stopped.
//

static int				// O - 1 if passed, 0 if failed
run_test(const char *name,		// I - Test name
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

int					// O - Exit status
main(void)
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

  if (write_pdf(input))
  {
    puts("FAIL: unable to write the input file");
    return (1);
  }

  passed &= run_test("fast copy, canceled at once", input, output, NULL, 0);
  passed &= run_test("fast copy, canceled after 2 pages", input, output,
		     NULL, 2);
  passed &= run_test("number-up=2, canceled after 1 page", input, output,
		     "2", 1);

  unlink(input);
  unlink(output);

  return (passed ? 0 : 1);
}
