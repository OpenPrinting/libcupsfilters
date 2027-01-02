//
// PWG/Apple Raster to PDF filter function for libcupsfilters.
//
// Copyright 2010 by Neil 'Superna' Armstrong <superna9999@gmail.com>
// Copyright 2012 by Tobias Hoffmann
// Copyright 2014-2022 by Till Kamppeter
// Copyright 2017 by Sahil Arora
// Copyright 2024-2026 by Uddhav Phatak <uddhavphatak@gmail.com>
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <config.h>

#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <cups/cups.h>
#include <cups/raster.h>
#include <cupsfilters/filter.h>
#include <cupsfilters/colormanager.h>
#include <cupsfilters/image.h>
#include <cupsfilters/ipp.h>
#include <cupsfilters/libcups2-private.h>
#include <limits.h>

#include <arpa/inet.h>   // ntohl

#include <pdfio.h>
#include <pdfio-content.h>
#include "pdf-private.h"
#include <zlib.h>
#ifdef HAVE_LIBJPEG
#  include <jpeglib.h>
#  include <setjmp.h>
#endif

#ifdef USE_LCMS1
#include <lcms.h>
#define cmsColorSpaceSignature icColorSpaceSignature
#define cmsSetLogErrorHandler cmsSetErrorHandler
#define cmsSigXYZData icSigXYZData
#define cmsSigLuvData icSigLuvData
#define cmsSigLabData icSigLabData
#define cmsSigYCbCrData icSigYCbCrData
#define cmsSigYxyData icSigYxyData
#define cmsSigRgbData icSigRgbData
#define cmsSigHsvData icSigHsvData
#define cmsSigHlsData icSigHlsData
#define cmsSigCmyData icSigCmyData
#define cmsSig3colorData icSig3colorData
#define cmsSigGrayData icSigGrayData
#define cmsSigCmykData icSigCmykData
#define cmsSig4colorData icSig4colorData
#define cmsSig2colorData icSig2colorData
#define cmsSig5colorData icSig5colorData
#define cmsSig6colorData icSig6colorData
#define cmsSig7colorData icSig7colorData
#define cmsSig8colorData icSig8colorData
#define cmsSig9colorData icSig9colorData
#define cmsSig10colorData icSig10colorData
#define cmsSig11colorData icSig11colorData
#define cmsSig12colorData icSig12colorData
#define cmsSig13colorData icSig13colorData
#define cmsSig14colorData icSig14colorData
#define cmsSig15colorData icSig15colorData
#define cmsSaveProfileToMem _cmsSaveProfileToMem
#else
#include <lcms2.h>
#endif

#define DEFAULT_PDF_UNIT 72   // 1/72 inch

#define PRE_COMPRESS

// Compression method for providing data to PCLm Streams.
typedef enum compression_method_e	// @private@
{
  DCT_DECODE = 0,         // JPEG compression
  FLATE_DECODE,           // zlib compression
  RLE_DECODE              // Run Length Encoding compression
} compression_method_t;   // Compression method for providing data to PCLm Streams.

// Color conversion function
typedef unsigned char *(*convert_function)(unsigned char *src,
					   unsigned char *dst,
					   unsigned int pixels);	// @private@

// Bit conversion function
typedef unsigned char *(*bit_convert_function)(unsigned char *src,
					       unsigned char *dst,
					       unsigned int bytes);	// @private@

typedef struct pwgtopdf_doc_s                  // Document information @private@
{
  cmsHPROFILE          colorProfile;    // ICC Profile to be applied to PDF
  int                  cm_disabled;        // Flag raised if color management is disabled
  convert_function     conversion_function;    // Raster color conversion function
  bit_convert_function bit_function;           // Raster bit function
  pdfio_obj_t          *icc_stream_obj;        // Cached ICC profile stream object
  pdfio_obj_t          *srgb_stream_obj;       // Cached sRGB ICC profile stream object
  cf_logfunc_t         logfunc;                // Logging function, NULL for no logging
  void                 *logdata;               // User data for logging function, can be NULL
  cf_filter_iscanceledfunc_t iscanceledfunc;   // Function returning 1 when job is canceled, NULL for not supporting stop on cancel
  void                 *iscanceleddata;        // User data for is-canceled function, can be NULL
} pwgtopdf_doc_t;			// @private@

struct pdf_info				// PDF info structure @private@
{
    pdfio_file_t *pdf;                // PDF file
    pdfio_dict_t *page_dict;          // Page dictionary for the current page
    pdfio_obj_t *page;                // Page object for the current page
    pdfio_stream_t *page_stream;      // Page content stream for the current page
    char *temp_filename;              // Temporary filename for the PDF file
    int outputfd;                     // Output file descriptor for streamed PDF

    unsigned pagecount;               // Number of pages in the PDF
    unsigned width;                   // Width of the page in pixels
    unsigned height;                  // Height of the page in pixels
    unsigned line_bytes;              // Number of bytes per line
    unsigned bpp;                     // Bits per pixel
    unsigned bpc;                     // Bits per component

    unsigned 		pclm_num_strips;              // Number of strips in the PCLm raster data
    unsigned 		pclm_strip_height_preferred;  // Preferred strip height for PCLm raster data
    
    unsigned 		*pclm_strip_height;       // Array of strip heights for PCLm raster data
    size_t 		pclm_strip_height_size;     // Size of the pclm_strip_height array

    unsigned 		*pclm_strip_height_supported;   // Array of supported strip heights for PCLm raster data
    size_t 		pclm_strip_height_supported_size;   // Size of the pclm_strip_height_supported array

    compression_method_t *pclm_compression_method_preferred;    // Array of preferred compression methods for PCLm raster data
    size_t 		 pclm_compression_method_preferred_size;        // Size of the pclm_compression_method_preferred array

    char 		**pclm_source_resolution_supported;         // Array of supported source resolutions for PCLm raster data
    size_t 		pclm_source_resolution_supported_size;    // Size of the pclm_source_resolution_supported array

    char 		*pclm_source_resolution_default;    // Default source resolution for PCLm raster data
    char 		*pclm_raster_back_side;         // Raster back side for PCLm raster data

    char 		**pclm_strip_data;        // Array of strip data for PCLm raster data
    size_t 		*pclm_strip_data_size;  // Array of sizes for each strip data in pclm_strip_data

    char 		*render_intent;       // Rendering intent for the PDF
    cups_cspace_t 	color_space;  // Color space for the PDF

    char 		*page_data;   // Page data for the current page
    size_t 		page_data_size;   // Size of the page data for the current page
    double page_width;        // Width of the page in points
    double page_height;     // Height of the page in points
    cf_filter_out_format_t outformat;     // Output format for the PDF
    int cross_feed_transform; // PWG CrossFeedTransform (-1 flips horizontally)
    int feed_transform;       // PWG FeedTransform (-1 flips vertically)
};

//
// 'init_pdf_info()' - initialise pwgtopdf conversion doc
//
// @private@
//

void 
init_pdf_info(struct pdf_info *info)  // initialise pwgtopdf conversion doc
{
  info->pdf = NULL;
  info->temp_filename = NULL;
  info->outputfd = -1;

  info->pagecount = 0;
  info->width = 0;
  info->height = 0;
  info->line_bytes = 0;
  info->bpp = 0;
  info->bpc = 0;

  info->pclm_num_strips = 0;
  info->pclm_strip_height_preferred = 16;

  info->pclm_strip_height = (unsigned*) malloc(2000 * sizeof(unsigned));
  info->pclm_strip_height_size = 0;

  info->pclm_strip_height_supported = (unsigned*) malloc(2000 * sizeof(unsigned));
  info->pclm_strip_height_supported[0] = 1;
  info->pclm_strip_height_supported[1] = 16;
  info->pclm_strip_height_supported_size = 2;

  info->pclm_compression_method_preferred = (compression_method_t*) malloc(2000 * sizeof(compression_method_t));
  info->pclm_compression_method_preferred[0] = 0;
  info->pclm_compression_method_preferred_size = 1;
 
  info->pclm_source_resolution_supported = NULL;
  info->pclm_source_resolution_supported_size = 0;

  info->pclm_source_resolution_default = strdup("");
  info->pclm_raster_back_side = strdup("");
  info->render_intent = strdup("");
  
  info->pclm_strip_data = (char**) calloc(2000, sizeof(char*));
  info->pclm_strip_data_size = (size_t *) calloc(2000, sizeof(size_t));

  info->page_dict = NULL;
  info->page = NULL;
  info->page_data = strdup("");
  info->page_data_size = 0;
  info->color_space = CUPS_CSPACE_K;
  info->page_width = 0.0;
  info->page_height = 0.0;
  info->outformat = CF_FILTER_OUT_FORMAT_PDF;
  info->cross_feed_transform = 1;
  info->feed_transform = 1;
}

typedef void (*pdf_convert_function)(struct pdf_info *info,
				     pwgtopdf_doc_t *doc);	// PDF color conversion function @private@

//
// 'free_pdf_info()' - Freeing the dynamically allocated memory
//
// @private@
//

void
free_pdf_info(struct pdf_info *info)	// I - PDF info structure to free
{
  if (info->pclm_strip_height)
  {
    free(info->pclm_strip_height);
    info->pclm_strip_height = NULL;
  }

  if (info->pclm_strip_height_supported)
  {
    free(info->pclm_strip_height_supported);
    info->pclm_strip_height_supported = NULL;
  }

  if (info->pclm_compression_method_preferred)
  {
    free(info->pclm_compression_method_preferred);
    info->pclm_compression_method_preferred = NULL;
  }

  // Free dynamically allocated strings
  if (info->pclm_source_resolution_default)
  {
    free(info->pclm_source_resolution_default);
    info->pclm_source_resolution_default = NULL;
  }

  if (info->pclm_raster_back_side)
  {
    free(info->pclm_raster_back_side);
    info->pclm_raster_back_side = NULL;
  }

  if (info->render_intent)
  {
    free(info->render_intent);
    info->render_intent = NULL;
  }

  if (info->pclm_source_resolution_supported)
  {
    for (size_t i = 0; i < info->pclm_source_resolution_supported_size; i ++)
      free(info->pclm_source_resolution_supported[i]);
    free(info->pclm_source_resolution_supported);
    info->pclm_source_resolution_supported = NULL;
    info->pclm_source_resolution_supported_size = 0;
  }

  if (info->pclm_strip_data)
  {
    for (size_t i = 0; i < info->pclm_num_strips; i ++)
      free(info->pclm_strip_data[i]);
    free(info->pclm_strip_data);
    info->pclm_strip_data = NULL;
    info->pclm_num_strips = 0;
  }

  if (info->pclm_strip_data_size)
  {
    free(info->pclm_strip_data_size);
    info->pclm_strip_data_size = NULL;
  }

  if (info->page_data)
  {
    free(info->page_data);
    info->page_data = NULL;
  }
}

//
// Bit conversion functions
//

static unsigned char*			  // O - output string of pixels
invert_bits(unsigned char *src,		// I - source chars	
	    unsigned char *dst,		// O - destination chars
	    unsigned int bytes)	// I - bytes
{ 
  unsigned int i;

  // Invert black to grayscale...
  for (i = bytes, dst = src; i > 0; i --, dst ++)
    *dst = ~*dst;

  return (dst);
}	


