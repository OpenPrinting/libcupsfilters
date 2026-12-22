//
// Harness for test-pdftopdf-print-as-image.sh: run cfFilterPDFToPDF() and
// cfFilterUniversal() with print-as-image options and verify fd safety.
//
// Usage: test-pdftopdf-print-as-image <mode> <input> <output>
//
// Modes:
//   default        cfFilterPDFToPDF() without print-as-image
//   false          cfFilterPDFToPDF() with print-as-image=false
//   image          cfFilterPDFToPDF() with print-as-image=true (NULL printer_attrs)
//   ppd-alias      cfFilterPDFToPDF() with PrintAsImage=True
//   ipp-attr       cfFilterPDFToPDF() with IPP job_attrs print-as-image=true
//   mono           cfFilterPDFToPDF() with print-as-image=true print-color-mode=monochrome
//   dpi150         cfFilterPDFToPDF() with print-as-image=true print-as-image-dpi=150
//   dpi300         cfFilterPDFToPDF() with print-as-image=true print-as-image-resolution=300dpi
//   copies            cfFilterPDFToPDF() with print-as-image=true copies=3
//   vnd-cups-pdf-copies cfFilterPDFToPDF() with vnd.cups-pdf, print-as-image=true, copies=3
//   vnd-cups-pdf-1copy  cfFilterPDFToPDF() with vnd.cups-pdf, print-as-image=true, copies=1
//   ps-copies           cfFilterPDFToPDF() with vnd.cups-postscript, print-as-image=true, copies=3
//   vendor-mime         cfFilterPDFToPDF() with application/vnd.foo, print-as-image=true
//   env-res-default     cfFilterPDFToPDF() with IPP_PRINT_AS_IMAGE_RESOLUTION_DEFAULT=150dpi
//   gs-pdf-image-no-opt cfFilterGhostscript(PDF_IMAGE) without print-as-image (NULL printer_attrs)
//   pclm-printer   cfFilterPDFToPDF() with PCLm-capable printer_attrs -> PDF target
//   raster-target  cfFilterPDFToPDF() with print-as-image=true -> image/pwg-raster
//   universal-off     cfFilterUniversal() application/pdf -> application/pdf (default)
//   universal-on      cfFilterUniversal() application/pdf -> application/pdf (print-as-image=true)
//   universal-jcl-pdf cfFilterUniversal() with actual_output_type="application/pdf"
//   fail              cfFilterPDFToPDF() on invalid input with print-as-image=true
//
// Copyright © 2026 by OpenPrinting
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <config.h>
#include <cupsfilters/filter.h>
#include <cups/cups.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


//
// 'log_to_stderr()' - Log function printing messages to stderr.
//

static void
log_to_stderr(void *data,
	      cf_loglevel_t level,
	      const char *message,
	      ...)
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
// 'build_pclm_color_printer_attrs()' - Build IPP printer attributes that
//                                      advertise both color and PCLm support.
//

static ipp_t *
build_pclm_color_printer_attrs(void)
{
  ipp_t *attrs = ippNew();

  if (!attrs)
    return (NULL);

  ippAddBoolean(attrs, IPP_TAG_PRINTER, "color-supported", 1);
  ippAddResolution(attrs, IPP_TAG_PRINTER, "pclm-source-resolution-supported",
		   IPP_RES_PER_INCH, 300, 300);
  ippAddResolution(attrs, IPP_TAG_PRINTER, "pclm-source-resolution-default",
		   IPP_RES_PER_INCH, 300, 300);
  ippAddString(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
	       "pclm-compression-method-preferred", NULL, "flate");
  return (attrs);
}


//
// 'main()' - Run the requested print-as-image test mode.
//

