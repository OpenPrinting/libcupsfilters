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
#include "config.h"
#include <cupsfilters/filter.h>
#include <cupsfilters/libcups2-private.h>
#include <cups/file.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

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

int
main(void)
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