static unsigned char*			  // O - Output string of bits
no_bit_conversion(unsigned char *src,	// I - Source chars
		  unsigned char *dst,	// O - destination chars
		  unsigned int bytes)	// I - bytes
{
  return (src);
}



//
// Color conversion functions
//

static unsigned char*			
rgb_to_cmyk(unsigned char *src,
	    unsigned char *dst,
	    unsigned int pixels)
{
  cfImageRGBToCMYK(src, dst, pixels);
  return (dst);
}


static unsigned char*
white_to_cmyk(unsigned char *src,
	      unsigned char *dst,
	      unsigned int pixels)
{
  cfImageWhiteToCMYK(src, dst, pixels);
  return (dst);
}

static unsigned char*
cmyk_to_rgb(unsigned char *src,
	    unsigned char *dst,
	    unsigned int pixels)
{
  cfImageCMYKToRGB(src, dst, pixels);
  return (dst);
}


static unsigned char*
white_to_rgb(unsigned char *src,
	     unsigned char *dst,
	     unsigned int pixels)
{
  cfImageWhiteToRGB(src, dst, pixels);
  return (dst);
}


static unsigned char*
rgb_to_white(unsigned char *src,
	     unsigned char *dst,
	     unsigned int pixels)
{
  cfImageRGBToWhite(src, dst, pixels);
  return (dst);
}


static unsigned char*
cmyk_to_white(unsigned char *src,
	      unsigned char *dst,
	      unsigned int pixels)
{
  cfImageCMYKToWhite(src, dst, pixels);
  return (dst);
}


static unsigned char*
no_color_conversion(unsigned char *src,
		    unsigned char *dst,
		    unsigned int pixels)
{
  return (src);
}

//
// 'split_strings()' - Split a string to a vector of strings given some
//                     delimiters
//
// @private@
//

char**                                // O - std::vector of std::string after splitting
    split_strings(const char *str,      // I - input string to be split
	      const char *delimiters,         // I - string containing delimiters
	      size_t *count)                  // I - number of strings after splitting
{
  *count = 0;
  if (!str || *str == '\0') 
    return NULL;

  // Use comma as default delimiter if not specified
  if (!delimiters || *delimiters == '\0') delimiters = ",";

  char **result = NULL;
  char **tmp_result = NULL;
  char *current = NULL;
  char *tmp_current = NULL;
  size_t current_len = 0;
  size_t max_tokens = 0;
  bool in_token = false;

  while (*str) 
  {
    if (strchr(delimiters, *str)) 
    {
      if (in_token) 
      {
        tmp_current = realloc(current, current_len + 1);
        if (!tmp_current) goto cleanup;
        current = tmp_current;
       	current[current_len] = '\0';
      
        if (*count >= max_tokens) 
	{
      	  max_tokens = (*count == 0) ? 4 : max_tokens * 2;
	  tmp_result = realloc(result, max_tokens * sizeof(char *));
          if (!tmp_result) goto cleanup;
          result = tmp_result;
       	}
       	result[(*count)++] = current;
 
        current = NULL;
        current_len = 0;
        in_token = false;
      }
    } 
    else 
    {
      if (!in_token) 
	in_token = true;
      tmp_current = realloc(current, current_len + 1);
      if (!tmp_current) goto cleanup;
      current = tmp_current;
      current[current_len++] = *str;
    }
    str++;
  }

  if (in_token) 
  {
    tmp_current = realloc(current, current_len + 1);
    if (!tmp_current) goto cleanup;
    current = tmp_current;
    current[current_len] = '\0';

    if (*count >= max_tokens) 
    {
      tmp_result = realloc(result, (*count + 1) * sizeof(char *));
      if (!tmp_result) goto cleanup;
      result = tmp_result;
    }
    result[(*count)++] = current;
  } 
  else 
  {
    free(current);
  }

  tmp_result = realloc(result, *count * sizeof(char *));
  if (tmp_result || *count == 0) result = tmp_result;
  
  return result;

cleanup:
  // If any memory allocation fails, safely free everything to prevent leaks
  if (current) free(current);
  if (result) {
    for (size_t i = 0; i < *count; i++) {
      free(result[i]);
    }
    free(result);
  }
  *count = 0;
  return NULL;
}

//
// 'num_digits()' - Calculates the number of digits in an integer
//
// O - number of digits in the input integer
// I - the integer whose digits needs to be calculated
//

static int
num_digits(int n)
{
  if (n == 0)
    return (1);
  int digits = 0;
  while (n)
  {
    ++digits;
    n /= 10;
  }
  return (digits);
}


//
// 'int_to_fwstring()' - Convert a number to fixed width string by padding
//                       with zeroes
//
// @private@
//

char*                       // O - converted string
int_to_fwstring(int n,      // I - the integee which needs to be converted to string
		int width)              // I - width of string required
{
  int num_zeroes = width - num_digits(n);
  if (num_zeroes < 0)
    num_zeroes = 0;

  int str_size = num_zeroes + num_digits(n) + 1;
  char *result = (char *)malloc(str_size * sizeof(char));
  if (!result) {
    return NULL; // Handle memory allocation failure
  }

  memset(result, '0', num_zeroes);
  snprintf(result + num_zeroes, str_size - num_zeroes, "%d", n);
  return result;
}

//
//
// 'pwgtopdf_write_all()' - Write a complete buffer to a file descriptor.
//

static int
pwgtopdf_write_all(int        fd,
                   const void *buffer,
                   size_t     length)
{
  const char *ptr = (const char *)buffer;
  ssize_t    bytes;

  while (length > 0)
  {
    bytes = write(fd, ptr, length);
    if (bytes < 0 && errno == EINTR)
      continue;
    if (bytes <= 0)
    {
      if (bytes == 0)
        errno = EIO;
      return (-1);
    }

    ptr += bytes;
    length -= (size_t)bytes;
  }

  return (0);
}


//
// 'pwgtopdf_output_cb()' - Stream PDFio output to outputfd.
//

static ssize_t
pwgtopdf_output_cb(void       *ctx,
                   const void *data,
                   size_t     datalen)
{
  int *fd = (int *)ctx;

  if (!fd || *fd < 0 || pwgtopdf_write_all(*fd, data, datalen) < 0)
    return (-1);

  return ((ssize_t)datalen);
}


//
// 'create_pdf_file()' - create PDF/PCLm output file or stream.
//

static int
create_pdf_file(struct pdf_info *info,
                cf_filter_out_format_t outformat,
                int outputfd)
{
  info->pdf = NULL;
  info->outformat = outformat;

  if (outformat == CF_FILTER_OUT_FORMAT_PCLM)
  {
    char tmp_filename[1024];
    int tmp_fd = cupsCreateTempFd(NULL, NULL, tmp_filename,
                                  sizeof(tmp_filename));
    if (tmp_fd < 0)
      return 1;
    close(tmp_fd);

    info->pdf = pdfioFileCreate(tmp_filename, "PCLm-1.0", NULL, NULL,
                                NULL, NULL);
    if (!info->pdf)
    {
      unlink(tmp_filename);
      return 1;
    }

    info->temp_filename = strdup(tmp_filename);
    if (!info->temp_filename)
    {
      pdfioFileClose(info->pdf);
      info->pdf = NULL;
      unlink(tmp_filename);
      return 1;
    }
  }
  else
  {
    info->outputfd = outputfd;
    // Emit PDF 1.7 so PDFio writes a plain xref table rather than an XRef stream
    info->pdf = pdfioFileCreateOutput(pwgtopdf_output_cb, &info->outputfd,
                                      "1.7", NULL, NULL, NULL, NULL);
    if (!info->pdf)
    {
      info->outputfd = -1;
      return 1;
    }
  }

  return 0;
}

static pdfio_rect_t
make_real_box(double x1,
	      double y1,
	      double x2,
	      double y2)
{
  pdfio_rect_t rect = { x1, y1, x2, y2 };
 
  return rect; 
}

static pdfio_rect_t
make_integer_box(int x1,
	      int y1,
	      int x2,
	      int y2)
{
  pdfio_rect_t rect = { x1, y1, x2, y2 };
 
  return rect; 
}

//
// PDF color conversion functons...
//

static void
modify_pdf_color(struct pdf_info *info,
		 int bpp,
		 int bpc,
		 convert_function fn,
		 pwgtopdf_doc_t *doc)
{
  unsigned long long out_bytes =
    ((unsigned long long)info->width * (unsigned)bpp + 7) / 8;

  if (out_bytes == 0 || out_bytes > UINT_MAX)
    info->line_bytes = 0;
  else
    info->line_bytes = (unsigned)out_bytes;
  info->bpp = bpp;
  info->bpc = bpc;
  doc->conversion_function = fn;
}


static void
convert_pdf_no_conversion(struct pdf_info *info,
			  pwgtopdf_doc_t *doc)
{
  doc->conversion_function = no_color_conversion;
  doc->bit_function = no_bit_conversion;
}


static void
convert_pdf_cmyk_8_to_white_8(struct pdf_info *info,
			      pwgtopdf_doc_t *doc)
{
  modify_pdf_color(info, 8, 8, cmyk_to_white, doc);
  doc->bit_function = no_bit_conversion;
}


static void
convert_pdf_rgb_8_to_white_8(struct pdf_info *info,
			     pwgtopdf_doc_t *doc)
{
  modify_pdf_color(info, 8, 8, rgb_to_white, doc);
  doc->bit_function = no_bit_conversion;
}


static void
convert_pdf_cmyk_8_to_rgb_8(struct pdf_info *info,
			    pwgtopdf_doc_t *doc)
{
  modify_pdf_color(info, 24, 8, cmyk_to_rgb, doc);
  doc->bit_function = no_bit_conversion;
}


static void
convert_pdf_white_8_to_rgb_8(struct pdf_info *info,
			     pwgtopdf_doc_t *doc)
{
  modify_pdf_color(info, 24, 8, white_to_rgb, doc);
  doc->bit_function = invert_bits;
}


static void
convert_pdf_rgb_8_to_cmyk_8(struct pdf_info *info,
			    pwgtopdf_doc_t *doc)
{
  modify_pdf_color(info, 32, 8, rgb_to_cmyk, doc);
  doc->bit_function = no_bit_conversion;
}


static void
convert_pdf_white_8_to_cmyk_8(struct pdf_info *info,
			      pwgtopdf_doc_t *doc)
{
  modify_pdf_color(info, 32, 8, white_to_cmyk, doc);
  doc->bit_function = invert_bits;
}


static void
convert_pdf_invert_colors(struct pdf_info *info,
			  pwgtopdf_doc_t *doc)
{
  doc->conversion_function = no_color_conversion;
  doc->bit_function = invert_bits;
}

//
// Create an '/ICCBased' array and embed a previously 
// set ICC Profile in the PDF
//

