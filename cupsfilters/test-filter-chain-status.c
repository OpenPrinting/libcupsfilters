//
// Regression test for the exit status returned by cfFilterChain().
//
// The exit status of the last filter in the chain (usually a CUPS
// backend) must be passed on, so that, for example, a job canceled at
// the printer (CUPS_BACKEND_CANCEL = 5) is not reported as a plain
// failure (1).  A chain stopped because the job got canceled must not
// be reported as success.
//
// Also, the forked filter processes of cfFilterChain() and
// cfFilterPOpen() must not write out the caller's unflushed stdio
// buffers a second time.
//
// And the log lines which several filter processes write at the same
// time with cfCUPSLogFunc() must each arrive in one piece.
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//

#include "config.h"
#include <cupsfilters/filter.h>
#include <cupsfilters/libcups2-private.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define LOG_WRITERS 4
#define LOG_LINES   2000

static int
exit_filter(int inputfd, int outputfd, int seekable,
            cf_filter_data_t *data, void *parameters)
{
  (void)inputfd;
  (void)outputfd;
  (void)seekable;
  (void)data;
  return (*(int *)parameters);
}

static int
sleep_filter(int inputfd, int outputfd, int seekable,
             cf_filter_data_t *data, void *parameters)
{
  (void)inputfd;
  (void)outputfd;
  (void)seekable;
  (void)data;
  (void)parameters;
  sleep(10);
  return (0);
}

static int
run_canceled_chain(void)
{
  cups_array_t *chain = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
  cf_filter_filter_in_chain_t filters[2] = {
    { sleep_filter, NULL, "first" },
    { sleep_filter, NULL, "last" }
  };
  cf_filter_data_t data = { 0 };
  int canceled = 1;
  int inputfd, outputfd, result;

  if (!chain)
    return (-1);
  cupsArrayAdd(chain, &filters[0]);
  cupsArrayAdd(chain, &filters[1]);
  inputfd = open("/dev/null", O_RDONLY);
  outputfd = open("/dev/null", O_WRONLY);
  if (inputfd < 0 || outputfd < 0)
  {
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0)
      close(outputfd);
    cupsArrayDelete(chain);
    return (-1);
  }
  data.iscanceledfunc = cfCUPSIsCanceledFunc;
  data.iscanceleddata = &canceled;
  result = cfFilterChain(inputfd, outputfd, 0, &data, chain);
  cupsArrayDelete(chain);
  return (result);
}

static int
run_chain(int first_status, int last_status)
{
  cups_array_t *chain = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
  cf_filter_filter_in_chain_t filters[2] = {
    { exit_filter, &first_status, "first" },
    { exit_filter, &last_status, "last" }
  };
  cf_filter_data_t data = { 0 };
  int inputfd, outputfd, result;

  if (!chain)
    return (-1);
  cupsArrayAdd(chain, &filters[0]);
  cupsArrayAdd(chain, &filters[1]);
  inputfd = open("/dev/null", O_RDONLY);
  outputfd = open("/dev/null", O_WRONLY);
  if (inputfd < 0 || outputfd < 0)
  {
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0)
      close(outputfd);
    cupsArrayDelete(chain);
    return (-1);
  }
  result = cfFilterChain(inputfd, outputfd, 0, &data, chain);
  cupsArrayDelete(chain);
  return (result);
}

//
// Return how often a line which the caller left in a stdio buffer
// ends up in the file after running filters with cfFilterChain() or
// cfFilterPOpen().
//

static int
count_buffered_line(int use_popen)
{
  cups_array_t *chain = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
  int status = 0;
  cf_filter_filter_in_chain_t filters[2] = {
    { exit_filter, &status, "first" },
    { exit_filter, &status, "last" }
  };
  cf_filter_data_t data = { 0 };
  char tmpl[] = "/tmp/test-filter-chain-status.XXXXXX", line[256], buf[256];
  int fd, pid, lines = 0;
  FILE *fp;

  if (!chain || (fd = mkstemp(tmpl)) < 0 || !(fp = fdopen(fd, "w+")))
    return (-1);
  unlink(tmpl);
  cupsArrayAdd(chain, &filters[0]);
  cupsArrayAdd(chain, &filters[1]);
  fputs("buffered\n", fp);
  if (use_popen)
  {
    if ((fd = cfFilterPOpen(exit_filter, open("/dev/null", O_RDONLY), -1, 0,
			    &data, &status, &pid)) >= 0)
    {
      while (read(fd, buf, sizeof(buf)) > 0);
      cfFilterPClose(fd, pid, &data);
    }
  }
  else
    cfFilterChain(open("/dev/null", O_RDONLY), open("/dev/null", O_WRONLY), 0,
		  &data, chain);
  cupsArrayDelete(chain);
  rewind(fp);
  while (fgets(line, sizeof(line), fp))
    lines ++;
  fclose(fp);
  return (lines);
}

