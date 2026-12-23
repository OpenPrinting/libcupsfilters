//
// Harness for test-ghostscript-ocr.sh: run cfFilterGhostscript() and
// cfFilterUniversal() on a file.
//
// Usage: test-ghostscript-ocr <mode> <input> <output> [tessdata_dir|-]
//                             [fallback] [seekable]
//
// Modes: ocr (CF_FILTER_OUT_FORMAT_PDF_OCR as parameter), content-type
// (OCR via final_content_type), image (raster-only PDF), pwg-ppd
// (CUPS Raster with a PPD sample header and media-class=PwgRaster),
// universal (cfFilterUniversal() to application/vnd.cups-pdf-ocr),
// available (cfFilterGhostscriptOCRAvailable(), prints the directory)
//
// The OCR settings are passed as job options; the language is taken
// from the environment variable OCR_LANGUAGE (default "eng").
//
// Copyright © 2026 by OpenPrinting
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <cupsfilters/filter.h>
#include <cups/cups.h>
#include <errno.h>
#include <stdarg.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>


//
// 'log_to_stderr()' - Log function printing everything to stderr
//

static void
log_to_stderr(void *data,            // I - Unused
	      cf_loglevel_t level,   // I - Log level
	      const char *message,   // I - Format string
	      ...)                   // I - Arguments
{
  va_list ap;
  static const char *levels[] = { "UNSPEC", "DEBUG", "INFO", "WARN", "ERROR",
				  "FATAL", "CONTROL" };

  (void)data;
  fprintf(stderr, "[%s] ",
	  (level >= 0 && level < (int)(sizeof(levels) / sizeof(levels[0])) ?
	   levels[level] : "?"));
  va_start(ap, message);
  vfprintf(stderr, message, ap);
  va_end(ap);
  fputc('\n', stderr);
}


//
// 'open_input()' - Open the input file directly or through a pipe
//

static int                           // O - File descriptor or -1
open_input(const char *path,         // I - Input file
	   int seekable)             // I - 1: open file, 0: feed via pipe
{
  int fd,
      pipefds[2];
  pid_t pid;
  char buf[8192];
  ssize_t n;

  if ((fd = open(path, O_RDONLY)) < 0)
  {
    perror("open input");
    return (-1);
  }

  if (seekable)
    return (fd);

  if (pipe(pipefds) < 0)
  {
    perror("pipe");
    close(fd);
    return (-1);
  }

  if ((pid = fork()) < 0)
  {
    perror("fork");
    close(fd);
    return (-1);
  }

  if (pid == 0)
  {
    // Child: copy the file into the pipe
    close(pipefds[0]);
    while ((n = read(fd, buf, sizeof(buf))) > 0)
      if (write(pipefds[1], buf, (size_t)n) != n)
	_exit(1);
    close(pipefds[1]);
    _exit(0);
  }

  close(pipefds[1]);
  close(fd);
  return (pipefds[0]);
}


//
// 'main()' - Run the requested mode
//

int                                  // O - Exit status
main(int argc,                       // I - Number of arguments
     char *argv[])                   // I - Arguments
{
  const char *mode,
	     *input,
	     *output,
	     *tessdata_dir = NULL,
	     *language = getenv("OCR_LANGUAGE");
  int fallback = 1,
      seekable = 1,
      infd,
      outfd,
      ret;
  cf_filter_data_t data;
  cf_filter_out_format_t outformat;
  cups_page_header_t sample;
  char dir[1024];

  if (argc < 4)
  {
    fprintf(stderr,
	    "Usage: %s <ocr|content-type|image|pwg-ppd|universal|available> "
	    "<input> <output> [tessdata_dir|-] [fallback] [seekable]\n", argv[0]);
    return (2);
  }

  mode = argv[1];
  input = argv[2];
  output = argv[3];
  if (argc > 4 && strcmp(argv[4], "-"))
    tessdata_dir = argv[4];
  if (argc > 5)
    fallback = atoi(argv[5]);
  if (argc > 6)
    seekable = atoi(argv[6]);
  if (!language || !language[0])
    language = "eng";

  memset(&data, 0, sizeof(data));
  data.copies = 1;
  data.content_type = (char *)"application/pdf";
  data.final_content_type = (char *)"application/pdf";
  data.logfunc = log_to_stderr;

  data.num_options = cupsAddOption("ocr-language", language,
				   data.num_options, &data.options);
  data.num_options = cupsAddOption("ocr-fallback", fallback ? "true" : "false",
				   data.num_options, &data.options);
  data.num_options = cupsAddOption("ocr-resolution", "300",
				   data.num_options, &data.options);
  if (tessdata_dir)
    data.num_options = cupsAddOption("ocr-tessdata-dir", tessdata_dir,
				     data.num_options, &data.options);

  if (!strcmp(mode, "available"))
  {
    ret = cfFilterGhostscriptOCRAvailable(&data, dir, sizeof(dir));
    if (ret)
      printf("%s\n", dir);
    return (ret ? 0 : 1);
  }

  if ((infd = open_input(input, seekable)) < 0)
    return (1);

  if ((outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
  {
    perror("open output");
    return (1);
  }

  if (!strcmp(mode, "ocr"))
  {
    outformat = CF_FILTER_OUT_FORMAT_PDF_OCR;
    ret = cfFilterGhostscript(infd, outfd, seekable, &data, &outformat);
  }
  else if (!strcmp(mode, "content-type"))
  {
    data.final_content_type = (char *)"application/vnd.cups-pdf-ocr";
    ret = cfFilterGhostscript(infd, outfd, seekable, &data, NULL);
  }
  else if (!strcmp(mode, "image"))
  {
    outformat = CF_FILTER_OUT_FORMAT_PDF_IMAGE;
    ret = cfFilterGhostscript(infd, outfd, seekable, &data, &outformat);
  }
  else if (!strcmp(mode, "pwg-ppd"))
  {
    // A PPD with *PWGRaster: "Yes": libppd supplies the PPD's sample
    // header (no MediaClass) and adds media-class=PwgRaster
    memset(&sample, 0, sizeof(sample));
    sample.NumCopies        = 1;
    sample.HWResolution[0]  = 150;
    sample.HWResolution[1]  = 150;
    sample.cupsBitsPerColor = 8;
    sample.cupsBitsPerPixel = 8;
    sample.cupsColorOrder   = CUPS_ORDER_CHUNKED;
    sample.cupsColorSpace   = CUPS_CSPACE_SW;
    sample.cupsNumColors    = 1;
    data.header = &sample;
    data.final_content_type = (char *)"application/vnd.cups-raster";
    data.num_options = cupsAddOption("media-class", "PwgRaster",
				     data.num_options, &data.options);
    outformat = CF_FILTER_OUT_FORMAT_CUPS_RASTER;
    ret = cfFilterGhostscript(infd, outfd, seekable, &data, &outformat);
  }
  else if (!strcmp(mode, "universal"))
  {
    data.final_content_type = (char *)"application/vnd.cups-pdf-ocr";
    ret = cfFilterUniversal(infd, outfd, seekable, &data, NULL);
  }
  else
  {
    fprintf(stderr, "Unknown mode \"%s\"\n", mode);
    return (2);
  }

  while (wait(NULL) > 0);

  if (ret)
    fprintf(stderr, "Filter function returned %d\n", ret);

  return (ret ? 1 : 0);
}