static pdfio_obj_t *
embed_icc_profile_handle(pdfio_file_t  *pdf,
                         cmsHPROFILE   profile,
                         cf_logfunc_t  logfunc,
                         void          *logdata)
{
  pdfio_dict_t *stream_dict = NULL;
  pdfio_obj_t *stream_obj = NULL;
  pdfio_stream_t *stream = NULL;
  int n_components = 0;
  const char *alternate_cs = NULL;
  unsigned char *buff = NULL;
#ifdef USE_LCMS1
  size_t profile_size = 0;
#else
  unsigned int profile_size = 0;
#endif

  if (!pdf || !profile)
    return NULL;

  // Get color space information
  cmsColorSpaceSignature css = cmsGetColorSpace(profile);
  switch (css)
  {
    case cmsSigGrayData:
      n_components = 1;
      alternate_cs = "DeviceGray";
      break;
    case cmsSigRgbData:
      n_components = 3;
      alternate_cs = "DeviceRGB";
      break;
    case cmsSigCmykData:
      n_components = 4;
      alternate_cs = "DeviceCMYK";
      break;
    default:
      if (logfunc)
        logfunc(logdata, CF_LOGLEVEL_DEBUG,
                "Failed to embed ICC Profile: Unsupported colorspace");
      return NULL;
  }

  // Get profile data
  if (!cmsSaveProfileToMem(profile, NULL, &profile_size) || profile_size == 0)
  {
    if (logfunc)
      logfunc(logdata, CF_LOGLEVEL_DEBUG,
              "Failed to embed ICC Profile: Unable to determine profile size");
    return NULL;
  }

  buff = (unsigned char *)calloc(profile_size, sizeof(unsigned char));
  if (!buff)
    return NULL;

  if (!cmsSaveProfileToMem(profile, buff, &profile_size))
  {
    free(buff);
    return NULL;
  }

  // Create stream dictionary (/N must be a PDF integer, /Filter matches stream)
  stream_dict = pdfioDictCreate(pdf);
  if (!stream_dict ||
      !pdfioDictSetName(stream_dict, "Alternate", alternate_cs) ||
      !pdfioDictSetNumber(stream_dict, "N", n_components) ||
      !pdfioDictSetName(stream_dict, "Filter", "FlateDecode"))
  {
    free(buff);
    return NULL;
  }

  stream_obj = pdfioFileCreateObj(pdf, stream_dict);
  if (!stream_obj)
  {
    free(buff);
    return NULL;
  }

  stream = pdfioObjCreateStream(stream_obj, PDFIO_FILTER_FLATE);
  if (!stream)
  {
    free(buff);
    pdfioObjClose(stream_obj);
    return NULL;
  }

  bool write_ok = pdfioStreamWrite(stream, buff, profile_size);
  free(buff);
  if (!pdfioStreamClose(stream) || !write_ok)
    return NULL;

  if (logfunc)
    logfunc(logdata, CF_LOGLEVEL_DEBUG, "ICC Profile embedded in PDF");

  return stream_obj;
}

static pdfio_array_t *
embed_icc_profile(pdfio_file_t *pdf, pwgtopdf_doc_t *doc)
{
  if (!doc || !doc->colorProfile)
    return NULL;

  if (doc->icc_stream_obj == NULL)
    doc->icc_stream_obj = embed_icc_profile_handle(pdf, doc->colorProfile,
                                                   doc->logfunc, doc->logdata);
  if (!doc->icc_stream_obj)
    return NULL;

  return pdfioArrayCreateColorFromICCObj(pdf, doc->icc_stream_obj);
}

static pdfio_array_t *
embed_srgb_profile(pdfio_file_t *pdf,
                   pwgtopdf_doc_t *doc)
{
  if (!doc)
    return NULL;

  if (doc->srgb_stream_obj == NULL)
  {
    // Create a temporary sRGB profile without mutating doc->colorProfile
    cmsHPROFILE srgb_profile = cmsCreate_sRGBProfile();
    if (!srgb_profile)
      return NULL;

    doc->srgb_stream_obj = embed_icc_profile_handle(pdf, srgb_profile,
                                                    doc->logfunc, doc->logdata);
    cmsCloseProfile(srgb_profile);
  }

  if (!doc->srgb_stream_obj)
    return NULL;

  return pdfioArrayCreateColorFromICCObj(pdf, doc->srgb_stream_obj);
}

//
// Calibration function for non-Lab PDF color spaces
// Requires white point data, and if available, gamma or matrix numbers.
//
// Output:
//   [/'color_space'
//      << /Gamma ['gamma[0]'...'gamma[n]']
//         /WhitePoint ['wp[0]' 'wp[1]' 'wp[2]']
//         /Matrix ['matrix[0]'...'matrix[n*n]']
//      >>
//   ]
//

static pdfio_array_t*
get_calibration_array(pdfio_file_t *pdf,
		      const char *color_space,
                      double wp[],
                      double gamma[],
                      double matrix[],
                      double bp[],
		      pwgtopdf_doc_t *doc)
{ 
  if ((!strcmp("/CalGray", color_space) && matrix != NULL) || 
      wp == NULL)
    return NULL;

  pdfio_array_t *calArray = pdfioArrayCreate(pdf);
  pdfio_dict_t *calDict = pdfioDictCreate(pdf);
  pdfioArrayAppendName(calArray, color_space);

  // WhitePoint
  pdfio_array_t *whitepoint_array = pdfioArrayCreate(pdf);
  pdfioArrayAppendNumber(whitepoint_array, wp[0]);
  pdfioArrayAppendNumber(whitepoint_array, wp[1]);
  pdfioArrayAppendNumber(whitepoint_array, wp[2]);
  pdfioDictSetArray(calDict, "WhitePoint", whitepoint_array);

  if (doc->logfunc)
    doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
		 "cfFilterPWGToPDF: Calibration color space is %s", color_space);
  // Gamma 
  if (!strcmp("CalGray", color_space) && gamma != NULL)
  {
    pdfioDictSetNumber(calDict, "Gamma", gamma[0]);
  }
  else if (!strcmp("CalRGB", color_space) && gamma != NULL) 
  {
    pdfio_array_t *gamma_array = pdfioArrayCreate(pdf);
    if (gamma_array)
    {
      pdfioArrayAppendNumber(gamma_array, gamma[0]);
      pdfioArrayAppendNumber(gamma_array, gamma[1]);
      pdfioArrayAppendNumber(gamma_array, gamma[2]);
      pdfioDictSetArray(calDict, "Gamma", gamma_array);
    }
  }

  // BlackPoint

  if (bp != NULL)
  {
    pdfio_array_t *bp_array = pdfioArrayCreate(pdf);
    if (bp_array)
    {
      pdfioArrayAppendNumber(bp_array, bp[0]);
      pdfioArrayAppendNumber(bp_array, bp[1]);
      pdfioArrayAppendNumber(bp_array, bp[2]);
      pdfioDictSetArray(calDict, "BlackPoint", bp_array);
    }
  }

  // Matrix
  if (strcmp(color_space, "CalRGB") == 0 && matrix != NULL)
  {
    pdfio_array_t *matrix_array = pdfioArrayCreate(pdf);
    if (matrix_array)
    {
      for (int i = 0; i < 9; i++)
      {
        pdfioArrayAppendNumber(matrix_array, matrix[i]);
      }
      pdfioDictSetArray(calDict, "Matrix", matrix_array);
    }
  }

  pdfioArrayAppendDict(calArray, calDict);
  return calArray;
}

static pdfio_array_t*
get_cal_rgb_array(pdfio_file_t *pdf,
		  double wp[3],
		  double gamma[3],
		  double matrix[9],
		  double bp[3],
		  pwgtopdf_doc_t *doc)
{
  pdfio_array_t *ret = get_calibration_array(pdf, "CalRGB", wp, gamma, matrix, bp, doc);
  return ret;
}

static pdfio_array_t*
get_cal_gray_array(pdfio_file_t *pdf,
		   double wp[3],
		   double gamma[1],
		   double bp[3],
		   pwgtopdf_doc_t *doc)
{
  pdfio_array_t *ret = get_calibration_array(pdf, "CalGray", wp, gamma, 0, bp, doc);
  return ret;
}

//
// 'make_pclm_strips()' - Return an std::vector of QPDFObjectHandle, each
//                        containing the stream data of the various strips
//                        which make up a PCLm page.
//

//
// 'encode_rle_strip()' - PackBits-encode a strip for PDF /RunLengthDecode.
//

static int
encode_rle_strip(const unsigned char *src,
		 size_t len,
		 unsigned char **out_buf,
		 size_t *out_len)
{
  // Worst case: alternating 1-byte literal + 2-byte run (3 bytes -> 4 bytes),
  // plus trailing EOD (0x80).
  if (len > SIZE_MAX - (len / 2) - 2)
    return (-1);
  size_t max_len = len + (len / 2) + 2;
  unsigned char *dst = (unsigned char *)malloc(max_len);
  size_t pos = 0;
  size_t i = 0;

  if (!dst)
    return (-1);

  while (i < len)
  {
    // Check for a run of >= 2 identical bytes
    size_t run = 1;
    while (i + run < len && run < 128 && src[i + run] == src[i])
      run ++;

    if (run >= 2)
    {
      dst[pos ++] = (unsigned char)(257 - run);
      dst[pos ++] = src[i];
      i += run;
    }
    else
    {
      // Literal sequence of up to 128 bytes (stop before a run of >= 2)
      size_t lit_start = i;
      size_t lit_len = 0;
      while (i < len && lit_len < 128)
      {
	if (i + 1 < len && src[i] == src[i + 1])
	  break;
	i ++;
	lit_len ++;
      }
      if (lit_len == 0)
	continue;
      dst[pos ++] = (unsigned char)(lit_len - 1);
      memcpy(dst + pos, src + lit_start, lit_len);
      pos += lit_len;
    }
  }

  dst[pos ++] = 128; // EOD marker
  *out_buf = dst;
  *out_len = pos;
  return (0);
}

#ifdef HAVE_LIBJPEG
//
// 'dct_error_exit()' - Handle fatal libjpeg errors without terminating.
//

typedef struct dct_error_mgr_s
{
  struct jpeg_error_mgr pub;
  jmp_buf setjmp_buffer;
} dct_error_mgr_t;

static void
dct_error_exit(j_common_ptr cinfo)
{
  dct_error_mgr_t *err = (dct_error_mgr_t *)cinfo->err;
  longjmp(err->setjmp_buffer, 1);
}

//
// 'encode_dct_strip()' - JPEG-encode an 8-bit Gray/RGB strip for /DCTDecode.
//

