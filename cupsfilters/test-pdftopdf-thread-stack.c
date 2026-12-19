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

#include <config.h>
#include <cupsfilters/filter.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TEST_PAGES	2		// Pages in the input document
#define STACK_SIZE	(1024 * 1024)	// Stack size of the filter thread

typedef struct test_s			// Filter thread data
{
  int		infd,			// Input file
		outfd,			// Output file
		ret;			// Filter status
} test_t;


//
// 'write_pdf()' - Write a PDF document with TEST_PAGES pages.
//

static int				// O - 0 on success
write_pdf(const char *filename)		// I - File name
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

int					// O - Exit status
main(void)
{
  char		input[] = "/tmp/test-pdftopdf-stack-in-XXXXXX",
		output[] = "/tmp/test-pdftopdf-stack-out-XXXXXX";
  int		fd;			// Temporary file
  test_t	t;			// Test data
  pthread_t	thread;			// Filter thread
  pthread_attr_t attr;			// Thread attributes
  struct stat	st;			// Output file information
  int		status = 1;		// Exit status


  if ((fd = mkstemp(input)) < 0 || close(fd) || write_pdf(input))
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
