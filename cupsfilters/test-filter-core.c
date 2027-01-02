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
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <sys/time.h>
#include <config.h>
#include <cups/raster.h>
#include <sys/stat.h>
#include <cups/file.h>
#include <stdarg.h>

/* === cupsfilters/test-filter-chain-status.c === */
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

static int
test_filter_chain_status_run(void)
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

/* === cupsfilters/test-filter-run-as-user.c === */
//
// Test for cfFilterRunAsUser(): the wrapped filter function runs as
// the requested user and group when we are root, its exit status is
// passed on, and canceling the filter chain stops it.
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//


static struct timeval	cancel_start;

static int
id_filter(int inputfd, int outputfd, int seekable,
          cf_filter_data_t *data, void *parameters)
{
  gid_t groups[64];
  int ngroups = getgroups(64, groups);

  (void)inputfd;
  (void)seekable;
  (void)data;
  (void)parameters;
  dprintf(outputfd, "%d %d %d %d\n", (int)getuid(), (int)getgid(), ngroups,
	  ngroups > 0 ? (int)groups[0] : -1);
  return (0);
}

static int
status_filter(int inputfd, int outputfd, int seekable,
              cf_filter_data_t *data, void *parameters)
{
  (void)inputfd;
  (void)outputfd;
  (void)seekable;
  (void)data;
  (void)parameters;
  return (3);
}

static int
run_as_user_sleep_filter(int inputfd, int outputfd, int seekable,
             cf_filter_data_t *data, void *parameters)
{
  (void)inputfd;
  (void)seekable;
  (void)data;
  (void)parameters;
  dprintf(outputfd, "%d\n", (int)getpid());
  sleep(30);
  return (0);
}

static int
canceled_after_delay(void *data)
{
  struct timeval now;

  (void)data;
  gettimeofday(&now, NULL);
  return ((now.tv_sec - cancel_start.tv_sec) * 1000000 +
	  (now.tv_usec - cancel_start.tv_usec) > 500000);
}

//
// Run [cfFilterRunAsUser(function)] via cfFilterChain(), put what
// the function wrote into buf and return the chain's status.
//

static int
run_as_user_chain(cf_filter_function_t function, int root, uid_t user, gid_t group,
          int cancel, char *buf, size_t bufsize)
{
  cf_filter_run_as_user_t params = { function, NULL, root, user, group };
  cf_filter_filter_in_chain_t filter = { cfFilterRunAsUser, &params,
					 "run-as-user" };
  cf_filter_data_t data = { 0 };
  cups_array_t *chain = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
  char tmpl[] = "/tmp/test-filter-run-as-user.XXXXXX";
  int inputfd, outputfd, readfd, result;
  ssize_t bytes;

  buf[0] = '\0';
  if (!chain || (inputfd = open("/dev/null", O_RDONLY)) < 0 ||
      (outputfd = mkstemp(tmpl)) < 0)
    return (-1);
  readfd = open(tmpl, O_RDONLY);
  unlink(tmpl);
  cupsArrayAdd(chain, &filter);
  if (cancel)
  {
    gettimeofday(&cancel_start, NULL);
    data.iscanceledfunc = canceled_after_delay;
  }
  result = cfFilterChain(inputfd, outputfd, 0, &data, chain);
  cupsArrayDelete(chain);
  if (readfd < 0)
    return (-1);
  if (cancel)
    usleep(200000);
  bytes = read(readfd, buf, bufsize - 1);
  buf[bytes > 0 ? bytes : 0] = '\0';
  close(readfd);
  return (result);
}

static int
check_id(const char *label, int root, uid_t user, gid_t group,
         uid_t expected_uid, gid_t expected_gid, int check_groups)
{
  char buf[256];
  int result, uid, gid, ngroups, group0;

  result = run_as_user_chain(id_filter, root, user, group, 0, buf, sizeof(buf));
  if (result != 0 ||
      sscanf(buf, "%d %d %d %d", &uid, &gid, &ngroups, &group0) != 4)
  {
    fprintf(stderr, "FAIL: %s: status %d, output \"%s\"\n", label, result,
	    buf);
    return (1);
  }
  printf("%s: uid %d gid %d groups %d (%d)\n", label, uid, gid, ngroups,
	 group0);
  if (uid != (int)expected_uid || gid != (int)expected_gid ||
      (check_groups && (ngroups != 1 || group0 != (int)expected_gid)))
  {
    fprintf(stderr, "FAIL: %s: expected uid %d gid %d\n", label,
	    (int)expected_uid, (int)expected_gid);
    return (1);
  }
  return (0);
}

static int
check_cancel(uid_t user, gid_t group)
{
  char buf[256];
  int result, i;
  pid_t pid;
  time_t start = time(NULL);

  result = run_as_user_chain(run_as_user_sleep_filter, 0, user, group, 1, buf, sizeof(buf));
  if (time(NULL) - start > 5 || result == 0 || (pid = atoi(buf)) <= 0)
  {
    fprintf(stderr, "FAIL: cancel: status %d after %d sec, output \"%s\"\n",
	    result, (int)(time(NULL) - start), buf);
    return (1);
  }
  for (i = 0; i < 50; i ++)
  {
    while (waitpid(-1, NULL, WNOHANG) > 0);
    if (kill(pid, 0) < 0 && errno == ESRCH)
    {
      printf("cancel: status %d, filter function (PID %d) is gone\n",
	     result, (int)pid);
      return (0);
    }
    usleep(100000);
  }
  fprintf(stderr, "FAIL: cancel: filter function (PID %d) still running\n",
	  (int)pid);
  kill(pid, SIGKILL);
  return (1);
}

//
// Our unflushed stdio buffers must not get written out a second time
// by the sub-process.
//

static int
check_flush(uid_t user, gid_t group)
{
  cf_filter_run_as_user_t params = { id_filter, NULL, 0, user, group };
  cf_filter_data_t data = { 0 };
  char tmpl[] = "/tmp/test-filter-run-as-user.XXXXXX", line[256];
  int fd, lines = 0;
  FILE *fp;

  if ((fd = mkstemp(tmpl)) < 0 || !(fp = fdopen(fd, "w+")))
    return (1);
  unlink(tmpl);
  fputs("buffered\n", fp);
  cfFilterRunAsUser(open("/dev/null", O_RDONLY), open("/dev/null", O_WRONLY),
		    0, &data, &params);
  rewind(fp);
  while (fgets(line, sizeof(line), fp))
    lines ++;
  fclose(fp);
  if (lines != 1)
  {
    fprintf(stderr, "FAIL: flush: buffered line written %d times\n", lines);
    return (1);
  }
  puts("flush: buffered line written once");
  return (0);
}

static int
test_filter_run_as_user_run(void)
{
  struct passwd *pw = NULL;
  char buf[256];
  int failed = 0, result;
  uid_t user;
  gid_t group;

  setbuf(stdout, NULL);

  if (getuid() == 0)
  {
    if (!(pw = getpwnam("nobody")) && !(pw = getpwnam("lp")))
    {
      puts("SKIP: No unprivileged user (nobody, lp) to switch to");
      return (77);
    }
    user = pw->pw_uid;
    group = pw->pw_gid;
    failed |= check_id("switched", 0, user, group, user, group, 1);
    failed |= check_id("root", 1, user, group, 0, getgid(), 0);

    if ((result = run_as_user_chain(id_filter, 0, 0, 0, 0, buf, sizeof(buf))) == 0 ||
	buf[0])
    {
      fprintf(stderr, "FAIL: uid 0: status %d, output \"%s\"\n", result, buf);
      failed = 1;
    }
    else
      puts("uid 0: refused");

    failed |= check_flush(user, group);
  }
  else
  {
    user = getuid() + 1;
    group = getgid() + 1;
    failed |= check_id("unprivileged", 0, user, group, getuid(), getgid(), 0);
  }

  if ((result = run_as_user_chain(status_filter, 0, user, group, 0, buf,
			  sizeof(buf))) != 3)
  {
    fprintf(stderr, "FAIL: status: got %d, expected 3\n", result);
    failed = 1;
  }
  else
    puts("status: 3 passed on");

  failed |= check_cancel(user, group);

  if (!failed)
    puts("PASS: cfFilterRunAsUser()");
  return (failed);
}

/* === cupsfilters/test-filter-close-fds.c === */
//
// Regression test: filter functions must close their input and output
// file descriptors when they are done, so that a caller which passes the
// write end of a pipe does not wait forever for the end of the data.
//
// Also checked here: cfFilterPWGToRaster() works without a log function.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//



#define WIDTH	16			// Page width in pixels
#define HEIGHT	16			// Page height in pixels