static int
encode_dct_strip(const unsigned char *src,
		 unsigned width,
		 unsigned height,
		 int components,
		 unsigned char **out_buf,
		 unsigned long *out_len)
{
  struct jpeg_compress_struct cinfo;
  dct_error_mgr_t jerr;
  size_t row_stride;

  if (!src || width == 0 || height == 0 || (components != 1 && components != 3))
    return (-1);

  *out_buf = NULL;
  *out_len = 0;

  cinfo.err = jpeg_std_error(&jerr.pub);
  jerr.pub.error_exit = dct_error_exit;
  if (setjmp(jerr.setjmp_buffer))
  {
    jpeg_destroy_compress(&cinfo);
    free(*out_buf);
    *out_buf = NULL;
    *out_len = 0;
    return (-1);
  }

  jpeg_create_compress(&cinfo);
  jpeg_mem_dest(&cinfo, out_buf, out_len);

  cinfo.image_width = width;
  cinfo.image_height = height;
  cinfo.input_components = components;
  cinfo.in_color_space = (components == 3) ? JCS_RGB : JCS_GRAYSCALE;

  jpeg_set_defaults(&cinfo);
  jpeg_set_quality(&cinfo, 90, TRUE);
  jpeg_start_compress(&cinfo, TRUE);

  row_stride = (size_t)width * (size_t)components;
  while (cinfo.next_scanline < cinfo.image_height)
  {
    JSAMPROW row_ptr = (JSAMPROW)(uintptr_t)(src + (size_t)cinfo.next_scanline * row_stride);
    jpeg_write_scanlines(&cinfo, &row_ptr, 1);
  }

  jpeg_finish_compress(&cinfo);
  jpeg_destroy_compress(&cinfo);
  return (0);
}
#endif // HAVE_LIBJPEG

static pdfio_obj_t**                    // O - Array of PDFio strip objects
make_pclm_strips(pdfio_file_t *pdf,     // I - PDFio file object
		 unsigned num_strips,               // I - number of strips per page
		 char **strip_data,                 // I - array of strip buffers
		 size_t *strip_data_size,           // I - array of sizes for each strip data in strip_data
		 compression_method_t *compression_methods, // I - array of preferred compression methods
		 size_t num_compression_methods,    // I - number of preferred compression methods
		 unsigned width, unsigned *strip_height,    // I - strip width and height
		 cups_cspace_t cs,                          // I - color space
		 unsigned bpc,                              // I - bits per component
		 pwgtopdf_doc_t *doc)                       // I - document information
{
  pdfio_obj_t **strips = (pdfio_obj_t **)calloc(num_strips, sizeof(pdfio_obj_t *));
  if (!strips)
    return (NULL);

  // Determine color space
  const char *color_space;
  switch (cs) 
  {
    case CUPS_CSPACE_K:
    case CUPS_CSPACE_SW:
      color_space = "DeviceGray";
      break;
    case CUPS_CSPACE_RGB:
    case CUPS_CSPACE_SRGB:
    case CUPS_CSPACE_ADOBERGB:
      color_space = "DeviceRGB";
      break;
    default:
      if (doc->logfunc) doc->logfunc(doc->logdata, 1, 
		     		     "Unsupported color space");
      free(strips);
     return NULL;
  }

  //
  // We deliver already compressed content (instead of letting QPDFWriter
  // do it) to avoid using excessive memory. For that we first get preferred
  // compression method to pre-compress content for strip streams.
  //
  // Use the compression method with highest priority of the available methods
  // __________________
  // Priority | Method
  // ------------------
  // 0        | DCT
  // 1        | FLATE
  // 2        | RLE
  // ------------------
  //

  compression_method_t compression = num_compression_methods > 0 ? compression_methods[0] : FLATE_DECODE;
  for (size_t i = 1; i < num_compression_methods; i++) {
        if (compression_methods[i] > compression) {
            compression = compression_methods[i];
        }
    }


  // DCTDecode only supports 8-bit Grayscale/RGB; fall back to Flate otherwise.
  if (compression == DCT_DECODE)
  {
#ifndef HAVE_LIBJPEG
    compression = FLATE_DECODE;
#else
    if (bpc != 8)
      compression = FLATE_DECODE;
#endif
  }

  for (size_t i = 0; i < num_strips; i ++)
  {
    pdfio_dict_t *dict = pdfioDictCreate(pdf);
    pdfioDictSetName(dict, "Type", "XObject");
    pdfioDictSetName(dict, "Subtype", "Image");
    pdfioDictSetNumber(dict, "Width", width);
    pdfioDictSetNumber(dict, "Height", strip_height[i]);
    pdfioDictSetName(dict, "ColorSpace", color_space);
    pdfioDictSetNumber(dict, "BitsPerComponent", bpc);

    pdfio_obj_t *ret = NULL;
    pdfio_stream_t *stream = NULL;
    bool write_ok = false;

    if (compression == FLATE_DECODE)
    {
      pdfioDictSetName(dict, "Filter", "FlateDecode");
      ret = pdfioFileCreateObj(pdf, dict);
      if (ret)
        stream = pdfioObjCreateStream(ret, PDFIO_FILTER_FLATE);
      if (stream)
      {
        write_ok = pdfioStreamWrite(stream, strip_data[i], strip_data_size[i]);
        if (!pdfioStreamClose(stream))
          write_ok = false;
      }
    }
    else if (compression == RLE_DECODE)
    {
      unsigned char *rle_buf = NULL;
      size_t rle_len = 0;

      if (encode_rle_strip((const unsigned char *)strip_data[i],
                           strip_data_size[i], &rle_buf, &rle_len) == 0)
      {
        pdfioDictSetName(dict, "Filter", "RunLengthDecode");
        ret = pdfioFileCreateObj(pdf, dict);
        if (ret)
          stream = pdfioObjCreateStream(ret, PDFIO_FILTER_NONE);
        if (stream)
        {
          write_ok = pdfioStreamWrite(stream, rle_buf, rle_len);
          if (!pdfioStreamClose(stream))
            write_ok = false;
        }
        free(rle_buf);
      }
    }
#ifdef HAVE_LIBJPEG
    else if (compression == DCT_DECODE)
    {
      unsigned char *dct_buf = NULL;
      unsigned long dct_len = 0;
      int components = (strcmp(color_space, "DeviceRGB") == 0) ? 3 : 1;

      if (encode_dct_strip((const unsigned char *)strip_data[i],
                           width, strip_height[i], components,
                           &dct_buf, &dct_len) == 0)
      {
        pdfioDictSetName(dict, "Filter", "DCTDecode");
        ret = pdfioFileCreateObj(pdf, dict);
        if (ret)
          stream = pdfioObjCreateStream(ret, PDFIO_FILTER_NONE);
        if (stream)
        {
          write_ok = pdfioStreamWrite(stream, dct_buf, (size_t)dct_len);
          if (!pdfioStreamClose(stream))
            write_ok = false;
        }
        free(dct_buf);
      }
    }
#endif // HAVE_LIBJPEG

    if (ret != NULL && write_ok)
      strips[i] = ret;
    else
    {
      if (doc->logfunc)
        doc->logfunc(doc->logdata, CF_LOGLEVEL_ERROR,
                     "cfFilterPWGToPDF: Failed to encode/write PCLm strip %zu", i);
      free(strips);
      return (NULL);
    }
  }
  return strips;
}


static int
set_device_colorspace(pdfio_dict_t   *image_dict,
                      cups_cspace_t  cs,
                      pwgtopdf_doc_t *doc)
{
  switch (cs)
  {
    case CUPS_CSPACE_K:
    case CUPS_CSPACE_SW:
      pdfioDictSetName(image_dict, "ColorSpace", "DeviceGray");
      return 0;
    case CUPS_CSPACE_RGB:
    case CUPS_CSPACE_SRGB:
    case CUPS_CSPACE_ADOBERGB:
      pdfioDictSetName(image_dict, "ColorSpace", "DeviceRGB");
      return 0;
    case CUPS_CSPACE_DEVICE1:
    case CUPS_CSPACE_DEVICE2:
    case CUPS_CSPACE_DEVICE3:
    case CUPS_CSPACE_DEVICE4:
    case CUPS_CSPACE_DEVICE5:
    case CUPS_CSPACE_DEVICE6:
    case CUPS_CSPACE_DEVICE7:
    case CUPS_CSPACE_DEVICE8:
    case CUPS_CSPACE_DEVICE9:
    case CUPS_CSPACE_DEVICEA:
    case CUPS_CSPACE_DEVICEB:
    case CUPS_CSPACE_DEVICEC:
    case CUPS_CSPACE_DEVICED:
    case CUPS_CSPACE_DEVICEE:
    case CUPS_CSPACE_DEVICEF:
    case CUPS_CSPACE_CMYK:
      pdfioDictSetName(image_dict, "ColorSpace", "DeviceCMYK");
      return 0;
    default:
      if (doc->logfunc)
        doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
                     "cfFilterPWGToPDF: Color space not supported.");
      return -1;
  }
}


static pdfio_obj_t* 
make_image(pdfio_file_t *pdf,
	   char *page_data,
	   size_t page_data_size,
	   unsigned width,
	   unsigned height,
	   char *render_intent,
	   cups_cspace_t cs,
	   unsigned bpc,
	   pwgtopdf_doc_t *doc)
{
  pdfio_array_t *icc_ref;
  pdfio_dict_t *image_dict = pdfioDictCreate(pdf);
  pdfioDictSetName(image_dict, "Type", "XObject");
  pdfioDictSetName(image_dict, "Subtype", "Image");
  pdfioDictSetNumber(image_dict, "Width", width);
  pdfioDictSetNumber(image_dict, "Height", height);
  pdfioDictSetNumber(image_dict, "BitsPerComponent", bpc);
  int use_blackpoint = 0;

  if (!doc->cm_disabled)
  {
    // Write rendering intent into the PDF based on raster settings
    if (strcmp(render_intent, "Perceptual") == 0)
      pdfioDictSetName(image_dict, "Intent", "Perceptual");
    else if (strcmp(render_intent, "Absolute") == 0)
      pdfioDictSetName(image_dict, "Intent", "AbsoluteColorimetric");
    else if (strcmp(render_intent, "Relative") == 0)
      pdfioDictSetName(image_dict, "Intent", "RelativeColorimetric");
    else if (strcmp(render_intent, "Saturation") == 0)
      pdfioDictSetName(image_dict, "Intent", "Saturation");
    else if (strcmp(render_intent, "RelativeBpc") == 0)
    {
      // Enable blackpoint compensation
      pdfioDictSetName(image_dict, "Intent", "RelativeColorimetric");
      use_blackpoint = 1;
    }
  }

  // Write "/ColorSpace" dictionary based on raster input
  if (doc->colorProfile != NULL && !doc->cm_disabled)
  {
    icc_ref = embed_icc_profile(pdf, doc);

    if (icc_ref != NULL)
      pdfioDictSetArray(image_dict, "ColorSpace", icc_ref);
    else if (set_device_colorspace(image_dict, cs, doc) != 0)
      return NULL;
  }
  else if (!doc->cm_disabled)
  {
    switch (cs)
    {
      case CUPS_CSPACE_DEVICE1:
      case CUPS_CSPACE_DEVICE2:
      case CUPS_CSPACE_DEVICE3:
      case CUPS_CSPACE_DEVICE4:
      case CUPS_CSPACE_DEVICE5:
      case CUPS_CSPACE_DEVICE6:
      case CUPS_CSPACE_DEVICE7:
      case CUPS_CSPACE_DEVICE8:
      case CUPS_CSPACE_DEVICE9:
      case CUPS_CSPACE_DEVICEA:
      case CUPS_CSPACE_DEVICEB:
      case CUPS_CSPACE_DEVICEC:
      case CUPS_CSPACE_DEVICED:
      case CUPS_CSPACE_DEVICEE:
      case CUPS_CSPACE_DEVICEF:
	  // For right now, DeviceN will use /DeviceCMYK in the PDF
          pdfioDictSetName(image_dict, "ColorSpace", "DeviceCMYK");	
	  break;
      case CUPS_CSPACE_K:
	  pdfioDictSetName(image_dict, "ColorSpace", "DeviceGray");
	  break;
      case CUPS_CSPACE_SW:
	  if (use_blackpoint)
	  {
	    pdfio_array_t *gray_array = get_cal_gray_array(pdf, 
			    			           cfCmWhitePointSGray(), 
							   cfCmGammaSGray(), 
							   cfCmBlackPointDefault(), doc);
	    pdfioDictSetArray(image_dict, "ColorSpace",  gray_array);
	  }
	  else
	  {
            pdfio_array_t *gray_array = get_cal_gray_array(pdf,
			   			 	   cfCmWhitePointSGray(),
							   cfCmGammaSGray(), 0, doc);
	    pdfioDictSetArray(image_dict, "ColorSpace", gray_array); 
	  }
	  break;
      case CUPS_CSPACE_CMYK:
	  pdfioDictSetName(image_dict, "ColorSpace", "DeviceCMYK");
	  break;
      case CUPS_CSPACE_RGB:
	  pdfioDictSetName(image_dict, "ColorSpace", "DeviceRGB");
	  break;
      case CUPS_CSPACE_SRGB:
	  icc_ref = embed_srgb_profile(pdf, doc);
	  if(icc_ref!=NULL)
	    pdfioDictSetArray(image_dict, "ColorSpace", icc_ref);
	  else
	    pdfioDictSetName(image_dict, "ColorSpace", "DeviceRGB");
	  break;
      case CUPS_CSPACE_ADOBERGB:
          if(use_blackpoint)
	    pdfioDictSetArray(image_dict, "ColorSpace", get_cal_rgb_array(pdf, 
				             				cfCmWhitePointAdobeRGB(),
								       	cfCmGammaAdobeRGB(), 
									cfCmMatrixAdobeRGB(),
								       	cfCmBlackPointDefault(), doc));
	  else
	    pdfioDictSetArray(image_dict, "ColorSpace", get_cal_rgb_array(pdf,
				    					cfCmWhitePointAdobeRGB(),
				   				        cfCmGammaAdobeRGB(),
									cfCmMatrixAdobeRGB(), 0, doc));
	 break;
      default:
          if (doc->logfunc)
	    doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
			 "cfFilterPWGToPDF: Color space not supported.");
	  return NULL;
    }
  }
  else
  {
    if (set_device_colorspace(image_dict, cs, doc) != 0)
      return NULL;
  }
	