//
// Let several processes log with cfCUPSLogFunc() at the same time, to
// one pipe as the filter processes of a CUPS job do, and return how
// many of the lines do not arrive in one piece. Every 50th line is
// longer than the buffer of cfCUPSLogFunc(), on systems which write a
// line of that length to a pipe in one piece (PIPE_BUF).
//

static int
count_broken_log_lines(void)
{
  char filler[3001], line[4096], expected[4096];
  int fds[2], saved, i, j, whole = 0, error = 0;
  pid_t pids[LOG_WRITERS];
  FILE *fp;

  memset(filler, 'x', sizeof(filler) - 1);
  filler[sizeof(filler) - 1] = '\0';
  if (PIPE_BUF < (int)sizeof(line))
    filler[0] = '\0';
  fflush(stderr);
  if (pipe(fds))
    return (-1);
  if ((saved = dup(2)) < 0)
  {
    close(fds[0]);
    close(fds[1]);
    return (-1);
  }
  dup2(fds[1], 2);
  close(fds[1]);
  for (i = 0; i < LOG_WRITERS; i ++)
    if ((pids[i] = fork()) == 0)
    {
      close(fds[0]);
      for (j = 0; j < LOG_LINES; j ++)
	cfCUPSLogFunc(NULL, CF_LOGLEVEL_DEBUG, "writer %d line %d %s", i, j,
		      j % 50 ? "" : filler);
      _exit(0);
    }
  dup2(saved, 2);
  close(saved);
  if (!(fp = fdopen(fds[0], "r")))
  {
    close(fds[0]);
    error = 1;
  }
  else
  {
    while (fgets(line, sizeof(line), fp))
      if (sscanf(line, "DEBUG: writer %d line %d", &i, &j) == 2)
      {
	snprintf(expected, sizeof(expected), "DEBUG: writer %d line %d %s\n",
		 i, j, j % 50 ? "" : filler);
	if (!strcmp(line, expected))
	  whole ++;
      }
    fclose(fp);
  }
  for (i = 0; i < LOG_WRITERS; i ++)
    if (pids[i] < 0)
      error = 1;
    else
      waitpid(pids[i], NULL, 0);
  return (error ? -1 : LOG_WRITERS * LOG_LINES - whole);
}

int
main(void)
{
  static const struct
  {
    int first, last, expected;
  } tests[] =
  {
    { 0, 0, 0 },	// Success
    { 0, 5, 5 },	// Last filter (backend) canceled the job
    { 1, 5, 5 },	// Backend status wins over another failure
    { 1, 0, 1 },	// Only a filter before the backend failed
    { 0, 1, 1 }		// Backend failed
  };
  int i, result, failed = 0;

  for (i = 0; i < (int)(sizeof(tests) / sizeof(tests[0])); i ++)
  {
    result = run_chain(tests[i].first, tests[i].last);
    if (result != tests[i].expected)
    {
      fprintf(stderr,
	      "FAIL: filters exiting with %d and %d: got %d, expected %d\n",
	      tests[i].first, tests[i].last, result, tests[i].expected);
      failed = 1;
    }
  }

  if ((result = run_canceled_chain()) == 0 || result == -1)
  {
    fprintf(stderr, "FAIL: canceled chain: got %d, expected failure\n",
	    result);
    failed = 1;
  }

  for (i = 0; i < 2; i ++)
    if ((result = count_buffered_line(i)) != 1)
    {
      fprintf(stderr, "FAIL: %s: buffered line written %d times\n",
	      i ? "cfFilterPOpen()" : "cfFilterChain()", result);
      failed = 1;
    }

  if ((result = count_broken_log_lines()) != 0)
  {
    fprintf(stderr,
	    "FAIL: cfCUPSLogFunc(): %d of %d log lines not in one piece\n",
	    result, LOG_WRITERS * LOG_LINES);
    failed = 1;
  }

  if (!failed)
    puts("PASS: cfFilterChain() exit status");
  return (failed);
}