enum
{
  MODE_NORMAL    = 1 << 0,		// Separate inputfd and outputfd
  MODE_ALIASED   = 1 << 1,		// inputfd == outputfd (seekable)
  MODE_NS_ALIAS  = 1 << 2,		// inputfd == outputfd (non-seekable)
  MODE_NEG       = 1 << 3		// (fd,-1), (-1,fd), (-1,-1)
};

enum
{
  EXPECT_OK  = 0,
  EXPECT_ERR = 1,
  EXPECT_ANY = -1,
  EXPECT_SKIP = -2
};

typedef struct
{
  const char           *name;
  cf_filter_function_t func;
  void                 *parameters;
  const char           *input;		// NULL for empty O_RDWR file
  const char           *content_type;
  const char           *final_content_type;
  int                  modes;
  int                  expect;
  int                  aliased_expect;
} filter_case_t;


//
// 'quiet()' - Log function which logs nothing.
//

static void
quiet(void             *data,		// I - Unused
      cf_loglevel_t    level,		// I - Unused
      const char       *message,	// I - Unused
      ...)
{
  (void)data;
  (void)level;
  (void)message;
}


//
// 'status_matches()' - Check return status against expected outcome.
//

static int
status_matches(int ret, int expect)
{
  return (expect < 0 ? 1 : (expect ? (ret != 0) : (ret == 0)));
}


//
// 'write_bytes()' - Write raw bytes to a file.
//

static int				// O - 0 on success
write_bytes(const char          *filename,
            const unsigned char *buf,
            size_t              len)
{
  FILE	*fp;
  int	failed;

  if ((fp = fopen(filename, "wb")) == NULL)
    return (1);
  if (len > 0 && fwrite(buf, 1, len, fp) != len)
  {
    fclose(fp);
    return (1);
  }
  failed = ferror(fp);
  if (fclose(fp))
    failed = 1;
  return (failed);
}


//
// 'write_pdf()' - Write a one-page raster-only PDF, usable as PDF and as
//                 PCLm input.
//

static int				// O - 0 on success
write_pdf_padded(const char *filename,
                 size_t      pad_blocks)
{
  FILE		*fp;
  long		offsets[6], xref;
  int		i, failed;
  size_t	k;
  char		pad[4096];
  static const unsigned char pixels[] = { 0, 255, 0 };
  static const char content[] = "q 72 0 0 72 0 0 cm /Image1 Do Q\n";

  if ((fp = fopen(filename, "wb")) == NULL)
    return (1);

  fputs("%PDF-1.4\n", fp);
  if (pad_blocks)
  {
    memset(pad, '%', sizeof(pad));
    pad[sizeof(pad) - 1] = '\n';
    for (k = 0; k < pad_blocks; k ++)
      fwrite(pad, 1, sizeof(pad), fp);
  }
  offsets[1] = ftell(fp);
  fputs("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n", fp);
  offsets[2] = ftell(fp);
  fputs("2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n", fp);
  offsets[3] = ftell(fp);
  fputs("3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 72 72] "
        "/Resources << /XObject << /Image1 4 0 R >> >> /Contents 5 0 R >>\n"
        "endobj\n", fp);
  offsets[4] = ftell(fp);
  fputs("4 0 obj\n<< /Type /XObject /Subtype /Image /Width 1 /Height 1 "
        "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Length 3 >>\nstream\n",
        fp);
  fwrite(pixels, 1, sizeof(pixels), fp);
  fputs("\nendstream\nendobj\n", fp);
  offsets[5] = ftell(fp);
  fprintf(fp, "5 0 obj\n<< /Length %zu >>\nstream\n%sendstream\nendobj\n",
          strlen(content), content);
  xref = ftell(fp);
  fputs("xref\n0 6\n0000000000 65535 f \n", fp);
  for (i = 1; i < 6; i ++)
    fprintf(fp, "%010ld 00000 n \n", offsets[i]);
  fprintf(fp, "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
          xref);

  failed = ferror(fp);
  if (fclose(fp))
    failed = 1;
  return (failed);
}

static int				// O - 0 on success
write_pdf(const char *filename)
{
  return (write_pdf_padded(filename, 0));
}


//
// 'write_pwg()' - Write a one-page PWG Raster file.
//