#ifdef PRE_COMPRESS
  // we deliver already compressed content (instead of letting QPDFWriter
  // do it), to avoid using excessive memory
  pdfioDictSetName(image_dict, "Filter", "FlateDecode");
  pdfio_obj_t *ret =  pdfioFileCreateObj(pdf, image_dict);
  pdfio_stream_t *stream = pdfioObjCreateStream(ret, PDFIO_FILTER_FLATE);
  pdfioStreamWrite(stream, page_data, page_data_size);  
  pdfioStreamClose(stream);

#else
  pdfio_obj_t *ret =  pdfioFileCreateObj(pdf, image_dict);
  pdfio_stream_t *stream = pdfioObjCreateStream(ret, PDFIO_FILTER_NONE);
  pdfioStreamWrite(stream, page_data, page_data_size);
  pdfioStreamClose(stream);
#endif

  return ret;
}
	    

static int
finish_page(struct pdf_info *info,
	    pwgtopdf_doc_t *doc)
{
  if (info->outformat == CF_FILTER_OUT_FORMAT_PDF)
  {
    // Finish PDF page
    if (!info->page_data)
      return 0;

    pdfio_obj_t *image = make_image(info->pdf, info->page_data, info->page_data_size,
		    		    info->width, info->height,
				    info->render_intent,
				    info->color_space, info->bpc, doc);
    free(info->page_data);
    info->page_data = NULL;
    if (!image)
    {
      if (doc->logfunc) doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
                            "cfFilterPWGToPDF: Unable to load image data");
      return 1;
    }

    pdfioPageDictAddImage(info->page_dict, "I", image);
    info->page_stream = _cfPDFCreatePage(info->pdf, info->page_dict);
  }
  else if (info->outformat == CF_FILTER_OUT_FORMAT_PCLM)
  {
    // Finish previous PCLm page
    if (info->pclm_num_strips == 0)
      return (0);

    for (unsigned i = 0; i < info->pclm_num_strips; i ++)
    {
      if (!info->pclm_strip_data[i])
        return (1);
    }

    pdfio_obj_t **strips =
      make_pclm_strips(info->pdf, info->pclm_num_strips, info->pclm_strip_data,
		       info->pclm_strip_data_size,
		       info->pclm_compression_method_preferred,
		       info->pclm_compression_method_preferred_size,
		       info->width,
		       info->pclm_strip_height, info->color_space, info->bpc,
		       doc);
    for (unsigned i = 0; i < info->pclm_num_strips; i ++)
    {
      free(info->pclm_strip_data[i]);
      info->pclm_strip_data[i] = NULL;
    }
    if (!strips)
      return (1);

    for (unsigned i = 0; i < info->pclm_num_strips; i ++)
    {
      if (!strips[i])
      {
	if (doc->logfunc)
	  doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
		       "cfFilterPWGToPDF: Unable to load strip data");
	free(strips);
	return (1);
      }
    }

    // Add strip XObjects under the same Image%0*u names used by Do
    int id_width = num_digits(info->pclm_num_strips - 1);
    if (id_width < 1)
      id_width = 1;
    else if (id_width > 16)
      id_width = 16;

    pdfio_dict_t *resources = pdfioDictGetDict(info->page_dict, "Resources");
    if (!resources)
    {
      resources = pdfioDictCreate(info->pdf);
      pdfioDictSetDict(info->page_dict, "Resources", resources);
    }
    pdfio_dict_t *xobject = pdfioDictGetDict(resources, "XObject");
    if (!xobject)
    {
      xobject = pdfioDictCreate(info->pdf);
      pdfioDictSetDict(resources, "XObject", xobject);
    }

    for (unsigned i = 0; i < info->pclm_num_strips; i ++)
    {
      char img_name[32];
      snprintf(img_name, sizeof(img_name), "Image%0*u", id_width, i);
      pdfioDictSetObj(xobject, pdfioStringCreate(info->pdf, img_name), strips[i]);
    }
    free(strips);

    info->page_stream = _cfPDFCreatePage(info->pdf, info->page_dict);
    if (!info->page_stream)
    {
      if (doc->logfunc)
	doc->logfunc(doc->logdata, CF_LOGLEVEL_ERROR,
		     "cfFilterPWGToPDF: Unable to create PCLm page");
      return (1);
    }
  }

  // Draw it
  if(info->outformat == CF_FILTER_OUT_FORMAT_PDF)
  {
    char transform_cmd[256];
    int bytes = snprintf(transform_cmd, sizeof(transform_cmd),
                         "q\n%.2f 0 0 %.2f 0 0 cm\n/I Do\nQ\n",
                         info->page_width, info->page_height);
    if (bytes < 0 || bytes >= (int)sizeof(transform_cmd) ||
        !pdfioStreamWrite(info->page_stream, transform_cmd, (size_t)bytes))
      goto draw_error;
  }
  else if(info->outformat == CF_FILTER_OUT_FORMAT_PCLM)
  {
    char scale_cmd[64];
    char strip_cmd[512];
    int id_width = num_digits(info->pclm_num_strips - 1);
    unsigned yAnchor = info->height;
    // Draw at the raster's own resolution, as the MediaBox does: the job can
    // use another supported resolution than the printer's PCLm default
    int bytes = snprintf(scale_cmd, sizeof(scale_cmd), "%.2f 0 0 %.2f 0 0 cm\n",
                         info->page_width / info->width,
                         info->page_height / info->height);
    if (bytes < 0 || bytes >= (int)sizeof(scale_cmd) ||
        !pdfioStreamWrite(info->page_stream, scale_cmd, (size_t)bytes))
      goto draw_error;
    for (unsigned i = 0; i < info->pclm_num_strips; i++)
    {
      yAnchor -= info->pclm_strip_height[i];
      bytes = snprintf(strip_cmd, sizeof(strip_cmd),
                       "/P <</MCID 0>> BDC q\n%u 0 0 %u 0 %u cm\n/Image%0*u Do Q\n",
                       info->width,
                       info->pclm_strip_height[i],
                       yAnchor,
                       id_width, i);
      if (bytes < 0 || bytes >= (int)sizeof(strip_cmd) ||
          !pdfioStreamWrite(info->page_stream, strip_cmd, (size_t)bytes))
        goto draw_error;
    }
  }

  pdfioStreamClose(info->page_stream);
  return 0;

draw_error:
  if (doc->logfunc)
    doc->logfunc(doc->logdata, CF_LOGLEVEL_ERROR,
                 "cfFilterPWGToPDF: Failed to write page drawing commands.");
  pdfioStreamClose(info->page_stream);
  return 1;
}

//
// Perform modifications
//
// Perform modifications to PDF if color space conversions are needed
//

