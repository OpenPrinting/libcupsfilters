//
// Universal filter function for libcupsfilters.
//
// Converts from any input format into any output format, calling an
// auto-selected chain of filter functions.
//
// Copyright 2021 by Pranshu Kharkwal
// Copyright 2021-2022 by Till Kamppeter
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <config.h>

#include <cupsfilters/filter.h>
#include <cupsfilters/libcups2-private.h>
#include "ipp-options-private.h"
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <ctype.h>
#include <limits.h>
#include <cups/cups.h>

static cf_filter_filter_in_chain_t *
add_filter(cups_array_t *chain, cf_filter_function_t function,
           const void *parameters, size_t parameter_size, char *name)
{
  cf_filter_filter_in_chain_t *filter = malloc(sizeof(*filter));

  if (!filter)
    return (NULL);
  filter->function = function;
  filter->name = name;
  filter->parameters = NULL;
  if (parameter_size)
  {
    filter->parameters = malloc(parameter_size);
    if (!filter->parameters)
    {
      free(filter);
      return (NULL);
    }
    memcpy(filter->parameters, parameters, parameter_size);
  }
  if (!cupsArrayAdd(chain, filter))
  {
    free(filter->parameters);
    free(filter);
    return (NULL);
  }
  return (filter);
}

#ifndef HAVE_GHOSTSCRIPT
//
// 'pdf_to_raster_filter()' - Call cfFilterPDFToRaster() with the resolved
//                            output format from cfFilterUniversal().
//

static int				// O - Error status
pdf_to_raster_filter(int inputfd,	// I - File descriptor input stream
		     int outputfd,	// I - File descriptor output stream
		     int inputseekable,	// I - Is input stream seekable?
		     cf_filter_data_t *data, // I - Job and printer data
		     void *parameters)	// I - Output format pointer
{
  cf_filter_data_t	raster_data = *data;
  cf_filter_out_format_t outformat =
    parameters ? *(cf_filter_out_format_t *)parameters :
		 CF_FILTER_OUT_FORMAT_CUPS_RASTER;

  switch (outformat)
  {
    case CF_FILTER_OUT_FORMAT_PWG_RASTER:
      raster_data.final_content_type = (char *)"image/pwg-raster";
      break;
    case CF_FILTER_OUT_FORMAT_APPLE_RASTER:
      raster_data.final_content_type = (char *)"image/urf";
      break;
    case CF_FILTER_OUT_FORMAT_PCLM:
      raster_data.final_content_type = (char *)"application/PCLm";
      break;
    default:
      raster_data.final_content_type = (char *)"application/vnd.cups-raster";
      break;
  }

  return (cfFilterPDFToRaster(inputfd, outputfd, inputseekable,
			      &raster_data, NULL));
}
#endif // !HAVE_GHOSTSCRIPT


//
// 'cfFilterUniversal()' - Filter a file from any input format to any output format.
//