static int				// O - 0 on success
write_pwg(const char *filename)
{
  int			fd;
  cups_raster_t		*ras;
  cups_page_header_t	header;
  unsigned char		line[WIDTH];
  unsigned		y;

  if ((fd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
    return (1);
  if ((ras = cupsRasterOpen(fd, CUPS_RASTER_WRITE_PWG)) == NULL)
  {
    close(fd);
    return (1);
  }

  memset(&header, 0, sizeof(header));
  header.HWResolution[0]  = 72;
  header.HWResolution[1]  = 72;
  header.PageSize[0]      = WIDTH;
  header.PageSize[1]      = HEIGHT;
  header.cupsWidth        = WIDTH;
  header.cupsHeight       = HEIGHT;
  header.cupsBitsPerColor = 8;
  header.cupsBitsPerPixel = 8;
  header.cupsBytesPerLine = WIDTH;
  header.cupsColorOrder   = CUPS_ORDER_CHUNKED;
  header.cupsColorSpace   = CUPS_CSPACE_SW;
  header.cupsNumColors    = 1;
  header.cupsInteger[0]   = 1;
  memset(line, 128, sizeof(line));

  cupsRasterWriteHeader(ras, &header);
  for (y = 0; y < HEIGHT; y ++)
    cupsRasterWritePixels(ras, line, sizeof(line));

  cupsRasterClose(ras);
  close(fd);
  return (0);
}


#ifdef HAVE_LIBTIFF
//
// 'write_bad_tiff()' / 'write_minimal_tiff()' - Minimal TIFF fixtures.
//

static int
write_bad_tiff(const char *filename)
{
  static const unsigned char data[] = {
    'I', 'I', 42, 0, 8, 0, 0, 0,	// Header -> IFD at offset 8
    0, 0,				// 0 directory entries
    0, 0, 0, 0				// Next IFD = 0
  };
  return (write_bytes(filename, data, sizeof(data)));
}

static int
write_minimal_tiff(const char *filename)
{
  // Little-endian 2x2 8-bit MinIsBlack uncompressed TIFF (126 bytes).
  static const unsigned char data[] = {
    'I', 'I', 42, 0, 8, 0, 0, 0,	// Header -> IFD at offset 8
    9, 0,				// 9 IFD entries
    0x00, 0x01, 4, 0, 1, 0, 0, 0, 2, 0, 0, 0,	// ImageWidth = 2
    0x01, 0x01, 4, 0, 1, 0, 0, 0, 2, 0, 0, 0,	// ImageLength = 2
    0x02, 0x01, 3, 0, 1, 0, 0, 0, 8, 0, 0, 0,	// BitsPerSample = 8
    0x03, 0x01, 3, 0, 1, 0, 0, 0, 1, 0, 0, 0,	// Compression = none
    0x06, 0x01, 3, 0, 1, 0, 0, 0, 1, 0, 0, 0,	// Photometric = MinIsBlack
    0x11, 0x01, 4, 0, 1, 0, 0, 0, 122, 0, 0, 0,	// StripOffsets = 122
    0x15, 0x01, 3, 0, 1, 0, 0, 0, 1, 0, 0, 0,	// SamplesPerPixel = 1
    0x16, 0x01, 4, 0, 1, 0, 0, 0, 2, 0, 0, 0,	// RowsPerStrip = 2
    0x17, 0x01, 4, 0, 1, 0, 0, 0, 4, 0, 0, 0,	// StripByteCounts = 4
    0, 0, 0, 0,				// Next IFD = 0
    0, 85, 170, 255			// 2x2 pixel data
  };
  return (write_bytes(filename, data, sizeof(data)));
}
#endif // HAVE_LIBTIFF


//
// 'init_data()' - Initialize a cf_filter_data_t structure.
//

static void
init_data(cf_filter_data_t *data,
          const char       *content_type,
          const char       *final_content_type)
{
  memset(data, 0, sizeof(*data));
  data->printer            = "test";
  data->job_id             = 1;
  data->job_user           = "user";
  data->job_title          = "title";
  data->copies             = 1;
  data->content_type       = (char *)content_type;
  data->final_content_type = (char *)final_content_type;
  data->logfunc            = quiet;
}


//
// 'copy_file_to_rw_fd()' - Create an O_RDWR temporary file containing input.
//

static int				// O - Open O_RDWR fd, or -1 on error
copy_file_to_rw_fd(const char *input,
                   char       *rwpath,
                   size_t      rwsize)
{
  int		fd, infd;
  char		buf[4096];
  ssize_t	n;

  snprintf(rwpath, rwsize, "/tmp/close-fds-rw-XXXXXX");
  if ((fd = mkstemp(rwpath)) < 0)
    return (-1);

  if (input)
  {
    if ((infd = open(input, O_RDONLY)) < 0)
    {
      close(fd);
      unlink(rwpath);
      return (-1);
    }
    while ((n = read(infd, buf, sizeof(buf))) > 0)
    {
      if (write(fd, buf, (size_t)n) != n)
      {
        close(infd);
        close(fd);
        unlink(rwpath);
        return (-1);
      }
    }
    close(infd);
    lseek(fd, 0, SEEK_SET);
  }
  return (fd);
}


//
// 'write_temp_script()' - Write an executable shell script to a temp file.
//

static int				// O - 0 on success
write_temp_script(char       *path,
                  size_t      size,
                  const char *prefix,
                  const char *body)
{
  int		fd;
  size_t	len = strlen(body);

  snprintf(path, size, "/tmp/%s-XXXXXX", prefix);
  if ((fd = mkstemp(path)) < 0)
    return (1);
  if (write(fd, body, len) != (ssize_t)len || fchmod(fd, 0755) < 0)
  {
    close(fd);
    unlink(path);
    return (1);
  }
  close(fd);
  return (0);
}


//
// 'run_in_child()' - Execute fn(ctx) in a forked child and check exit status 0.
//

static int				// O - 1 if passed, 0 if failed
run_in_child(const char *label, int (*fn)(void *), void *ctx)
{
  pid_t	pid;
  int	status = 0;

  fflush(NULL);
  pid = fork();
  if (pid < 0)
  {
    printf("FAIL: %s: fork failed\n", label);
    return (0);
  }
  if (pid == 0)
    _exit(fn(ctx));

  while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
    ;
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
  {
    printf("FAIL: %s: child status=%d\n", label, status);
    return (0);
  }
  printf("PASS: %s\n", label);
  return (1);
}


//
// 'run_filter_normal()' - Run with separate inputfd and outputfd.
//

static int
run_filter_normal(const filter_case_t *tc, const char *output)
{
  cf_filter_data_t	data;
  int			infd, outfd, ret, inopen, outopen;

  init_data(&data, tc->content_type, tc->final_content_type);
  infd  = open(tc->input, O_RDONLY);
  outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (infd < 0 || outfd < 0)
  {
    if (infd >= 0) close(infd);
    if (outfd >= 0) close(outfd);
    printf("FAIL: %s: unable to open files\n", tc->name);
    return (0);
  }

  ret     = tc->func(infd, outfd, 1, &data, tc->parameters);
  inopen  = fcntl(infd, F_GETFD) != -1;
  outopen = fcntl(outfd, F_GETFD) != -1;
  if (inopen) close(infd);
  if (outopen) close(outfd);

  if (!status_matches(ret, tc->expect) || inopen || outopen)
  {
    printf("FAIL: %s: status=%d (expect=%d), inputfd %s, outputfd %s\n",
           tc->name, ret, tc->expect,
           inopen ? "open" : "closed", outopen ? "open" : "closed");
    return (0);
  }
  printf("PASS: %s\n", tc->name);
  return (1);
}


//
// 'run_filter_aliased()' - Run with inputfd == outputfd on an O_RDWR temp file.
//

static int
run_filter_aliased(const filter_case_t *tc, int seekable)
{
  cf_filter_data_t	data;
  char			rwpath[64];
  int			fd, ret, still_open, expect;
  const char		*suffix = seekable ? "aliased" : "non-seekable aliased";

  expect = tc->aliased_expect != EXPECT_SKIP ? tc->aliased_expect : tc->expect;
  init_data(&data, tc->content_type, tc->final_content_type);
  if ((fd = copy_file_to_rw_fd(tc->input, rwpath, sizeof(rwpath))) < 0)
  {
    printf("FAIL: %s (%s): unable to create O_RDWR temp file\n",
           tc->name, suffix);
    return (0);
  }

  ret        = tc->func(fd, fd, seekable, &data, tc->parameters);
  still_open = fcntl(fd, F_GETFD) != -1;
  if (still_open) close(fd);
  unlink(rwpath);

  if (!status_matches(ret, expect) || still_open)
  {
    printf("FAIL: %s (%s): status=%d (expect=%d), fd %s\n",
           tc->name, suffix, ret, expect, still_open ? "open" : "closed");
    return (0);
  }
  printf("PASS: %s (%s)\n", tc->name, suffix);
  return (1);
}


//
// 'run_filter_neg_fds()' - Verify negative fd arguments don't leak the valid fd.
//

static int
run_filter_neg_fds(const filter_case_t *tc, const char *output)
{
  cf_filter_data_t	data;
  int			fd, i, ok = 1;
  const int		negs[] = { -1, -2 };

  init_data(&data, tc->content_type, tc->final_content_type);

  for (i = 0; i < (int)(sizeof(negs) / sizeof(negs[0])); i ++)
  {
    fd = open(tc->input, O_RDONLY);
    if (fd < 0)
    {
      printf("FAIL: %s (neg outfd %d): unable to open input\n", tc->name,
             negs[i]);
      return (0);
    }
    (void)tc->func(fd, negs[i], 1, &data, tc->parameters);
    if (fcntl(fd, F_GETFD) != -1)
    {
      close(fd);
      printf("FAIL: %s (neg outfd %d): inputfd left open\n", tc->name,
             negs[i]);
      ok = 0;
    }

    fd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
    {
      printf("FAIL: %s (neg infd %d): unable to open output\n", tc->name,
             negs[i]);
      return (0);
    }
    (void)tc->func(negs[i], fd, 1, &data, tc->parameters);
    if (fcntl(fd, F_GETFD) != -1)
    {
      close(fd);
      printf("FAIL: %s (neg infd %d): outputfd left open\n", tc->name,
             negs[i]);
      ok = 0;
    }
  }

  (void)tc->func(-1, -1, 1, &data, tc->parameters);
  (void)tc->func(-2, -2, 1, &data, tc->parameters);
  if (ok)
    printf("PASS: %s (negative fds)\n", tc->name);
  return (ok);
}


//
// 'run_case()' - Execute all requested modes for a filter_case_t entry.
//

static int
run_case(const filter_case_t *tc, const char *output)
{
  int ok = 1;

  if (tc->modes & MODE_NORMAL)
    ok &= run_filter_normal(tc, output);
  if (tc->modes & MODE_ALIASED)
    ok &= run_filter_aliased(tc, 1);
  if (tc->modes & MODE_NS_ALIAS)
    ok &= run_filter_aliased(tc, 0);
  if (tc->modes & MODE_NEG)
    ok &= run_filter_neg_fds(tc, output);
  return (ok);
}


//
// 'dummy_passthrough()' - Minimal filter for Chain/POpen/RunAsUser tests.
//

static int
dummy_passthrough(int              inputfd,
                  int              outputfd,
                  int              inputseekable,
                  cf_filter_data_t *data,
                  void             *parameters)
{
  char		buf[256];
  ssize_t	n;

  (void)inputseekable;
  (void)data;
  (void)parameters;

  if (inputfd >= 0 && outputfd >= 0 && inputfd != outputfd)
  {
    while ((n = read(inputfd, buf, sizeof(buf))) > 0)
      if (write(outputfd, buf, (size_t)n) != n)
        break;
  }

  if (inputfd >= 0)
    close(inputfd);
  if (outputfd >= 0 && outputfd != inputfd)
    close(outputfd);
  return (0);
}


//
// 'test_filter_popen()' - Verify cfFilterPOpen keeps parent fd open and
//                         rejects fd 0 when both fds are >= 0.
//

static int
test_filter_popen(const char *input)
{
  cf_filter_data_t	data;
  int			infd, pipefd, pid = -1, ok = 1;
  char			buf[64];

  init_data(&data, "text/plain", "text/plain");

  if (cfFilterPOpen(dummy_passthrough, 0, 1, 1, &data, NULL, &pid) != -1)
  {
    printf("FAIL: cfFilterPOpen accepted inputfd=0 and outputfd=1\n");
    ok = 0;
  }
  if (cfFilterPOpen(dummy_passthrough, -1, -1, 1, &data, NULL, &pid) != -1)
  {
    printf("FAIL: cfFilterPOpen accepted both fds < 0\n");
    ok = 0;
  }

  if ((infd = open(input, O_RDONLY)) < 0)
  {
    printf("FAIL: cfFilterPOpen: unable to open input\n");
    return (0);
  }
  pipefd = cfFilterPOpen(dummy_passthrough, infd, -1, 1, &data, NULL, &pid);
  if (pipefd < 0)
  {
    close(infd);
    printf("FAIL: cfFilterPOpen failed\n");
    return (0);
  }
  if (fcntl(infd, F_GETFD) == -1)
  {
    printf("FAIL: cfFilterPOpen closed parent inputfd\n");
    ok = 0;
  }
  while (read(pipefd, buf, sizeof(buf)) > 0)
    ;
  if (cfFilterPClose(pipefd, pid, &data) != 0)
  {
    printf("FAIL: cfFilterPClose failed\n");
    ok = 0;
  }
  if (fcntl(infd, F_GETFD) == -1)
  {
    printf("FAIL: cfFilterPOpen/PClose closed parent inputfd\n");
    ok = 0;
  }
  else
    close(infd);

  // Negative fd to cfFilterPClose must not trigger EBADF.
  cfFilterPClose(-1, -1, &data);
  if (ok)
    printf("PASS: cfFilterPOpen / cfFilterPClose\n");
  return (ok);
}


//
// 'test_filter_chain()' - Verify cfFilterChain closes fds safely across
//                         0..3-filter aliased chains and negative fds.
//

static int
test_filter_chain(void)
{
  cf_filter_data_t		data;
  cf_filter_filter_in_chain_t	filters[3] = {
    { dummy_passthrough, NULL, "dummy1" },
    { dummy_passthrough, NULL, "dummy2" },
    { dummy_passthrough, NULL, "dummy3" }
  };
  cups_array_t			*chain;
  char				rwpath[64];
  int				n, fd, ret, ok = 1;

  init_data(&data, "text/plain", "text/plain");
  if ((chain = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL)) == NULL)
    return (0);

  for (n = 0; n <= 3; n ++)
  {
    if (n > 0)
      cupsArrayAdd(chain, &filters[n - 1]);
    fd  = copy_file_to_rw_fd(NULL, rwpath, sizeof(rwpath));
    ret = cfFilterChain(fd, fd, 1, &data, chain);
    if (ret != 0 || fcntl(fd, F_GETFD) != -1)
    {
      printf("FAIL: cfFilterChain (%d-filter aliased): ret=%d\n", n, ret);
      if (fcntl(fd, F_GETFD) != -1)
        close(fd);
      ok = 0;
    }
    unlink(rwpath);
  }

  cfFilterChain(-1, -1, 1, &data, chain);
  cupsArrayDelete(chain);
  if (ok)
    printf("PASS: cfFilterChain (aliased & negative fds)\n");
  return (ok);
}


//
// Child helpers for cfFilterExternal and cfFilterTextToPDF fd 0/1 tests.
//

typedef struct
{
  const char *input;
  const char *output;
} io_paths_t;

static int
child_external_outfd0_impl(void *ctx, int close_stdout)
{
  io_paths_t		*p = (io_paths_t *)ctx;
  cf_filter_data_t	data;
  cf_filter_external_t	params;
  char			script[64], buf[64];
  int			infd, outfd, ret;
  ssize_t		n;
  FILE			*fp;

  if (write_temp_script(script, sizeof(script), "close-fds-cat",
                        "#!/bin/sh\nexec /bin/cat\n"))
    return (2);

  init_data(&data, "text/plain", "text/plain");
  memset(&params, 0, sizeof(params));
  params.filter = script;

  infd  = open(p->input, O_RDONLY);
  outfd = open(p->output, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (infd < 0 || outfd < 0 || dup2(outfd, 0) < 0)
  {
    if (infd >= 0) close(infd);
    if (outfd >= 0) close(outfd);
    unlink(script);
    return (2);
  }
  close(outfd);
  if (infd == 0 || (close_stdout && infd == 1))
  {
    unlink(script);
    return (3);
  }
  if (close_stdout)
    close(1);

  ret = cfFilterExternal(infd, 0, 1, &data, &params);
  unlink(script);
  if (ret != 0 || fcntl(infd, F_GETFD) != -1 || fcntl(0, F_GETFD) != -1)
    return (4);

  if ((fp = fopen(p->output, "rb")) == NULL)
    return (5);
  memset(buf, 0, sizeof(buf));
  n = (ssize_t)fread(buf, 1, sizeof(buf) - 1, fp);
  fclose(fp);
  return (n > 0 && strstr(buf, "Hello close-fds") ? 0 : 6);
}

static int
child_external_outfd0(void *ctx)
{
  return (child_external_outfd0_impl(ctx, 0));
}

static int
child_external_outfd0_no1(void *ctx)
{
  return (child_external_outfd0_impl(ctx, 1));
}

static int
child_external_both_fd(void *ctx, int fd)
{
  io_paths_t		*p = (io_paths_t *)ctx;
  cf_filter_data_t	data;
  cf_filter_external_t	params;
  char			script[64], rwpath[64], buf[128];
  int			rwfd, ret, rfd;
  ssize_t		n;

  if (write_temp_script(script, sizeof(script), "close-fds-both",
                        "#!/bin/sh\ncat >/dev/null\necho BOTH_OK\n"))
    return (2);

  rwfd = copy_file_to_rw_fd(p->input, rwpath, sizeof(rwpath));
  if (rwfd < 0 || dup2(rwfd, fd) < 0)
  {
    if (rwfd >= 0) { close(rwfd); unlink(rwpath); }
    unlink(script);
    return (3);
  }
  close(rwfd);

  init_data(&data, "text/plain", "text/plain");
  memset(&params, 0, sizeof(params));
  params.filter = script;

  ret = cfFilterExternal(fd, fd, 1, &data, &params);
  if (ret != 0 || fcntl(fd, F_GETFD) != -1)
  {
    unlink(rwpath);
    unlink(script);
    return (4);
  }

  memset(buf, 0, sizeof(buf));
  rfd = open(rwpath, O_RDONLY);
  n   = rfd >= 0 ? read(rfd, buf, sizeof(buf) - 1) : -1;
  if (rfd >= 0)
    close(rfd);
  unlink(rwpath);
  unlink(script);
  return (n > 0 && strstr(buf, "BOTH_OK") ? 0 : 5);
}

static int
child_external_both0(void *ctx)
{
  return (child_external_both_fd(ctx, 0));
}

static int
child_external_both1(void *ctx)
{
  return (child_external_both_fd(ctx, 1));
}

#if !defined(__APPLE__) && !defined(_WIN32)
static int
child_external_sysv_tmpfail(void *ctx)
{
  io_paths_t		*p = (io_paths_t *)ctx;
  cf_filter_data_t	data;
  cf_filter_external_t	params;
  int			infd, outfd, ret;

  if (setenv("TMPDIR", "/nonexistent_dir_close_fds", 1) != 0)
    return (2);
  infd  = open(p->input, O_RDONLY);
  outfd = open(p->output, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (infd < 0 || outfd < 0)
  {
    if (infd >= 0) close(infd);
    if (outfd >= 0) close(outfd);
    return (2);
  }

  init_data(&data, "text/plain", "text/plain");
  memset(&params, 0, sizeof(params));
  params.filter    = "/bin/true";
  params.exec_mode = -1;

  ret = cfFilterExternal(infd, outfd, 1, &data, &params);
  return (ret == 1 && fcntl(infd, F_GETFD) == -1 &&
          fcntl(outfd, F_GETFD) == -1 ? 0 : 3);
}
#endif // !__APPLE__ && !_WIN32

static int
child_external_sysv_fd0(void *ctx)
{
  io_paths_t		*p = (io_paths_t *)ctx;
  cf_filter_data_t	data;
  cf_filter_external_t	params;
  char			script[64], rwpath[64], buf[128];
  int			rwfd, ret, rfd;
  ssize_t		n;

  if (write_temp_script(script, sizeof(script), "close-fds-sysv",
                        "#!/bin/sh\necho SYSV_OK\n"))
    return (2);

  rwfd = copy_file_to_rw_fd(p->input, rwpath, sizeof(rwpath));
  if (rwfd < 0 || dup2(rwfd, 0) < 0)
  {
    if (rwfd >= 0) { close(rwfd); unlink(rwpath); }
    unlink(script);
    return (4);
  }
  close(rwfd);

  init_data(&data, "text/plain", "text/plain");
  memset(&params, 0, sizeof(params));
  params.filter    = script;
  params.exec_mode = -1;

  ret = cfFilterExternal(0, 0, 1, &data, &params);
  if (ret != 0 || fcntl(0, F_GETFD) != -1)
  {
    unlink(rwpath);
    unlink(script);
    return (5);
  }

  memset(buf, 0, sizeof(buf));
  rfd = open(rwpath, O_RDONLY);
  n   = rfd >= 0 ? read(rfd, buf, sizeof(buf) - 1) : -1;
  if (rfd >= 0)
    close(rfd);
  unlink(rwpath);
  unlink(script);
  return (n > 0 && strstr(buf, "SYSV_OK") ? 0 : 6);
}

#ifdef HAVE_FONTCONFIG
static int
child_texttopdf_in1(void *ctx)
{
  io_paths_t		*p = (io_paths_t *)ctx;
  cf_filter_data_t	data;
  int			infd, outfd, ret, inopen, outopen;
  char			hdr[5];
  FILE			*fp;

  init_data(&data, "text/plain", "application/pdf");
  infd  = open(p->input, O_RDONLY);
  outfd = open(p->output, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (infd < 0 || outfd < 0 || dup2(infd, 1) < 0)
    return (2);
  close(infd);
  if (outfd == 1)
    return (4);

  ret     = cfFilterTextToPDF(1, outfd, 1, &data, NULL);
  inopen  = fcntl(1, F_GETFD) != -1;
  outopen = fcntl(outfd, F_GETFD) != -1;
  if (ret != 0 || inopen || outopen)
    return (5);

  if ((fp = fopen(p->output, "rb")) == NULL)
    return (6);
  memset(hdr, 0, sizeof(hdr));
  if (fread(hdr, 1, 5, fp) != 5 || memcmp(hdr, "%PDF-", 5) != 0)
  {
    fclose(fp);
    return (7);
  }
  fclose(fp);
  return (0);
}

static int
child_texttopdf_both1(void *ctx)
{
  io_paths_t		*p = (io_paths_t *)ctx;
  cf_filter_data_t	data;
  char			rwpath[64];
  int			rwfd, ret, open1;

  init_data(&data, "text/plain", "application/pdf");
  rwfd = copy_file_to_rw_fd(p->input, rwpath, sizeof(rwpath));
  if (rwfd < 0 || dup2(rwfd, 1) < 0)
  {
    if (rwfd >= 0) { close(rwfd); unlink(rwpath); }
    return (2);
  }
  close(rwfd);

  ret   = cfFilterTextToPDF(1, 1, 1, &data, NULL);
  open1 = fcntl(1, F_GETFD) != -1;
  unlink(rwpath);
  return (ret == 0 && !open1 ? 0 : 3);
}
#endif // HAVE_FONTCONFIG


//
// 'child_pwgtoraster_no_log()' - The log function is optional.
//

static int
child_pwgtoraster_no_log(void *ctx)
{
  io_paths_t		*p = (io_paths_t *)ctx;
  cf_filter_data_t	data;
  cf_filter_out_format_t format = CF_FILTER_OUT_FORMAT_PWG_RASTER;
  int			infd, outfd, ret;

  init_data(&data, "image/pwg-raster", "image/pwg-raster");
  data.logfunc = NULL;
  // Output at the resolution of the input, so that the page gets converted
  data.num_options = cupsAddOption("Resolution", "72dpi", 0, &data.options);
  infd  = open(p->input, O_RDONLY);
  outfd = open(p->output, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (infd < 0 || outfd < 0)
    return (2);

  ret = cfFilterPWGToRaster(infd, outfd, 1, &data, &format);
  cupsFreeOptions(data.num_options, data.options);
  return (ret ? 3 : 0);
}


#ifdef HAVE_GHOSTSCRIPT
static int saw_gs_feed_error;

static void
gs_log_cb(void *logdata, cf_loglevel_t level, const char *message, ...)
{
  (void)logdata;
  (void)level;
  if (message && strstr(message, "Can't feed job data into Ghostscript"))
    saw_gs_feed_error = 1;
}

static int
child_gs_write_error_reap(void *ctx)
{
  io_paths_t		*p = (io_paths_t *)ctx;
  cf_filter_data_t	data;
  cf_filter_out_format_t fmt = CF_FILTER_OUT_FORMAT_PDF;
  char			dir[] = "/tmp/close-fds-gs-XXXXXX",
			inpath[] = "/tmp/close-fds-gspdf-XXXXXX",
			gspath[128],
			*newpath = NULL;
  const char		*oldpath;
  int			fd, infd, outfd, ret, st, ok = 0;
  size_t		len;
  static const char	stub[] = "#!/bin/sh\nexit 0\n";

  if (strchr(CUPS_GHOSTSCRIPT, '/'))
    return (0);

  if (!mkdtemp(dir))
    return (2);
  if (snprintf(gspath, sizeof(gspath), "%s/%s", dir, CUPS_GHOSTSCRIPT) >=
      (int)sizeof(gspath))
  {
    rmdir(dir);
    return (2);
  }
  if ((fd = open(gspath, O_WRONLY | O_CREAT | O_EXCL, 0755)) < 0)
  {
    rmdir(dir);
    return (2);
  }
  if (write(fd, stub, sizeof(stub) - 1) != (ssize_t)(sizeof(stub) - 1))
  {
    close(fd);
    unlink(gspath);
    rmdir(dir);
    return (2);
  }
  close(fd);

  // Valid PDF padded past the 64 KB pipe buffer so feeding the stub hits EPIPE.
  if ((fd = mkstemp(inpath)) < 0)
  {
    unlink(gspath);
    rmdir(dir);
    return (2);
  }
  close(fd);
  if (write_pdf_padded(inpath, 64))
    goto cleanup;

  oldpath = getenv("PATH");
  len = strlen(dir) + (oldpath && oldpath[0] ? strlen(oldpath) + 2 : 1);
  if ((newpath = malloc(len)) == NULL)
    goto cleanup;
  if (oldpath && oldpath[0])
    snprintf(newpath, len, "%s:%s", dir, oldpath);
  else
    snprintf(newpath, len, "%s", dir);
  if (setenv("PATH", newpath, 1) != 0)
    goto cleanup;

  infd = open(inpath, O_RDONLY);
  outfd = open(p->output, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (infd < 0 || outfd < 0)
  {
    if (infd >= 0) close(infd);
    if (outfd >= 0) close(outfd);
    goto cleanup;
  }

  saw_gs_feed_error = 0;
  init_data(&data, "application/pdf", "application/pdf");
  data.logfunc = gs_log_cb;
  ret = cfFilterGhostscript(infd, outfd, 1, &data, &fmt);
  if (ret != 0 && saw_gs_feed_error &&
      fcntl(infd, F_GETFD) == -1 && fcntl(outfd, F_GETFD) == -1 &&
      waitpid(-1, &st, WNOHANG) == -1 && errno == ECHILD)
    ok = 1;

 cleanup:
  free(newpath);
  unlink(inpath);
  unlink(gspath);
  rmdir(dir);
  return (ok ? 0 : 3);
}
#endif // HAVE_GHOSTSCRIPT


//
// 'have_banner_data()' / 'have_charset_data()' - Check optional runtime data.
//

static int
have_banner_data(void)
{
  const char	*env = getenv("CUPS_DATADIR"),
		*dir;
  char		dirbuf[1024], file[1024];
  struct stat	st;
  int		n;

  if (env && env[0])
  {
    n = snprintf(dirbuf, sizeof(dirbuf), "%s/data", env);
    if (n < 0 || (size_t)n >= sizeof(dirbuf))
      return (0);
    dir = dirbuf;
  }
  else
  {
#ifdef BANNERTOPDF_DATADIR
    dir = BANNERTOPDF_DATADIR;
#else
    dir = "/usr/share/cups/data";
#endif
  }
  n = snprintf(file, sizeof(file), "%s/default.pdf", dir);
  if (n < 0 || (size_t)n >= sizeof(file))
    return (0);
  return (stat(file, &st) == 0 && S_ISREG(st.st_mode) &&
          access(file, R_OK) == 0);
}

#ifdef HAVE_FONTCONFIG
static int
have_charset_data(void)
{
  return (access(CUPS_DATADIR "/charsets/pdf.utf-8", R_OK) == 0);
}
#endif // HAVE_FONTCONFIG


//
// 'main()' - Run the filter functions which have to close their file
//            descriptors.
//

static int
test_filter_close_fds_run(void)
{
  char			pdf[] = "/tmp/close-fds-XXXXXX.pdf",
			pwg[] = "/tmp/close-fds-XXXXXX.pwg",
			txt[] = "/tmp/close-fds-XXXXXX.txt",
			bad[] = "/tmp/close-fds-XXXXXX.bad",
			out[] = "/tmp/close-fds-XXXXXX.out";
#ifdef HAVE_LIBTIFF
  char			badtiff[] = "/tmp/close-fds-XXXXXX.tif",
			goodtiff[] = "/tmp/close-fds-XXXXXX.tif";
#endif
  char			*temps[] = {
    pdf, pwg, txt, bad, out
#ifdef HAVE_LIBTIFF
    , badtiff, goodtiff
#endif
  };
  size_t		i;
  int			fd, passed = 1,
			banner_ok = have_banner_data();
#ifdef HAVE_FONTCONFIG
  int			charset_ok = have_charset_data();
#endif
  cf_filter_out_format_t pdf_format = CF_FILTER_OUT_FORMAT_PDF,
			pwg_format = CF_FILTER_OUT_FORMAT_PWG_RASTER,
			pclm_format = CF_FILTER_OUT_FORMAT_PCLM;
  cf_filter_external_t	ext_empty = { .filter = "" };
  cf_filter_external_t	ext_true  = { .filter = "/bin/true" };
  cf_filter_run_as_user_t rau     = { .function = dummy_passthrough, .root = 1 };
  io_paths_t		io        = { txt, out };
  io_paths_t		pwg_io    = { pwg, out };
  static const unsigned char sample_text[] = "Hello close-fds\n";
  static const unsigned char bad_data[]    = "NOT-A-VALID-FILE\n";

  const filter_case_t cases[] = {
    // Original #471 regression cases + aliased/negative/error paths
    { "cfFilterPDFToPDF", cfFilterPDFToPDF, NULL, pdf,
      "application/pdf", "application/pdf",
      MODE_NORMAL | MODE_ALIASED | MODE_NEG, EXPECT_OK, EXPECT_ANY },
    { "cfFilterPWGToPDF", cfFilterPWGToPDF, &pdf_format, pwg,
      "image/pwg-raster", "application/pdf",
      MODE_NORMAL | MODE_ALIASED | MODE_NEG, EXPECT_OK, EXPECT_ANY },
    { "cfFilterPWGToPDF (PCLm no printer_attrs)", cfFilterPWGToPDF,
      &pclm_format, pwg, "image/pwg-raster", "application/PCLm",
      MODE_NORMAL, EXPECT_ERR, EXPECT_SKIP },
    { "cfFilterPCLmToRaster", cfFilterPCLmToRaster, &pwg_format, pdf,
      "application/PCLm", "image/pwg-raster",
      MODE_NORMAL | MODE_ALIASED | MODE_NEG, EXPECT_OK, EXPECT_ANY },
    { "cfFilterPCLmToRaster (bad input)", cfFilterPCLmToRaster, &pwg_format,
      bad, "application/PCLm", "image/pwg-raster",
      MODE_NORMAL, EXPECT_ERR, EXPECT_SKIP },

    // cfFilterUniversal error paths
    { "cfFilterUniversal (NULL input)", cfFilterUniversal, NULL, txt,
      NULL, "application/pdf", MODE_NORMAL, EXPECT_ERR, EXPECT_SKIP },
    { "cfFilterUniversal (NULL output)", cfFilterUniversal, NULL, txt,
      "application/pdf", NULL, MODE_NORMAL, EXPECT_ERR, EXPECT_SKIP },
    { "cfFilterUniversal (unknown input)", cfFilterUniversal, NULL, txt,
      "application/vnd.unknown", "application/pdf",
      MODE_NORMAL | MODE_NEG, EXPECT_ERR, EXPECT_SKIP },
    { "cfFilterUniversal (unknown output)", cfFilterUniversal, NULL, pdf,
      "application/pdf", "application/vnd.unknown",
      MODE_NORMAL, EXPECT_ERR, EXPECT_SKIP },

    // cfFilterBannerToPDF
    { "cfFilterBannerToPDF", cfFilterBannerToPDF, NULL, bad,
      "application/vnd.cups-pdf-banner", "application/pdf",
      MODE_NORMAL | MODE_ALIASED | MODE_NEG,
      banner_ok ? EXPECT_OK : EXPECT_ANY,
      banner_ok ? EXPECT_OK : EXPECT_ANY },

    // cfFilterPDFToRaster
    { "cfFilterPDFToRaster (bad input)", cfFilterPDFToRaster, &pwg_format,
      bad, "application/pdf", "image/pwg-raster",
      MODE_NORMAL, EXPECT_ANY, EXPECT_SKIP },
    { "cfFilterPDFToRaster", cfFilterPDFToRaster, &pwg_format, pdf,
      "application/pdf", "image/pwg-raster",
      MODE_ALIASED | MODE_NEG, EXPECT_ANY, EXPECT_ANY },

    // cfFilterPWGToRaster
    { "cfFilterPWGToRaster", cfFilterPWGToRaster, &pwg_format, pwg,
      "image/pwg-raster", "image/pwg-raster",
      MODE_NORMAL | MODE_ALIASED | MODE_NEG, EXPECT_OK, EXPECT_ANY },

    // cfFilterRasterToPWG
    { "cfFilterRasterToPWG (invalid format)", cfFilterRasterToPWG, NULL, pwg,
      "application/vnd.cups-raster", "application/x-invalid",
      MODE_NORMAL | MODE_ALIASED, EXPECT_ERR, EXPECT_ERR },
    { "cfFilterRasterToPWG", cfFilterRasterToPWG, NULL, pwg,
      "application/vnd.cups-raster", "image/pwg-raster",
      MODE_NEG, EXPECT_ANY, EXPECT_SKIP },

#ifdef CUPS_MUTOOL
    { "cfFilterMuPDFToPWG", cfFilterMuPDFToPWG, NULL, pdf,
      "application/pdf", "image/pwg-raster",
      MODE_NORMAL, EXPECT_OK, EXPECT_SKIP },
    { "cfFilterMuPDFToPWG (bad input)", cfFilterMuPDFToPWG, NULL, bad,
      "application/pdf", "image/pwg-raster",
      MODE_NORMAL | MODE_NEG, EXPECT_ERR, EXPECT_SKIP },
#endif

    // cfFilterImageToPDF & cfFilterImageToRaster (including image-tiff.c)
    { "cfFilterImageToPDF (bad image)", cfFilterImageToPDF, NULL, bad,
      "image/png", "application/pdf",
      MODE_NORMAL | MODE_ALIASED | MODE_NS_ALIAS | MODE_NEG,
      EXPECT_ERR, EXPECT_ERR },
    { "cfFilterImageToRaster (bad image)", cfFilterImageToRaster, NULL, bad,
      "image/png", "application/vnd.cups-raster",
      MODE_NORMAL | MODE_ALIASED | MODE_NS_ALIAS | MODE_NEG,
      EXPECT_ERR, EXPECT_ERR },
#ifdef HAVE_LIBTIFF
    { "cfFilterImageToPDF (malformed TIFF)", cfFilterImageToPDF, NULL, badtiff,
      "image/tiff", "application/pdf", MODE_NORMAL, EXPECT_ERR, EXPECT_SKIP },
    { "cfFilterImageToPDF (valid TIFF)", cfFilterImageToPDF, NULL, goodtiff,
      "image/tiff", "application/pdf",
      MODE_NORMAL | MODE_ALIASED, EXPECT_OK, EXPECT_ANY },
    { "cfFilterImageToRaster (malformed TIFF)", cfFilterImageToRaster, NULL,
      badtiff, "image/tiff", "application/vnd.cups-raster",
      MODE_NORMAL, EXPECT_ERR, EXPECT_SKIP },
    { "cfFilterImageToRaster (valid TIFF)", cfFilterImageToRaster, NULL,
      goodtiff, "image/tiff", "application/vnd.cups-raster",
      MODE_NORMAL | MODE_ALIASED, EXPECT_OK, EXPECT_ANY },
#endif

    // cfFilterTextToText & cfFilterTextToPDF
    { "cfFilterTextToText", cfFilterTextToText, NULL, txt,
      "text/plain", "text/plain",
      MODE_NORMAL | MODE_ALIASED | MODE_NEG, EXPECT_OK, EXPECT_OK },
#ifdef HAVE_FONTCONFIG
    { "cfFilterTextToPDF", cfFilterTextToPDF, NULL, txt,
      "text/plain", "application/pdf",
      MODE_NORMAL | MODE_ALIASED | MODE_NEG,
      charset_ok ? EXPECT_OK : EXPECT_ANY, EXPECT_ANY },
#else
    { "cfFilterTextToPDF (no fontconfig)", cfFilterTextToPDF, NULL, txt,
      "text/plain", "application/pdf",
      MODE_NORMAL | MODE_NEG, EXPECT_ERR, EXPECT_SKIP },
#endif

#ifdef HAVE_GHOSTSCRIPT
    { "cfFilterGhostscript (PDF)", cfFilterGhostscript, &pdf_format, pdf,
      "application/pdf", "application/pdf",
      MODE_NORMAL | MODE_NS_ALIAS | MODE_NEG, EXPECT_OK, EXPECT_OK },
    { "cfFilterGhostscript (bad input)", cfFilterGhostscript, &pdf_format, bad,
      "application/pdf", "application/pdf",
      MODE_NORMAL | MODE_ALIASED, EXPECT_ERR, EXPECT_ANY },
#endif

    // filter.c helpers
    { "cfFilterTee", cfFilterTee, NULL, txt, "text/plain", "text/plain",
      MODE_NORMAL | MODE_NEG, EXPECT_OK, EXPECT_SKIP },
    { "cfFilterTee (empty)", cfFilterTee, NULL, NULL,
      "text/plain", "text/plain", MODE_ALIASED, EXPECT_OK, EXPECT_OK },
    { "cfFilterExternal (empty path)", cfFilterExternal, &ext_empty, txt,
      "text/plain", "text/plain", MODE_NORMAL, EXPECT_ERR, EXPECT_SKIP },
    { "cfFilterExternal (/bin/true)", cfFilterExternal, &ext_true, txt,
      "text/plain", "text/plain",
      MODE_NORMAL | MODE_ALIASED | MODE_NEG, EXPECT_OK, EXPECT_OK },
    { "cfFilterRunAsUser", cfFilterRunAsUser, &rau, txt,
      "text/plain", "text/plain",
      MODE_NORMAL | MODE_ALIASED, EXPECT_OK, EXPECT_OK }
  };

  setbuf(stdout, NULL);

  for (i = 0; i < sizeof(temps) / sizeof(temps[0]); i ++)
  {
    if ((fd = mkstemps(temps[i], 4)) < 0)
      return (1);
    close(fd);
  }

  if (write_pdf(pdf) || write_pwg(pwg) ||
      write_bytes(txt, sample_text, sizeof(sample_text) - 1) ||
      write_bytes(bad, bad_data, sizeof(bad_data) - 1)
#ifdef HAVE_LIBTIFF
      || write_bad_tiff(badtiff) || write_minimal_tiff(goodtiff)
#endif
      )
  {
    puts("FAIL: unable to write the input files");
    return (1);
  }

  for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i ++)
    passed &= run_case(&cases[i], out);

  // cfFilterBannerToPDF with read-only outputfd
  {
    cf_filter_data_t data;
    int infd = open(bad, O_RDONLY);
    int outfd = open(out, O_RDONLY);
    init_data(&data, "application/vnd.cups-pdf-banner", "application/pdf");
    if (infd < 0 || outfd < 0 ||
        cfFilterBannerToPDF(infd, outfd, 1, &data, NULL) == 0 ||
        fcntl(infd, F_GETFD) != -1 || fcntl(outfd, F_GETFD) != -1)
    {
      printf("FAIL: cfFilterBannerToPDF (read-only outfd)\n");
      if (infd >= 0 && fcntl(infd, F_GETFD) != -1) close(infd);
      if (outfd >= 0 && fcntl(outfd, F_GETFD) != -1) close(outfd);
      passed = 0;
    }
    else
      printf("PASS: cfFilterBannerToPDF (read-only outfd)\n");
  }

#ifdef HAVE_FONTCONFIG
  if (charset_ok)
  {
    passed &= run_in_child("cfFilterTextToPDF (inputfd==1)",
                           child_texttopdf_in1, &io);
    passed &= run_in_child("cfFilterTextToPDF (inputfd==outputfd==1)",
                           child_texttopdf_both1, &io);
  }
  else
  {
    printf("SKIP: cfFilterTextToPDF (inputfd==1) (no charsets/pdf.utf-8)\n");
    printf("SKIP: cfFilterTextToPDF (inputfd==outputfd==1) (no charsets/pdf.utf-8)\n");
  }
#endif
  passed &= run_in_child("cfFilterPWGToRaster (no log function)",
                         child_pwgtoraster_no_log, &pwg_io);
  passed &= test_filter_popen(txt);
  passed &= test_filter_chain();
  passed &= run_in_child("cfFilterExternal (outputfd==0)",
                         child_external_outfd0, &io);
  passed &= run_in_child("cfFilterExternal (outputfd==0, fd 1 closed)",
                         child_external_outfd0_no1, &io);
  passed &= run_in_child("cfFilterExternal (inputfd==outputfd==0)",
                         child_external_both0, &io);
  passed &= run_in_child("cfFilterExternal (inputfd==outputfd==1)",
                         child_external_both1, &io);
  passed &= run_in_child("cfFilterExternal (SysV aliased fd 0)",
                         child_external_sysv_fd0, &io);
#if !defined(__APPLE__) && !defined(_WIN32)
  passed &= run_in_child("cfFilterExternal (SysV temp file failure)",
                         child_external_sysv_tmpfail, &io);
#endif
#ifdef HAVE_GHOSTSCRIPT
  passed &= run_in_child("cfFilterGhostscript (write error reaps children)",
                         child_gs_write_error_reap, &io);
#endif

  for (i = 0; i < sizeof(temps) / sizeof(temps[0]); i ++)
    unlink(temps[i]);

  return (passed ? 0 : 1);
}

/* === cupsfilters/test-filter-allocation.c === */
//
// Regression tests for filter setup allocation failures.
//
// Copyright 2026 by Ronit Mehta.
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//

#ifndef _GNU_SOURCE
#  define _GNU_SOURCE
#endif

static int allocations, fail_at, reject_add, forks;

static void *
checked_malloc(size_t size)
{
  if (++allocations == fail_at)
  {
    errno = ENOMEM;
    return (NULL);
  }
  return (malloc(size));
}

static int
checked_array_add(cups_array_t *array, void *element)
{
  return (reject_add ? 0 : cupsArrayAdd(array, element));
}

static pid_t
checked_fork(void)
{
  forks++;
  return (fork());
}

/* Inject failures into the production allocation and process paths. */
#define malloc checked_malloc
#define cupsArrayAdd checked_array_add
#define fork checked_fork
#include "filter.c"
#include "universal.c"
#undef malloc
#undef cupsArrayAdd
#undef fork

static void
delete_chain(cups_array_t *chain)
{
  cf_filter_filter_in_chain_t *filter;

  while ((filter = cupsArrayGetFirst(chain)) != NULL)
  {
    cupsArrayRemove(chain, filter);
    free(filter->parameters);
    free(filter);
  }
  cupsArrayDelete(chain);
}

static int
test_entry(void)
{
  cups_array_t *chain = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
  cf_filter_out_format_t format = CF_FILTER_OUT_FORMAT_PCLM;
  cf_filter_filter_in_chain_t *filter;

  if (!chain)
    return (1);
  for (fail_at = 1; fail_at <= 2; fail_at++)
  {
    allocations = 0;
    filter = add_filter(chain, cfFilterPWGToPDF, &format, sizeof(format), "pclm");
    if (filter || cupsArrayGetCount(chain))
    {
      delete_chain(chain);
      return (1);
    }
  }
  fail_at = 0;
  reject_add = 1;
  filter = add_filter(chain, cfFilterPWGToPDF, &format, sizeof(format), "pclm");
  reject_add = 0;
  if (filter || cupsArrayGetCount(chain))
  {
    delete_chain(chain);
    return (1);
  }
  filter = add_filter(chain, cfFilterPWGToPDF, &format, sizeof(format), "pclm");
  if (!filter || filter->parameters == &format ||
      *(cf_filter_out_format_t *)filter->parameters != format)
  {
    delete_chain(chain);
    return (1);
  }
  delete_chain(chain);
  return (0);
}

static int
test_universal(void)
{
  cf_filter_data_t data = { 0 };

  data.content_type = "image/png";
  data.final_content_type = "application/PCLm";
  for (fail_at = 1; fail_at <= 4; fail_at++)
  {
    int inputfd = open("/dev/null", O_RDONLY);
    int outputfd = open("/dev/null", O_WRONLY);

    if (inputfd < 0 || outputfd < 0)
    {
      if (inputfd >= 0)
        close(inputfd);
      if (outputfd >= 0)
        close(outputfd);
      return (1);
    }
    allocations = forks = 0;
    if (!cfFilterUniversal(inputfd, outputfd, 0, &data, NULL) || forks)
      return (1);
    if (fcntl(inputfd, F_GETFD) >= 0 || errno != EBADF ||
        fcntl(outputfd, F_GETFD) >= 0 || errno != EBADF)
      return (1);
  }
  fail_at = 0;
  return (0);
}

static int
noop_filter(int inputfd, int outputfd, int seekable,
            cf_filter_data_t *data, void *parameters)
{
  (void)inputfd;
  (void)outputfd;
  (void)seekable;
  (void)data;
  (void)parameters;
  return (0);
}

static int
test_pids(int failure, int fail_add)
{
  cups_array_t *chain = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
  cf_filter_filter_in_chain_t filters[2] = {
    { noop_filter, NULL, "first" }, { noop_filter, NULL, "second" }
  };
  cf_filter_data_t data = { 0 };
  int inputfd, outputfd, status, result;

  if (!chain)
    return (1);
  if (!cupsArrayAdd(chain, &filters[0]) || !cupsArrayAdd(chain, &filters[1]))
  {
    cupsArrayDelete(chain);
    return (1);
  }
  inputfd = open("/dev/null", O_RDONLY);
  outputfd = open("/dev/null", O_WRONLY);
  if (inputfd < 0 || outputfd < 0)
  {
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0)
      close(outputfd);
    cupsArrayDelete(chain);
    return (1);
  }
  allocations = forks = 0;
  fail_at = failure;
  reject_add = fail_add;
  result = cfFilterChain(inputfd, outputfd, 0, &data, chain);
  fail_at = reject_add = 0;
  cupsArrayDelete(chain);
  if (!result || forks != (failure == 1 ? 0 : 1))
    return (1);
  if (fcntl(inputfd, F_GETFD) >= 0 || errno != EBADF)
    return (1);
  if (fcntl(outputfd, F_GETFD) >= 0 || errno != EBADF)
    return (1);
  if (waitpid(-1, &status, WNOHANG) != -1 || errno != ECHILD)
    return (1);
  return (0);
}

#ifndef HAVE_GHOSTSCRIPT
static int saw_gs_required_log;

static void
capture_gs_log(void *logdata, cf_loglevel_t level, const char *format, ...)
{
  char		buf[512];
  va_list	ap;

  (void)logdata;
  (void)level;
  va_start(ap, format);
  vsnprintf(buf, sizeof(buf), format, ap);
  va_end(ap);
  if (strstr(buf, "requires Ghostscript"))
    saw_gs_required_log = 1;
}

static int
write_minimal_pdf(const char *path)
{
  FILE		*fp;
  long		offsets[6], xref;
  int		i, failed;
  static const unsigned char pixels[] = { 0, 255, 0 };
  static const char content[] = "q 72 0 0 72 0 0 cm /Image1 Do Q\n";

  if ((fp = fopen(path, "wb")) == NULL)
    return (1);

  fputs("%PDF-1.4\n", fp);
  offsets[1] = ftell(fp);
  fputs("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n", fp);
  offsets[2] = ftell(fp);
  fputs("2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n", fp);
  offsets[3] = ftell(fp);
  fputs("3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 72 72] "
        "/Resources << /XObject << /Image1 4 0 R >> >> /Contents 5 0 R >>\n"
        "endobj\n", fp);
  offsets[4] = ftell(fp);
  fputs("4 0 obj\n<< /Type /XObject /Subtype /Image /Width 1 /Height 1 "
        "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Length 3 >>\nstream\n",
        fp);
  fwrite(pixels, 1, sizeof(pixels), fp);
  fputs("\nendstream\nendobj\n", fp);
  offsets[5] = ftell(fp);
  fprintf(fp, "5 0 obj\n<< /Length %zu >>\nstream\n%sendstream\nendobj\n",
          strlen(content), content);
  xref = ftell(fp);
  fputs("xref\n0 6\n0000000000 65535 f \n", fp);
  for (i = 1; i < 6; i ++)
    fprintf(fp, "%010ld 00000 n \n", offsets[i]);
  fprintf(fp, "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
          xref);

  failed = ferror(fp);
  if (fclose(fp))
    failed = 1;
  return (failed);
}

static int
test_universal_no_gs(void)
{
  static const struct
  {
    const char	*final_ct;
    const char	*actual_ct;
    const char	*magic;
    int		expect_err;
  } cases[] = {
    { "application/pdf", "application/vnd.cups-pdf", "%PDF-", 0 },
    { "application/pdf", "image/pwg-raster", "RaS2", 0 },
    { NULL, "image/urf", "UNIRAST", 0 },
    { NULL, "application/vnd.cups-raster", "3SaR", 0 },
    { "application/pdf", "application/PCLm", "%PCLm-1", 0 },
    { "application/pdf", "application/vnd.cups-pdf-ocr", NULL, 1 }
  };
  char		inpath[] = "/tmp/lcf-uni-in-XXXXXX",
		outpath[] = "/tmp/lcf-uni-out-XXXXXX";
  ipp_t		*attrs;
  size_t	i;
  int		fd, failed = 0;

  if ((fd = mkstemp(inpath)) < 0)
    return (1);
  close(fd);
  if ((fd = mkstemp(outpath)) < 0)
  {
    unlink(inpath);
    return (1);
  }
  close(fd);

  attrs = ippNew();
  if (!attrs || write_minimal_pdf(inpath))
  {
    ippDelete(attrs);
    unlink(inpath);
    unlink(outpath);
    return (1);
  }
  ippAddResolution(attrs, IPP_TAG_PRINTER, "pclm-source-resolution-supported",
                   IPP_RES_PER_INCH, 300, 300);
  ippAddString(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
               "pclm-strip-height-supported", NULL, "16");
  ippAddInteger(attrs, IPP_TAG_PRINTER, IPP_TAG_INTEGER,
                "pclm-strip-height-preferred", 16);
  ippAddString(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
               "pclm-compression-method-preferred", NULL, "flate");

  fail_at = reject_add = 0;
  for (i = 0; i < sizeof(cases) / sizeof(cases[0]) && !failed; i ++)
  {
    cf_filter_data_t			data = { 0 };
    cf_filter_universal_parameter_t	up = { 0 };
    struct stat				st = { 0 };
    char				hdr[32];
    int					inputfd, outputfd, ret, rfd;
    ssize_t				n = 0;

    inputfd = open(inpath, O_RDONLY);
    outputfd = open(outpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (inputfd < 0 || outputfd < 0)
    {
      if (inputfd >= 0)
        close(inputfd);
      if (outputfd >= 0)
        close(outputfd);
      failed = 1;
      break;
    }

    data.content_type = (char *)"application/pdf";
    data.final_content_type = (char *)cases[i].final_ct;
    data.printer_attrs = attrs;
    data.copies = 1;
    data.logfunc = capture_gs_log;
    up.actual_output_type = (char *)cases[i].actual_ct;
    saw_gs_required_log = 0;

    ret = cfFilterUniversal(inputfd, outputfd, 1, &data, &up);
    if (fcntl(inputfd, F_GETFD) >= 0 || errno != EBADF ||
        fcntl(outputfd, F_GETFD) >= 0 || errno != EBADF ||
        data.final_content_type != cases[i].final_ct)
      failed = 1;
    if (stat(outpath, &st) != 0)
      failed = 1;

    memset(hdr, 0, sizeof(hdr));
    rfd = open(outpath, O_RDONLY);
    if (rfd >= 0)
    {
      n = read(rfd, hdr, sizeof(hdr) - 1);
      close(rfd);
    }

    if (cases[i].expect_err)
    {
      if (ret == 0 || st.st_size != 0 || !saw_gs_required_log)
        failed = 1;
    }
    else if (ret != 0 || st.st_size == 0 || n <= 0)
      failed = 1;
    else if (!strcmp(cases[i].actual_ct, "application/vnd.cups-raster"))
    {
      if (memcmp(hdr, "3SaR", 4) != 0 && memcmp(hdr, "RaS3", 4) != 0)
        failed = 1;
    }
    else if (!strcmp(cases[i].actual_ct, "application/PCLm"))
    {
      if (memcmp(hdr, "%PDF-", 5) != 0 || !strstr(hdr, cases[i].magic))
        failed = 1;
    }
    else if (memcmp(hdr, cases[i].magic, strlen(cases[i].magic)) != 0)
      failed = 1;

    if (failed)
      fprintf(stderr, "universal !HAVE_GHOSTSCRIPT failed: actual=%s ret=%d "
              "size=%ld log=%d\n", cases[i].actual_ct, ret, (long)st.st_size,
              saw_gs_required_log);
  }

  ippDelete(attrs);
  unlink(inpath);
  unlink(outpath);
  return (failed);
}
#endif // !HAVE_GHOSTSCRIPT

static int
test_filter_allocation_run(void)
{
  if (test_entry() || test_universal() || test_pids(1, 0) ||
      test_pids(2, 0) || test_pids(0, 1)
#ifndef HAVE_GHOSTSCRIPT
      || test_universal_no_gs()
#endif
      )
  {
    fputs("Filter allocation failure test failed\n", stderr);
    return (1);
  }
  return (0);
}

int
main(void)
{
  int status = 0, r;

  status |= test_filter_chain_status_run();
  if ((r = test_filter_run_as_user_run()) != 77)
    status |= r;
  status |= test_filter_close_fds_run();
  status |= test_filter_allocation_run();

  return (status ? 1 : 0);
}