static int
prepare_pdf_page(struct pdf_info *info,
		 unsigned width,
		 unsigned height,
		 unsigned bpl,
		 unsigned bpp,
		 unsigned bpc,
		 char *render_intent,
		 cups_cspace_t color_space,
		 pwgtopdf_doc_t *doc)
{
#define IMAGE_CMYK_8   (bpp == 32 && bpc == 8)
#define IMAGE_CMYK_16  (bpp == 64 && bpc == 16)
#define IMAGE_RGB_8    (bpp == 24 && bpc == 8)
#define IMAGE_RGB_16   (bpp == 48 && bpc == 16)
#define IMAGE_WHITE_1  (bpp == 1 && bpc == 1)
#define IMAGE_WHITE_8  (bpp == 8 && bpc == 8)
#define IMAGE_WHITE_16 (bpp == 16 && bpc == 16)    

  int error = 0;
  pdf_convert_function fn = convert_pdf_no_conversion;
  cmsColorSpaceSignature css;

  // Register available raster information into the PDF
  info->width = width;
  info->height = height;
  info->line_bytes = bpl;
  info->bpp = bpp;
  info->bpc = bpc;
  free(info->render_intent);
  info->render_intent = render_intent ? strdup(render_intent) : strdup("");
  info->color_space = color_space;
  if (info->outformat == CF_FILTER_OUT_FORMAT_PCLM)
  {
    info->pclm_num_strips =
      (height / info->pclm_strip_height_preferred) +
      (height % info->pclm_strip_height_preferred ? 1 : 0);

    info->pclm_strip_height = (unsigned *)realloc(info->pclm_strip_height,
						  info->pclm_num_strips * sizeof(unsigned));
    info->pclm_strip_data = (char **)realloc(info->pclm_strip_data,
					     info->pclm_num_strips * sizeof(char *));
    info->pclm_strip_data_size = (size_t *)realloc(info->pclm_strip_data_size,
						   info->pclm_num_strips * sizeof(size_t));
    if (!info->pclm_strip_height || !info->pclm_strip_data || !info->pclm_strip_data_size)
    {
      info->pclm_num_strips = 0;
      if (doc->logfunc)
        doc->logfunc(doc->logdata, CF_LOGLEVEL_ERROR,
                     "cfFilterPWGToPDF: Unable to allocate strip metadata");
      return (1);
    }
    memset(info->pclm_strip_data, 0, info->pclm_num_strips * sizeof(char *));
    memset(info->pclm_strip_data_size, 0, info->pclm_num_strips * sizeof(size_t));
    for (size_t i = 0; i < info->pclm_num_strips; i ++)
    {
      info->pclm_strip_height[i] =
	info->pclm_strip_height_preferred < height ?
	info->pclm_strip_height_preferred : height;
      height -= info->pclm_strip_height[i];
    }
  }

  // Invert grayscale by default
  if (color_space == CUPS_CSPACE_K)
    fn = convert_pdf_invert_colors;

  if (doc->colorProfile != NULL)
  {
    css = cmsGetColorSpace(doc->colorProfile);

    // Convert image and PDF color space to an embedded ICC Profile color
    // space
    switch (css)
    {
      // Convert PDF to Grayscale when using a gray profile
      case cmsSigGrayData:
          if (IMAGE_CMYK_8)
	    fn = convert_pdf_cmyk_8_to_white_8;
	  else if (IMAGE_RGB_8)
	    fn = convert_pdf_rgb_8_to_white_8;
	  else if (color_space == CUPS_CSPACE_K || color_space == CUPS_CSPACE_SW)
	    fn = convert_pdf_invert_colors;
	  else
	    error = 1;
	  if (!error)
	    info->color_space = CUPS_CSPACE_K;
	  break;
      // Convert PDF to RGB when using an RGB profile
      case cmsSigRgbData:
          if (IMAGE_CMYK_8)
	    fn = convert_pdf_cmyk_8_to_rgb_8;
	  else if (IMAGE_WHITE_8)
	    fn = convert_pdf_white_8_to_rgb_8;
	  else if (color_space != CUPS_CSPACE_RGB &&
	           color_space != CUPS_CSPACE_SRGB &&
	           color_space != CUPS_CSPACE_ADOBERGB)
	    error = 1;
	  if (!error)
	    info->color_space = CUPS_CSPACE_RGB;
	  break;
      // Convert PDF to CMYK when using a CMYK profile
      case cmsSigCmykData:
          if (IMAGE_RGB_8)
            fn = convert_pdf_rgb_8_to_cmyk_8;
          else if (IMAGE_WHITE_8)
            fn = convert_pdf_white_8_to_cmyk_8;
          else if (color_space != CUPS_CSPACE_CMYK)
            error = 1;
          if (!error)
            info->color_space = CUPS_CSPACE_CMYK;
          break;
      default:
          error = 1;
    }
    if (error && doc->colorProfile != NULL)
    {
      if (doc->logfunc)
        doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
                     "cfFilterPWGToPDF: Unable to convert PDF from profile.");
      cmsCloseProfile(doc->colorProfile);
      doc->colorProfile = NULL;
    }
  }
  else if (!doc->cm_disabled)
  {
    // Perform conversion of an image color space 
    switch (color_space)
    {
      // Convert image to CMYK
      case CUPS_CSPACE_CMYK:
          if (IMAGE_RGB_8)
	    fn = convert_pdf_rgb_8_to_cmyk_8;  
	  else if (IMAGE_RGB_16)
	    fn = convert_pdf_no_conversion;
	  else if (IMAGE_WHITE_8)
	    fn = convert_pdf_white_8_to_cmyk_8;  
	  else if (IMAGE_WHITE_16) 
	    fn = convert_pdf_no_conversion;
	  break;
      // Convert image to RGB
      case CUPS_CSPACE_ADOBERGB:
      case CUPS_CSPACE_RGB:
      case CUPS_CSPACE_SRGB:
           if (IMAGE_CMYK_8)
             fn = convert_pdf_cmyk_8_to_rgb_8;
           else if (IMAGE_CMYK_16)
             fn = convert_pdf_no_conversion;  
           else if (IMAGE_WHITE_8)
             fn = convert_pdf_white_8_to_rgb_8;
           else if (IMAGE_WHITE_16) 
             fn = convert_pdf_no_conversion;       
           break;
      // Convert image to Grayscale
      case CUPS_CSPACE_SW:
      case CUPS_CSPACE_K:
	  if (IMAGE_CMYK_8)
	    fn = convert_pdf_cmyk_8_to_white_8;
	  else if (IMAGE_CMYK_16)
	    fn = convert_pdf_no_conversion;
	  else if (IMAGE_RGB_8) 
	    fn = convert_pdf_rgb_8_to_white_8;
	  else if (IMAGE_RGB_16) 
	    fn = convert_pdf_no_conversion;
	  break;    
      case CUPS_CSPACE_DEVICE1:
      case CUPS_CSPACE_DEVICE2:
      case CUPS_CSPACE_DEVICE3:
      case CUPS_CSPACE_DEVICE4:
      case CUPS_CSPACE_DEVICE5:
      case CUPS_CSPACE_DEVICE6:
      case CUPS_CSPACE_DEVICE7:
      case CUPS_CSPACE_DEVICE8:
      case CUPS_CSPACE_DEVICE9:
      case CUPS_CSPACE_DEVICEA:
      case CUPS_CSPACE_DEVICEB:
      case CUPS_CSPACE_DEVICEC:
      case CUPS_CSPACE_DEVICED:
      case CUPS_CSPACE_DEVICEE:
      case CUPS_CSPACE_DEVICEF:
          // No conversion for right now
	  fn = convert_pdf_no_conversion;
	  break;
      default:
	  if (doc->logfunc)
	    doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
			 "cfFilterPWGToPDF: Color space not supported.");
	  error = 1;
	  break;
    }
  }

  if (!error)
  {
    fn(info, doc);
    // sGray is luminance like PDF gray, only K (ink coverage) needs
    // inverting, also when a profile is applied
    if (color_space == CUPS_CSPACE_SW)
      doc->bit_function = no_bit_conversion;
  }

  return (error);
}


static int
add_pdf_page(struct pdf_info *info,
	     int pagen,
	     unsigned width,
	     unsigned height,
	     int bpp,
	     int bpc,
	     int bpl,
	     char *render_intent,
	     cups_cspace_t color_space,
	     unsigned xdpi,
	     unsigned ydpi,
	     pwgtopdf_doc_t *doc)
{
  if (width == 0 || height == 0 || bpp <= 0 || bpc <= 0 || bpl <= 0 ||
      bpc > bpp || (bpp % bpc) != 0)
  {
    if (doc->logfunc)
      doc->logfunc(doc->logdata, CF_LOGLEVEL_ERROR,
		   "cfFilterPWGToPDF: Invalid raster page parameters (width=%u, height=%u, bpp=%d, bpc=%d, bpl=%d).",
		   width, height, bpp, bpc, bpl);
    return (1);
  }

  unsigned long long min_bpl = ((unsigned long long)width * (unsigned)bpp + 7) / 8;
  if (min_bpl > (unsigned long long)(unsigned)bpl)
  {
    if (doc->logfunc)
      doc->logfunc(doc->logdata, CF_LOGLEVEL_ERROR,
		   "cfFilterPWGToPDF: Raster cupsBytesPerLine (%d) is smaller than required (%llu) for width %u and %d bpp.",
		   bpl, min_bpl, width, bpp);
    return (1);
  }

  if (prepare_pdf_page(info, width, height, bpl, bpp,
		       bpc, render_intent, color_space, doc))
    return (1);

  pdfio_dict_t *page_dict = pdfioDictCreate(info->pdf); 
  info->page_width = ((double)info->width / xdpi) * DEFAULT_PDF_UNIT;
  info->page_height = ((double)info->height / ydpi) * DEFAULT_PDF_UNIT;
  if (info->outformat == CF_FILTER_OUT_FORMAT_PDF)
  {
    pdfio_rect_t box = make_real_box(0, 0, info->page_width, info->page_height);
    pdfioDictSetRect(page_dict, "MediaBox", &box);
    pdfioDictSetRect(page_dict, "CropBox", &box);
  }
  else if(info->outformat == CF_FILTER_OUT_FORMAT_PCLM)
  {
    pdfio_rect_t box = make_integer_box(0, 0, info->page_width + 0.5,
                                      info->page_height + 0.5);
    pdfioDictSetRect(page_dict, "MediaBox", &box);
    pdfioDictSetRect(page_dict, "CropBox", &box);
  }
  
  info->page_dict = page_dict;
 
  if (info->line_bytes == 0 || info->height > UINT_MAX / info->line_bytes)
  {
    if (doc->logfunc) doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
		     "cfFilterPWGToPDF: Page too big");
    return (1);
  }
  
  if (info->outformat == CF_FILTER_OUT_FORMAT_PDF) 
  {
    info->page_data_size = info->line_bytes * info->height;
    free(info->page_data);
    info->page_data = malloc(info->page_data_size);
    if (!info->page_data)
    {
      if (doc->logfunc) doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
			 "cfFilterPWGToPDF: Unable to allocate page data");
      return (1);
    }
    memset(info->page_data, 0, info->page_data_size);
  } 
  else if (info->outformat == CF_FILTER_OUT_FORMAT_PCLM) 
  {
      // reserve space for PCLm strips
    for (size_t i = 0; i < info->pclm_num_strips; i ++)
    {
      info->pclm_strip_data_size[i] = (size_t)(info->line_bytes * info->pclm_strip_height[i]);
      info->pclm_strip_data[i] = (char *)malloc(info->pclm_strip_data_size[i] * sizeof(char));
      memset(info->pclm_strip_data[i], 0, info->pclm_strip_data_size[i]);
    }
  }

  return 0;
}

static int
close_pdf_file(struct pdf_info *info,
	       pwgtopdf_doc_t *doc)
{
  bool ok;

  if (!info->pdf)
    return 0;

  ok = pdfioFileClose(info->pdf);
  info->pdf = NULL;
  if (!ok)
  {
    if (doc->logfunc)
      doc->logfunc(doc->logdata, CF_LOGLEVEL_ERROR,
                   "Failed to finalize PDF file");
    return 1;
  }

  return 0;
}

static void
pdf_set_line(struct pdf_info *info,
             unsigned line_n,
             unsigned char *line,
             pwgtopdf_doc_t *doc)
{
  if (line_n > info->height) 
  {
    if (doc->logfunc) doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
                    "cfFilterPWGToPDF: Bad line %d", line_n);
    return;
  }

  if (info->outformat == CF_FILTER_OUT_FORMAT_PCLM) 
  {
    // copy line data into appropriate pclm strip
    size_t strip_num = line_n / info->pclm_strip_height_preferred;
    unsigned line_strip = line_n - strip_num * info->pclm_strip_height_preferred;
    memcpy(info->pclm_strip_data[strip_num] + (line_strip * info->line_bytes), line,
           info->line_bytes);
 
  } 
  else 
  {
    if (info->page_data) 
    {
      unsigned char *page_ptr = (unsigned char*)info->page_data + (line_n * info->line_bytes);
      memcpy(page_ptr, line, info->line_bytes);
    }
  }
}