int
main(int argc, char *argv[])
{
  const char *mode, *input, *output;
  int infd = -1, outfd = -1, ret = 1;
  int use_universal = 0;
  int use_gs_pdf_image = 0;
  cf_filter_universal_parameter_t universal_params;
  cf_filter_universal_parameter_t *universal_params_ptr = NULL;
  cf_filter_data_t data;
  ipp_t *printer_attrs = NULL;
  ipp_t *job_attrs = NULL;

  memset(&universal_params, 0, sizeof(universal_params));

  if (argc != 4)
  {
    fprintf(stderr, "Usage: %s <mode> <input> <output>\n", argv[0]);
    return (2);
  }

  mode = argv[1];
  input = argv[2];
  output = argv[3];

  memset(&data, 0, sizeof(data));
  data.printer = (char *)"test-printer";
  data.job_id = 1;
  data.job_user = (char *)"test";
  data.job_title = (char *)"print-as-image-test";
  data.copies = 1;
  data.content_type = (char *)"application/pdf";
  data.final_content_type = (char *)"application/pdf";
  data.logfunc = log_to_stderr;
  data.back_pipe[0] = data.back_pipe[1] = -1;
  data.side_pipe[0] = data.side_pipe[1] = -1;

  if (!strcmp(mode, "default"))
  {
    // No print-as-image option
  }
  else if (!strcmp(mode, "false"))
  {
    data.num_options = cupsAddOption("print-as-image", "false",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "image"))
  {
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "ppd-alias"))
  {
    data.num_options = cupsAddOption("PrintAsImage", "True",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "ipp-attr"))
  {
    job_attrs = ippNew();
    ippAddBoolean(job_attrs, IPP_TAG_JOB, "print-as-image", 1);
    data.job_attrs = job_attrs;
  }
  else if (!strcmp(mode, "mono"))
  {
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
    data.num_options = cupsAddOption("print-color-mode", "monochrome",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "dpi150"))
  {
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
    data.num_options = cupsAddOption("print-as-image-dpi", "150",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "dpi300"))
  {
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
    data.num_options = cupsAddOption("print-as-image-resolution", "300dpi",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "copies"))
  {
    data.copies = 3;
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "vnd-cups-pdf-copies"))
  {
    data.copies = 3;
    data.final_content_type = (char *)"application/vnd.cups-pdf";
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "vnd-cups-pdf-1copy"))
  {
    data.copies = 1;
    data.final_content_type = (char *)"application/vnd.cups-pdf";
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "ps-copies"))
  {
    data.copies = 3;
    data.final_content_type = (char *)"application/vnd.cups-postscript";
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "vendor-mime"))
  {
    data.final_content_type = (char *)"application/vnd.foo";
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "a4-media"))
  {
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
    data.num_options = cupsAddOption("media", "iso_a4_210x297mm",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "letter-media"))
  {
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
    data.num_options = cupsAddOption("media", "na_letter_8.5x11in",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "env-res-default"))
  {
    setenv("IPP_PRINT_AS_IMAGE_RESOLUTION_DEFAULT", "150dpi", 1);
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "gs-pdf-image-no-opt"))
  {
    use_gs_pdf_image = 1;
  }
  else if (!strcmp(mode, "pclm-printer"))
  {
    printer_attrs = build_pclm_color_printer_attrs();
    data.printer_attrs = printer_attrs;
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "raster-target"))
  {
    data.final_content_type = (char *)"image/pwg-raster";
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "universal-off"))
  {
    use_universal = 1;
  }
  else if (!strcmp(mode, "universal-on"))
  {
    use_universal = 1;
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "universal-jcl-pdf"))
  {
    use_universal = 1;
    universal_params.actual_output_type = (char *)"application/pdf";
    universal_params_ptr = &universal_params;
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else if (!strcmp(mode, "fail"))
  {
    data.num_options = cupsAddOption("print-as-image", "true",
				     data.num_options, &data.options);
  }
  else
  {
    fprintf(stderr, "Unknown mode \"%s\"\n", mode);
    return (2);
  }

  if ((infd = open(input, O_RDONLY)) < 0)
  {
    perror("open input");
    goto cleanup;
  }

  if ((outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
  {
    perror("open output");
    goto cleanup;
  }

  if (use_universal)
  {
    ret = cfFilterUniversal(infd, outfd, 1, &data, universal_params_ptr);
    infd = -1;
    outfd = -1;
  }
  else if (use_gs_pdf_image)
  {
#ifdef HAVE_GHOSTSCRIPT
    cf_filter_out_format_t outformat = CF_FILTER_OUT_FORMAT_PDF_IMAGE;
    ret = cfFilterGhostscript(infd, outfd, 1, &data, &outformat);
    infd = -1;
    outfd = -1;
#else
    fprintf(stderr, "gs-pdf-image-no-opt requires Ghostscript\n");
    ret = 1;
#endif
  }
  else
  {
    ret = cfFilterPDFToPDF(infd, outfd, 1, &data, NULL);
    // Since #471, cfFilterPDFToPDF() takes ownership of and closes both fds.
    errno = 0;
    if (fcntl(infd, F_GETFD) >= 0 || errno != EBADF)
    {
      fprintf(stderr, "FAIL: cfFilterPDFToPDF() left caller's inputfd open\n");
      ret = 1;
    }
    errno = 0;
    if (fcntl(outfd, F_GETFD) >= 0 || errno != EBADF)
    {
      fprintf(stderr, "FAIL: cfFilterPDFToPDF() left caller's outputfd open\n");
      ret = 1;
    }
    infd = -1;
    outfd = -1;
  }

cleanup:
  if (infd >= 0)
    close(infd);
  if (outfd >= 0)
    close(outfd);
  cupsFreeOptions(data.num_options, data.options);
  ippDelete(printer_attrs);
  ippDelete(job_attrs);

  return (ret ? 1 : 0);
}