int					// O - Error status
cfFilterUniversal(int inputfd,		// I - File descriptor input stream
		  int outputfd,		// I - File descriptor output stream
		  int inputseekable,	// I - Is input stream seekable?
		  cf_filter_data_t *data, // I - Job and printer data
		  void *parameters)	// I - Filter-specific parameters
{
  char *input;
  char *final_output;
  char output[256];
  char input_super[16] = "";
  char input_type[256] = "";
  char output_super[16] = "";
  char output_type[256] = "";
  cf_filter_out_format_t outformat;
  cf_filter_filter_in_chain_t *filter, *next;
  cf_filter_universal_parameter_t *universal_parameters;
  cf_logfunc_t log = data->logfunc;
  void *ld = data->logdata;
  int ret = 0;

  universal_parameters = (cf_filter_universal_parameter_t *)parameters;
  input = data->content_type;
  if (input == NULL)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterUniversal: No input data format supplied.");
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0 && outputfd != inputfd)
      close(outputfd);
    return (1);
  }

  final_output = data->final_content_type;
  if (final_output == NULL)
  {
    final_output = (universal_parameters ?
		    universal_parameters->actual_output_type : NULL);
    if (final_output == NULL)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterUniversal: No output data format supplied.");
      if (inputfd >= 0)
        close(inputfd);
      if (outputfd >= 0 && outputfd != inputfd)
        close(outputfd);
      return (1);
    }
  }

  if (universal_parameters && universal_parameters->actual_output_type)
    strncpy(output, universal_parameters->actual_output_type,
	    sizeof(output) - 1);
  else
    strncpy(output, data->final_content_type, sizeof(output) - 1);
  output[sizeof(output) - 1] = '\0';

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterUniversal: Converting from %s to %s", input, output);
  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterUniversal: Final output format for job: %s",
	       final_output);

  if (sscanf(input, "%15[^/]/%255s", input_super, input_type) != 2 ||
      sscanf(output, "%15[^/]/%255s", output_super, output_type) != 2)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterUniversal: Invalid MIME format: %s -> %s",
		 input, output);
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0 && outputfd != inputfd)
      close(outputfd);
    return (1);
  }

  cups_array_t *filter_chain;
  filter_chain = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
  if (!filter_chain)
    goto allocation_failed;

  if (!strcasecmp(input_super, "image") && strcasecmp(input_type, "urf") &&
      strcasecmp(input_type, "pwg-raster"))
  {
    if (!strcasecmp(output_type, "vnd.cups-raster") ||
	!strcasecmp(output_type, "urf") ||
	!strcasecmp(output_type, "pwg-raster") ||
	!strcasecmp(output_type, "PCLm"))
    {
      filter = add_filter(filter_chain, cfFilterImageToRaster,
                          NULL, 0, "imagetoraster");
      if (!filter)
        goto allocation_failed;
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterUniversal: Adding %s to chain", filter->name);

      if (!strcasecmp(output, "image/pwg-raster") ||
	  !strcasecmp(output, "application/PCLm"))
      {
	filter = add_filter(filter_chain, cfFilterRasterToPWG,
	                    NULL, 0, "rastertopwg");
	if (!filter)
	  goto allocation_failed;
	if (log) log(ld, CF_LOGLEVEL_DEBUG,
		     "cfFilterUniversal: Adding %s to chain", filter->name);

	if (!strcasecmp(output, "application/PCLm"))
        {

	  outformat = CF_FILTER_OUT_FORMAT_PCLM;
	  filter = add_filter(filter_chain, cfFilterPWGToPDF,
	                      &outformat, sizeof(outformat), "pwgtopclm");
	  if (!filter)
	    goto allocation_failed;
	  if (log) log(ld, CF_LOGLEVEL_DEBUG,
		       "cfFilterUniversal: Adding %s to chain", filter->name);
	}
      }
      else if (!strcasecmp(output, "image/urf"))
      {
	filter = add_filter(filter_chain, cfFilterRasterToPWG,
	                    NULL, 0, "rastertopwg");
	if (!filter)
	  goto allocation_failed;
	if (log) log(ld, CF_LOGLEVEL_DEBUG,
		     "cfFilterUniversal: Adding %s to chain", filter->name);
      }
    }
    else
    {
      filter = add_filter(filter_chain, cfFilterImageToPDF,
                          NULL, 0, "imagetopdf");
      if (!filter)
        goto allocation_failed;
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterUniversal: Adding %s to chain", filter->name);
    }
  }
  else
  {
#ifdef HAVE_GHOSTSCRIPT
    if (!strcasecmp(input, "application/postscript") || !strcasecmp(input, "application/vnd.cups-postscript"))
    {

      outformat = CF_FILTER_OUT_FORMAT_PDF;
      filter = add_filter(filter_chain, cfFilterGhostscript,
                          &outformat, sizeof(outformat), "ghostscript");
      if (!filter)
        goto allocation_failed;
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterUniversal: Adding %s to chain", filter->name);
    }
    else
#endif // HAVE_GHOSTSCRIPT
#ifdef HAVE_FONTCONFIG
    if (!strcasecmp(input_super, "text") ||
	(!strcasecmp(input_super, "application") && input_type[0] == 'x'))
    {
      filter = add_filter(filter_chain, cfFilterTextToPDF,
                          universal_parameters ? &universal_parameters->texttopdf_params : NULL,
                          universal_parameters ? sizeof(universal_parameters->texttopdf_params) : 0,
                          "texttopdf");
      if (!filter)
        goto allocation_failed;
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterUniversal: Adding %s to chain",
		   filter->name);
    }
    else