static void
flip_converted_line(unsigned char *line,
                  unsigned width,
                  unsigned line_bytes,
                  unsigned bpc)
{
  if (!line || width <= 1 || line_bytes == 0)
    return;

  if (bpc == 1)
  {
    for (unsigned left = 0, right = width - 1; left < right; left++, right--)
    {
      unsigned char lmask = (unsigned char)(0x80u >> (left & 7));
      unsigned char rmask = (unsigned char)(0x80u >> (right & 7));
      unsigned lbyte = left >> 3;
      unsigned rbyte = right >> 3;
      int lbit = (line[lbyte] & lmask) != 0;
      int rbit = (line[rbyte] & rmask) != 0;
      if (lbit)
        line[rbyte] |= rmask;
      else
        line[rbyte] &= (unsigned char)~rmask;
      if (rbit)
        line[lbyte] |= lmask;
      else
        line[lbyte] &= (unsigned char)~lmask;
    }
    return;
  }

  unsigned px_bytes = line_bytes / width;
  if (px_bytes == 0)
    return;

  for (unsigned left = 0, right = width - 1; left < right; left++, right--)
  {
    unsigned char *lp = line + (size_t)left * px_bytes;
    unsigned char *rp = line + (size_t)right * px_bytes;
    for (unsigned b = 0; b < px_bytes; b++)
    {
      unsigned char tmp = lp[b];
      lp[b] = rp[b];
      rp[b] = tmp;
    }
  }
}

static int
convert_raster(cups_raster_t *ras,
               unsigned width,
               unsigned height,
               int bpp,
               int bpl,
               struct pdf_info *info,
               pwgtopdf_doc_t *doc)
{
  int i;
  unsigned cur_line = 0;
  unsigned char *PixelBuffer, *ptr = NULL, *buff;

  if (!ras || !info || !doc || bpl <= 0 || info->line_bytes == 0 ||
      !doc->conversion_function || !doc->bit_function)
  {
    if (doc && doc->logfunc) doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
		    "Invalid raster conversion parameters");
    return 1;
  }

  PixelBuffer = (unsigned char *)calloc(1, (size_t)bpl);
  buff = (unsigned char *)calloc(1, (size_t)info->line_bytes);
  if (!PixelBuffer || !buff)
  {
    free(buff);
    free(PixelBuffer);
    return 1;
  }
  
  while (cur_line < height) 
  {
    // Read raster data...
    if (cupsRasterReadPixels(ras, PixelBuffer, bpl) < (unsigned)bpl)
    {
      // A short/failed read leaves the rest of PixelBuffer uninitialized;
      // writing it into the PDF would disclose residual heap bytes. Stop
      // the job instead of serializing bytes the raster decoder never set.
      if (doc->logfunc)
	doc->logfunc(doc->logdata, CF_LOGLEVEL_ERROR,
		     "cfFilterPWGToPDF: Unable to read raster line %u of %u.",
		     cur_line, height);
      free(buff);
      free(PixelBuffer);
      return 1;
    }

#if !ARCH_IS_BIG_ENDIAN
    if (info->bpc == 16) 
    {
      // Swap byte pairs for endianess (cupsRasterReadPixels() switches
      // from Big Endian back to the system's Endian)
      for (i = bpl, ptr = PixelBuffer; i >= 2; i -= 2, ptr += 2)
      {
        unsigned char swap = *ptr;
	*ptr = *(ptr + 1);
	*(ptr + 1) = swap;
      }
    }
#endif

    // perform bit operations if necessary
    doc->bit_function(PixelBuffer, buff, bpl);

    // write lines and color convert when necessary
    unsigned char *out_line = doc->conversion_function(PixelBuffer, buff, width);
    if (info->cross_feed_transform < 0)
      flip_converted_line(out_line, width, info->line_bytes, info->bpc);
    unsigned dst_line = (info->feed_transform < 0 && cur_line < height)
                          ? (height - 1 - cur_line)
                          : cur_line;
    pdf_set_line(info, dst_line, out_line, doc);
    ++cur_line;
  }
  
  free(buff);
  free(PixelBuffer);
 
  return 0;
}
   
static int
set_profile(const char *path,
	    pwgtopdf_doc_t *doc)
{
  if (path != NULL)
    doc->colorProfile = cmsOpenProfileFromFile(path, "r");

  if (doc->colorProfile != NULL)
  {
    if (doc->logfunc) doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
		   "cfFilterPWGToPDF: Load profile successful.");
    return (0);
  }

  if (doc->logfunc) doc->logfunc(doc->logdata, CF_LOGLEVEL_DEBUG,
		   "cfFilterPWGToPDF: Unable to load profile.");
  return (1);
}

//
// 'cfFilterPWGToPDF()' - Convert a PWG raster stream to PDF or PCLm.
//

int                            // O - Error status
cfFilterPWGToPDF(int inputfd,  // I - File descriptor input stream
       int outputfd,           // I - File descriptor output stream
       int inputseekable,      // I - Is input stream seekable? (unused)
       cf_filter_data_t *data, // I - Job and printer data
       void *parameters)       // I - Filter-specific parameters (outformat)
{
  cups_len_t i;
  char *t;
  pwgtopdf_doc_t	doc;		// Document information
  cf_filter_out_format_t outformat;     // Output format
  int			Page, empty = 1;

  // Initialize doc structure to prevent use of uninitialized memory
  memset(&doc, 0, sizeof(doc));
  cf_cm_calibration_t	cm_calibrate;   // Status of CUPS color management
					// ("on" or "off")
  struct pdf_info pdf;
  cups_raster_t		*ras;		// Raster stream for printing
  cups_page_header_t	header;		// Page header from file
  ipp_t *printer_attrs = data->printer_attrs; // Printer attributes from
					// printer data
  ipp_attribute_t	*ipp_attr;	// Printer attribute
  const char		*profile_name = NULL; // IPP Profile Name
  cf_logfunc_t		log = data->logfunc;
  void			*ld = data->logdata;
  cf_filter_iscanceledfunc_t iscanceled = data->iscanceledfunc;
  void			*icd = data->iscanceleddata;
  int			total_attrs;
  char			buf[1024];
  const char		*kw;
  int			ret = -1;	// Return value

  init_pdf_info(&pdf);

  (void)inputseekable;

  if (parameters)
  {
    outformat = *(cf_filter_out_format_t *)parameters;
    if (outformat != CF_FILTER_OUT_FORMAT_PCLM)
      outformat = CF_FILTER_OUT_FORMAT_PDF;
  }
  else
  {
    t = data->final_content_type;
    if (t)
    {
      if (strcasestr(t, "pclm"))
	outformat = CF_FILTER_OUT_FORMAT_PCLM;
      else if (strcasestr(t, "pdf"))
	outformat = CF_FILTER_OUT_FORMAT_PDF;
      else
	outformat = CF_FILTER_OUT_FORMAT_PDF;
    }
    else
      outformat = CF_FILTER_OUT_FORMAT_PDF;
  }

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterPWGToPDF: OUTFORMAT=\"%s\"",
	       outformat == CF_FILTER_OUT_FORMAT_PDF ? "PDF" : "PCLM");

  //
  // Verify the output file descriptor specified by outputfd is writable...
  //

  int fd_flags;
  if (outputfd < 0 || (fd_flags = fcntl(outputfd, F_GETFL)) < 0 ||
      (fd_flags & O_ACCMODE) == O_RDONLY)
  {
    if (!iscanceled || !iscanceled(icd))
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterPWGToPDF: Unable to open output data stream.");
    }

    free_pdf_info(&pdf);
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0 && outputfd != inputfd)
      close(outputfd);
    return (1);
  }

  // Logging function
  doc.logfunc = log;
  doc.logdata = ld;
  // Job-is-canceled function
  doc.iscanceledfunc = iscanceled;
  doc.iscanceleddata = icd;

  // support the CUPS "cm-calibration" option
  cm_calibrate = cfCmGetCupsColorCalibrateMode(data);

  if (outformat == CF_FILTER_OUT_FORMAT_PCLM ||
      cm_calibrate == CF_CM_CALIBRATION_ENABLED)
    doc.cm_disabled = 1;
  else
    doc.cm_disabled = cfCmIsPrinterCmDisabled(data);

  if (outformat == CF_FILTER_OUT_FORMAT_PCLM && printer_attrs == NULL)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
      "cfFilterPWGToPDF: PCLm output: No printer IPP attributes are supplied, PCLm output not possible.");
    free_pdf_info(&pdf);
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd != inputfd)
      close(outputfd);
    return (1);
  }

  // Transform
  ras = cupsRasterOpen(inputfd, CUPS_RASTER_READ);

  // Process pages as needed...
  Page = 0;

  // Get PCLm parameters from printer IPP attributes
  if (outformat == CF_FILTER_OUT_FORMAT_PCLM)
  {
    if (log)
    {
      log(ld, CF_LOGLEVEL_DEBUG, "PCLm-related printer IPP attributes:");
      total_attrs = 0;
      ipp_attr = ippGetFirstAttribute(printer_attrs);
      while (ipp_attr)
      {
        if (strncmp(ippGetName(ipp_attr), "pclm-", 5) == 0)
        {
          total_attrs ++;
          ippAttributeString(ipp_attr, buf, sizeof(buf));
          log(ld, CF_LOGLEVEL_DEBUG, "  Attr: %s",ippGetName(ipp_attr));
          log(ld, CF_LOGLEVEL_DEBUG, "  Value: %s", buf);
          for (i = 0; i < ippGetCount(ipp_attr); i ++)
            if ((kw = ippGetString(ipp_attr, i, NULL)) != NULL)
	      log(ld, CF_LOGLEVEL_DEBUG, "  Keyword: %s", kw);
	}
	ipp_attr = ippGetNextAttribute(printer_attrs);
      }
      log(ld, CF_LOGLEVEL_DEBUG, "  %d attributes", total_attrs);
    }
    
    //setting up of pclm-strip-height-preferred
    char *attr_name = (char *)"pclm-strip-height-preferred";
    if ((ipp_attr = ippFindAttribute(printer_attrs, attr_name,
				     IPP_TAG_ZERO)) != NULL &&
	ippGetInteger(ipp_attr, 0) > 0)
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		  "cfFilterPWGToPDF: Printer PCLm attribute \"%s\" with value %d",
		  attr_name, ippGetInteger(ipp_attr, 0));
      pdf.pclm_strip_height_preferred = ippGetInteger(ipp_attr, 0);
    }
    else
    {
      // Used as a divisor and modulo operand further down; a
      // non-positive value (e.g. a malformed or hostile PPD) must
      // never reach that math, so fall back to the default here.
      if (log && ipp_attr != NULL)
	log(ld, CF_LOGLEVEL_ERROR,
	    "cfFilterPWGToPDF: Printer PCLm attribute \"%s\" has invalid value %d, using default",
	    attr_name, ippGetInteger(ipp_attr, 0));
      pdf.pclm_strip_height_preferred = 16; // default strip height
    }

    //setting up of pclm-strip-height-supported
    attr_name = (char *)"pclm-strip-height-supported";
    if ((ipp_attr = ippFindAttribute(printer_attrs, attr_name,
				     IPP_TAG_ZERO)) != NULL)
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterPWGToPDF: Printer PCLm attribute \"%s\"",
		   attr_name);
      
      free(pdf.pclm_strip_height_supported);   // remove default value = 16
      pdf.pclm_strip_height_supported = NULL;  // remove default value = 16
      pdf.pclm_strip_height_supported_size = 0; // remove default value = 16

      int count = ippGetCount(ipp_attr);
      if (count > 0)
      {
        pdf.pclm_strip_height_supported = (unsigned *)realloc(
          pdf.pclm_strip_height_supported, count * sizeof(unsigned));


        for (int i = 0; i < count; i++)
        {
          pdf.pclm_strip_height_supported[i] = ippGetInteger(ipp_attr, i);
        }
        pdf.pclm_strip_height_supported_size = count;
      }
    }

    //setting up of pclm-raster-back-side
    attr_name = (char *)"pclm-raster-back-side";
    if ((ipp_attr = ippFindAttribute(printer_attrs, attr_name,
				     IPP_TAG_ZERO)) != NULL)
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterPWGToPDF: Printer PCLm attribute \"%s\" with value \"%s\"",
		   attr_name, ippGetString(ipp_attr, 0, NULL));
      const char *back_side = ippGetString(ipp_attr, 0, NULL);
      free(pdf.pclm_raster_back_side);
      pdf.pclm_raster_back_side = strdup(back_side ? back_side : "");
    }
    
    //setting up of pclm-source-resolution-supported
    attr_name = (char *) "pclm-source-resolution-supported";
    if ((ipp_attr = ippFindAttribute(printer_attrs, attr_name,
				     IPP_TAG_ZERO)) != NULL)
    {
      ippAttributeString(ipp_attr, buf, sizeof(buf));
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
                   "cfFilterPWGToPDF: Printer PCLm attribute \"%s\" with value \"%s\"",
                   attr_name, buf);
      size_t num_resolutions = 0;
      if (pdf.pclm_source_resolution_supported)
      {
        for (size_t i = 0; i < pdf.pclm_source_resolution_supported_size; i++)
          free(pdf.pclm_source_resolution_supported[i]);
        free(pdf.pclm_source_resolution_supported);
      }
      pdf.pclm_source_resolution_supported = split_strings(buf, ",", &num_resolutions);
      pdf.pclm_source_resolution_supported_size = num_resolutions;
    }

    //setting up of pclm-source-resolution-default
    attr_name = (char *)"pclm-source-resolution-default";
    if ((ipp_attr = ippFindAttribute(printer_attrs, attr_name,
				     IPP_TAG_ZERO)) != NULL)
    {
      ippAttributeString(ipp_attr, buf, sizeof(buf));
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
                "cfFilterPWGToPDF: Printer PCLm attribute \"%s\" with value \"%s\"",
                attr_name, buf);
      free(pdf.pclm_source_resolution_default);
      pdf.pclm_source_resolution_default = strdup(buf);
    }
    else if (pdf.pclm_source_resolution_supported_size > 0)
    {
      free(pdf.pclm_source_resolution_default);
      pdf.pclm_source_resolution_default = strdup(pdf.pclm_source_resolution_supported[0]);
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
                "cfFilterPWGToPDF: Printer PCLm attribute \"%s\" missing, taking first item of \"pclm-source-resolution-supported\" as default resolution",
                attr_name);
    }
    else
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterPWGToPDF: PCLm output: Printer IPP attributes do not contain printer resolution information for PCLm.");
      ret = 1;
      goto error;
    }

    //setting up of pclm-compression-method-preferred
    attr_name = (char *)"pclm-compression-method-preferred";
    if ((ipp_attr = ippFindAttribute(printer_attrs, attr_name,
				     IPP_TAG_ZERO)) != NULL)
    {
      ippAttributeString(ipp_attr, buf, sizeof(buf));
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
                   "cfFilterPWGToPDF: Printer PCLm attribute \"%s\" with value \"%s\"",
                   attr_name, buf);
      size_t num_methods = 0;
      char **methods = split_strings(buf, ",", &num_methods);
      pdf.pclm_compression_method_preferred_size = 0;
      for (size_t i = 0; i < num_methods; i++)
      {
        char *method = methods[i];
        // Convert to lowercase
        for (char *p = method; *p; p++)
          *p = tolower(*p);
        if (strcmp(method, "flate") == 0)
        {
          if (pdf.pclm_compression_method_preferred_size < 2000)
            pdf.pclm_compression_method_preferred[pdf.pclm_compression_method_preferred_size++] = FLATE_DECODE;
        }
        else if (strcmp(method, "rle") == 0)
        {
          if (pdf.pclm_compression_method_preferred_size < 2000)
            pdf.pclm_compression_method_preferred[pdf.pclm_compression_method_preferred_size++] = RLE_DECODE;
        }
        else if (strcmp(method, "jpeg") == 0)
        {
          if (pdf.pclm_compression_method_preferred_size < 2000)
            pdf.pclm_compression_method_preferred[pdf.pclm_compression_method_preferred_size++] = DCT_DECODE;
        }
        free(methods[i]);
      }
      free(methods);
    }
      
    // If the compression methods is none of the above or is erreneous
    // use FLATE as compression method and show a warning.
    if (pdf.pclm_compression_method_preferred_size == 0)
    {
      if (log) log(ld, CF_LOGLEVEL_WARN,
                   "(pwgtopclm) Unable to parse Printer attribute \"%s\". Using FLATE for encoding image streams.",
                   attr_name);
      pdf.pclm_compression_method_preferred[0] = FLATE_DECODE;
      pdf.pclm_compression_method_preferred_size = 1;
    }
  }

  while (cupsRasterReadHeader(ras, &header))
  {
    if (iscanceled && iscanceled(icd))
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterPWGToPDF: Job canceled");
      break;
    }

    if (empty)
    {
      empty = 0;
      if (create_pdf_file(&pdf, outformat, outputfd) != 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterPWGToPDF: Unable to create PDF file");
	ret = 1;
	goto error;
      }

      // Use "profile=profile_name.icc" to embed 'profile_name.icc' into the
      // PDF for testing. Forces color management to enable.
      if (outformat == CF_FILTER_OUT_FORMAT_PDF &&
          (profile_name = cupsGetOption("profile", data->num_options,
                                        data->options)) != NULL)
      {
        if (set_profile(profile_name, &doc) == 0)
        {
          doc.cm_disabled = 0;
          if (log)
            log(ld, CF_LOGLEVEL_DEBUG,
                "cfFilterPWGToPDF: TEST ICC Profile specified (color "
                "management forced ON): \n[%s]", profile_name);
        }
      }
    }

    // Write a status message with the page number
    Page ++;
    if (log) log(ld, CF_LOGLEVEL_INFO,
		 "cfFilterPWGToPDF: Starting page %d.", Page);

    // Update rendering intent with user settings or the default
    cfGetPrintRenderIntent(data, header.cupsRenderingIntent,
			   sizeof(header.cupsRenderingIntent));

    if (pdf.outformat == CF_FILTER_OUT_FORMAT_PDF)
    {
      pdf.cross_feed_transform = ((int)header.cupsInteger[1] < 0) ? -1 : 1;
      pdf.feed_transform = ((int)header.cupsInteger[2] < 0) ? -1 : 1;
    }
    else
    {
      pdf.cross_feed_transform = 1;
      pdf.feed_transform = 1;
    }

    // Add a new page to PDF file
    if (add_pdf_page(&pdf, Page, header.cupsWidth, header.cupsHeight,
		     header.cupsBitsPerPixel, header.cupsBitsPerColor, 
		     header.cupsBytesPerLine, header.cupsRenderingIntent, 
		     header.cupsColorSpace, header.HWResolution[0],
		     header.HWResolution[1], &doc) != 0)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		    "cfFilterPWGToPDF: Unable to start new PDF page");
      ret = 1;
      goto error;
    }

    // Write the bit map into the PDF file
    if (convert_raster(ras, header.cupsWidth, header.cupsHeight,
		       header.cupsBitsPerPixel, header.cupsBytesPerLine, 
		       &pdf, &doc) != 0)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterPWGToPDF: Failed to convert page bitmap");
      ret = 1;
      goto error;
    }

    if (finish_page(&pdf, &doc) != 0)
    {
      ret = 1;
      goto error;
    }
  }
  if (empty)
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterPWGToPDF: Input is empty, outputting empty file.");
    ret = 0;
    goto error;
  }

  if (close_pdf_file(&pdf, &doc) != 0)
  {
    pdf.outputfd = -1;
    ret = 1;
    goto error;
  }
  pdf.outputfd = -1;

  if (pdf.temp_filename != NULL)
  {
    int tmp_fd_read = open(pdf.temp_filename, O_RDONLY);
    if (tmp_fd_read < 0)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterPWGToPDF: Unable to open temporary PDF \"%s\": %s",
		   pdf.temp_filename, strerror(errno));
      ret = 1;
      goto error;
    }

    char buffer[8192];
    ssize_t bytes_read;
    int copy_err = 0;
    for (;;)
    {
      bytes_read = read(tmp_fd_read, buffer, sizeof(buffer));
      if (bytes_read == 0)
        break;
      if (bytes_read < 0)
      {
        if (errno == EINTR)
          continue;
        if (log) log(ld, CF_LOGLEVEL_ERROR,
                     "cfFilterPWGToPDF: read from temporary PDF failed: %s",
                     strerror(errno));
        copy_err = 1;
        break;
      }
      if (pwgtopdf_write_all(outputfd, buffer, (size_t)bytes_read) < 0)
      {
        if (log) log(ld, CF_LOGLEVEL_ERROR,
                     "cfFilterPWGToPDF: write to outputfd failed: %s",
                     strerror(errno));
        copy_err = 1;
        break;
      }
    }
    close(tmp_fd_read);
    unlink(pdf.temp_filename);
    free(pdf.temp_filename);
    pdf.temp_filename = NULL;
    if (copy_err)
    {
      ret = 1;
      goto error;
    }
  }

  ret = (Page == 0);

error:
  close_pdf_file(&pdf, &doc);
  pdf.outputfd = -1;
  free_pdf_info(&pdf);
  if (pdf.temp_filename != NULL)
  {
    unlink(pdf.temp_filename);
    free(pdf.temp_filename);
    pdf.temp_filename = NULL;
  }
  if (doc.colorProfile != NULL)
  {
    cmsCloseProfile(doc.colorProfile);
    doc.colorProfile = NULL;
  }
  if (ras)
    cupsRasterClose(ras);
  if (inputfd >= 0)
    close(inputfd);
  if (outputfd != inputfd)
    close(outputfd);

  return (ret);
}