#endif // HAVE_FONTCONFIG
    if (!strcasecmp(input, "image/urf") ||
	     !strcasecmp(input, "image/pwg-raster"))
    {

      outformat = CF_FILTER_OUT_FORMAT_PDF;
      filter = add_filter(filter_chain, cfFilterPWGToPDF,
                          &outformat, sizeof(outformat), "pwgtopdf");
      if (!filter)
        goto allocation_failed;
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterUniversal: Adding %s to chain", filter->name);
    }
#ifdef HAVE_GHOSTSCRIPT
    else if (!strcasecmp(input_type, "vnd.adobe-reader-postscript"))
    {

      outformat = CF_FILTER_OUT_FORMAT_PWG_RASTER;
      filter = add_filter(filter_chain, cfFilterGhostscript,
                          &outformat, sizeof(outformat), "ghostscript");
      if (!filter)
        goto allocation_failed;
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterUniversal: Adding %s to chain", filter->name);

      outformat = CF_FILTER_OUT_FORMAT_PDF;
      filter = add_filter(filter_chain, cfFilterPWGToPDF,
                          &outformat, sizeof(outformat), "pwgtopdf");
      if (!filter)
        goto allocation_failed;
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterUniversal: Adding %s to chain", filter->name);
    }
#endif // HAVE_GHOSTSCRIPT
    else if (!strcasecmp(input, "application/vnd.cups-pdf-banner"))
    {
      const char *template_dir = universal_parameters ?
        universal_parameters->bannertopdf_template_dir : NULL;
      filter = add_filter(filter_chain, cfFilterBannerToPDF, template_dir,
                          template_dir ? strlen(template_dir) + 1 : 0,
                          "bannertopdf");
      if (!filter)
        goto allocation_failed;
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterUniversal: Adding %s to chain", filter->name);
    }
    else if (!strcasestr(input_type, "pdf"))
    {
      // Input format is not PDF and unknown -> Error
      ret = 1;
      goto out;
    }
  }
  if (strcasecmp(input_super, "image") ||
      (strcasecmp(output_type, "vnd.cups-raster") &&
       strcasecmp(output_type, "urf") && strcasecmp(output_type, "pwg-raster") &&
       strcasecmp(output_type, "PCLm")) ||
      !strcasecmp(input_type, "urf") ||
      !strcasecmp(input_type, "pwg-raster"))
  {
    int is_pdf_out = !strcasecmp(output_type, "pdf");
    bool print_as_image = (is_pdf_out &&
			   !(universal_parameters &&
			     universal_parameters->actual_output_type) &&
			   _cfFilterOptionsIsPrintAsImage(
			       (size_t)data->num_options, data->options,
			       data->job_attrs));

    if (!is_pdf_out || print_as_image)
    {
      if (strcasecmp(input_type, "vnd.cups-pdf") &&
	  (strcasecmp(input_super, "image") ||
	   !strcasecmp(input_type, "urf") ||
	   !strcasecmp(input_type, "pwg-raster")))
      {
	filter = add_filter(filter_chain, cfFilterPDFToPDF,
	                    NULL, 0, "pdftopdf");
	if (!filter)
	  goto allocation_failed;
	if (log) log(ld, CF_LOGLEVEL_DEBUG,
		     "cfFilterUniversal: Adding %s to chain", filter->name);
      }

      if (!is_pdf_out)
      {
      if (!strcasecmp(output_type, "vnd.cups-pdf-ocr"))
      {
#ifdef HAVE_GHOSTSCRIPT
	// Searchable PDF: OCR text layer on top of the (scanned) pages

	outformat = CF_FILTER_OUT_FORMAT_PDF_OCR;
	filter = add_filter(filter_chain, cfFilterGhostscript,
	                    &outformat, sizeof(outformat), "ghostscript");
	if (!filter)
	  goto allocation_failed;
	if (log) log(ld, CF_LOGLEVEL_DEBUG,
		     "cfFilterUniversal: Adding %s to chain", filter->name);
#else
	// Searchable PDF (OCR) requires Ghostscript -> Error
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterUniversal: Searchable PDF (OCR) requires Ghostscript.");
	ret = 1;
	if (inputfd >= 0)
	  close(inputfd);
	if (outputfd >= 0 && outputfd != inputfd)
	  close(outputfd);
	goto cleanup;
#endif // HAVE_GHOSTSCRIPT
      }
      else if (strcasecmp(output_type, "vnd.cups-pdf"))
      {
	if (!strcasecmp(output_type, "vnd.cups-raster") ||
	    !strcasecmp(output_type, "urf") ||
	    !strcasecmp(output_type, "pwg-raster") ||
	    !strcasecmp(output_type, "PCLm"))
	{
	  outformat = CF_FILTER_OUT_FORMAT_CUPS_RASTER;
	  if (!strcasecmp(output_type, "pwg-raster"))
	    outformat = CF_FILTER_OUT_FORMAT_PWG_RASTER;
	  else if (!strcasecmp(output_type, "urf"))
	    outformat = CF_FILTER_OUT_FORMAT_APPLE_RASTER;
	  else if (!strcasecmp(output_type, "PCLm"))
	    outformat = CF_FILTER_OUT_FORMAT_PCLM;
#  ifdef HAVE_GHOSTSCRIPT
	  filter = add_filter(filter_chain, cfFilterGhostscript,
	                      &outformat, sizeof(outformat), "ghostscript");
#  else
	  filter = add_filter(filter_chain, pdf_to_raster_filter,
	                      &outformat, sizeof(outformat), "pdftoraster");
#  endif // HAVE_GHOSTSCRIPT
	  if (!filter)
	    goto allocation_failed;
	  if (log) log(ld, CF_LOGLEVEL_DEBUG,
		       "cfFilterUniversal: Adding %s to chain",
		       filter->name);
#  ifndef HAVE_GHOSTSCRIPT
	  if (!strcasecmp(output_type, "PCLm"))
	  {

	    outformat = CF_FILTER_OUT_FORMAT_PCLM;
	    filter = add_filter(filter_chain, cfFilterPWGToPDF,
	                        &outformat, sizeof(outformat), "pwgtopclm");
	    if (!filter)
	      goto allocation_failed;
	    if (log) log(ld, CF_LOGLEVEL_DEBUG,
			 "cfFilterUniversal: Adding %s to chain", filter->name);
	  }
#  endif // !HAVE_GHOSTSCRIPT
	}
	else
	{
	  // Output format is not PDF and unknown -> Error
	  ret = 1;
	  goto out;
	}
      }
      }
    }
  }

 out:

  if (ret)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterUniversal: Unsupported combination of input and output formats: %s -> %s",
		 input, output);
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0 && outputfd != inputfd)
      close(outputfd);
  }
  else
    // Do the dirty work ...
    ret = cfFilterChain(inputfd, outputfd, inputseekable, data, filter_chain);

  goto cleanup;

 allocation_failed:
  if (log) log(ld, CF_LOGLEVEL_ERROR,
               "cfFilterUniversal: Unable to allocate filter chain");
  ret = 1;
  if (inputfd >= 0)
    close(inputfd);
  if (outputfd >= 0 && outputfd != inputfd)
    close(outputfd);

 cleanup:
  for (filter = (cf_filter_filter_in_chain_t *)cupsArrayGetFirst(filter_chain);
       filter; filter = next)
  {
    next = (cf_filter_filter_in_chain_t *)cupsArrayGetNext(filter_chain);
    free(filter->parameters);
    free(filter);
  }

  cupsArrayDelete(filter_chain);

  return ret;
}
