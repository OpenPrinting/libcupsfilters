//
// PCLm/Raster-only PDF to Raster filter function for libcupsfilters.
//
// Copyright © 2020 by Vikrant Malik
// Copyright 2024-2026 Uddhav Phatak <uddhavphatak@gmail.com>
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

//
// Include necessary headers...
//

#include <cupsfilters/filter.h>
#include <cupsfilters/image.h>
#include <cupsfilters/bitmap.h>
#include <cupsfilters/raster.h>
#include <cupsfilters/ipp.h>
#include <cupsfilters/libcups2-private.h>
#include <cups/raster.h>
#include <cups/cups.h>
#include <errno.h>
#include <limits.h>

#include <pdfio.h>
#include <pdfio-content.h>


#define MAX_BYTES_PER_PIXEL 32

// Structure to hold filter data and state
typedef struct pclmtoraster_data_s	// @private@
{
  int outformat;		// Output Format
  int numcolors;		// number of Colour components(e.g. 3 for RGB, 4 for CYMK..)
  size_t rowsize;		// size of a row
  cups_page_header_t header;	// CUPS page header
  char pageSizeRequested[64];	// Requested page size name
  int bi_level;			// flag for printing image swapping
  int swap_image_x; // image swapping
  int swap_image_y; // image swapping
  // margin swapping
  int swap_margin_x;   // flag for printing margin swapping
  int swap_margin_y;   // flag for printing margin swapping
  unsigned int nplanes;		// Number of colour planes
  unsigned int nbands;		// Number of colour bands
  unsigned int bytesPerLine;	// bytes per line in output
  char colorspace[32]; 		// Colourspace string(Use fixed-size string)
  int pixel_count;		// Accumulated pixel byte count for bitmap
  int image_error;		// Image stream failed to open or read
  unsigned char *bitmap;	// Accumulated image bitmap data
} pclmtoraster_data_t;

//
// 'init_pclmtoraster_data_t()' - initialize the data structure with default values.
//
// @private@
//

void
init_pclmtoraster_data_t(pclmtoraster_data_t *data)	// I - pclm data to initialize
{
  data->outformat = CF_FILTER_OUT_FORMAT_PWG_RASTER;
  data->numcolors = 0;
  data->rowsize = 0;
  data->bi_level = 0;
  // image swapping
  data->swap_image_x = false;
  data->swap_image_y = false;
  // margin swapping
  data->swap_margin_x = false;
  data->swap_margin_y = false;
  // Note: When CUPS_ORDER_BANDED,
  //   cupsBytesPerLine = bytesPerLine * cupsNumColors
  strncpy(data->colorspace, "\0", sizeof(data->colorspace));
  data->pixel_count = 0;
  data->image_error = 0;
  data->bitmap = NULL;
}

// function pointer for color space conversion
typedef unsigned char *(*convert_cspace_func)(unsigned char *src,
	       			 	 unsigned char *dst,
					 unsigned int row,
					 unsigned int pixels,
					 pclmtoraster_data_t *data);	// @private@

// function pointer for line processing (handling planes/bands)
typedef unsigned char *(*convert_line_func)(unsigned char *src,
	       			       unsigned char *dst,
				       unsigned char *buf,
				       unsigned int row,
				       unsigned int plane,
				       pclmtoraster_data_t *data,
				       convert_cspace_func convertcspace);	// @private@

// grouping the selected conversion functions
typedef struct pclm_conversion_function_s	// @private@
{
  convert_cspace_func convertcspace;// Function for conversion of colorspaces
  convert_line_func convertline;    // Function tom modify raster data of a line
} pclm_conversion_function_t;


//
// 'parse_opts()' - Parse filter options and initialize headers
//

static int						  // O - 1 if successful
parse_opts(cf_filter_data_t *data,			// I - Job and Print data	
	   cf_filter_out_format_t outformat,		// I - output format
	   pclmtoraster_data_t *pclmtoraster_data)	// I - Raster Data
{
  int			num_options = 0;
  cups_option_t*	options = NULL;
  const char*		t = NULL;
  const char		*val;
  cf_logfunc_t		log = data->logfunc;
  void			*ld = data->logdata;
  cups_page_header_t	*header = &(pclmtoraster_data->header);
  cups_cspace_t         cspace = (cups_cspace_t)(-1);

  pclmtoraster_data->outformat = outformat;

  //
  // CUPS option list
  //

  num_options = cfJoinJobOptionsAndAttrs(data, num_options, &options);

  // Check for media-class option to determine if PWG raster is forced
  t = cupsGetOption("media-class", num_options, options);
  if (t == NULL)
    t = cupsGetOption("MediaClass", num_options, options);
  if (t != NULL)
  {
    if (strcasestr(t, "pwg"))
      pclmtoraster_data->outformat = CF_FILTER_OUT_FORMAT_PWG_RASTER;
  }

  // Prep the raster header on the basis of options
  cfRasterPrepareHeader(header, data, outformat, outformat, 0, &cspace);

  // handle the Duplex and Tumble logic to set swapping flags
  if(header->Duplex)
  {
    int backside;
    // analyze options relevant to Duplex
    // APDuplexRequiresFlippedMargin
    enum
    {
      FM_NO,
      FM_FALSE,
      FM_TRUE
    } flippedMargin = FM_NO;
    
    backside = cfGetBackSideOrientation(data);

    if (backside >= 0)
    {
      flippedMargin = (backside & 16 ? FM_TRUE :
		       (backside & 8 ? FM_FALSE :
			FM_NO));
      backside &= 7;

      // determine transformation requirements on the basis of backside orientation
      if(backside == CF_BACKSIDE_MANUAL_TUMBLE && header->Tumble)
      {
	pclmtoraster_data->swap_image_x = true;
       	pclmtoraster_data->swap_image_y = true;
       	pclmtoraster_data->swap_margin_x = true;
       	pclmtoraster_data->swap_margin_y = true;
       	if (flippedMargin == FM_TRUE)
	  pclmtoraster_data->swap_margin_y = false;
      }
      else if(backside == CF_BACKSIDE_ROTATED && !header->Tumble)
      {
	pclmtoraster_data->swap_image_x = true; 
	pclmtoraster_data->swap_image_y = true;
       	pclmtoraster_data->swap_margin_x = true;
       	pclmtoraster_data->swap_margin_y = true;
       	if (flippedMargin == FM_TRUE)
	  pclmtoraster_data->swap_margin_y = false;      
      }
      else if (backside == CF_BACKSIDE_FLIPPED)
      {
        if (header->Tumble)
        {
	  pclmtoraster_data->swap_image_x = true;
	  pclmtoraster_data->swap_margin_x = true;
	  pclmtoraster_data->swap_margin_y = true;
       	}
       	else
	  pclmtoraster_data->swap_image_y = true;
      
	if (flippedMargin == FM_FALSE)
	  pclmtoraster_data->swap_margin_y = !pclmtoraster_data->swap_margin_y;
      }
    }
  }

  // check for bi-level printing mode
  if ((val = cupsGetOption("print-color-mode", num_options, options)) != NULL &&
		  	   !strncasecmp(val, "bi-level", 8))
    pclmtoraster_data->bi_level = 1;

  cupsFreeOptions(num_options, options);

  strncpy(pclmtoraster_data->pageSizeRequested, header->cupsPageSizeName, 63);
  pclmtoraster_data->pageSizeRequested[63] = '\0';
  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterPCLmToRaster: Page size requested: %s.",
	       header->cupsPageSizeName);
  return 0;
}

//
// 'media_box_lookup()' - Helper function to look up MediaBox from a page
//                        object, walking parent nodes if needed (MediaBox is
//                        an inheritable attribute in PDF).
//

static bool					// O - true if found, false if not
media_box_lookup(pdfio_obj_t *object,		// I - Page object
		 float rect[4])			// O - MediaBox rectangle
{
  pdfio_rect_t	mediaBox;			// MediaBox value
  pdfio_dict_t	*dict;				// Current dictionary

  // Walk the page tree up through Parent nodes to find an inherited MediaBox
  while (object)
  {
    dict = pdfioObjGetDict(object);
    if (!dict)
      break;

    if (pdfioDictGetRect(dict, "MediaBox", &mediaBox))
    {
      rect[0] = mediaBox.x1;
      rect[1] = mediaBox.y1;
      rect[2] = mediaBox.x2;
      rect[3] = mediaBox.y2;
      return (true);
    }

    object = pdfioDictGetObj(dict, "Parent");
  }

  return (false);
}

//
// 'rotate_bitmap()' - Function to rotate a bitmap
//                     (assumed that bits-per-component of the bitmap is 8).
//

static unsigned char *		       // O - Output Bitmap
rotate_bitmap(unsigned char *src,    // I - Input string
	      unsigned char *dst,    // O - Destination string
	      unsigned int rotate,   // I - Rotate value (0, 90, 180, 270)
	      unsigned int height,   // I - Height of raster image in pixels
	      unsigned int width,    // I - Width of raster image in pixels
	      int rowsize,	     // I - Length of one row of pixels
	      char* colorspace,// I - Colorspace of input bitmap
	      cf_logfunc_t log,      // I - Log function
	      void *ld)		     // I - Aux. data for log function
{
  unsigned char *bp = src;
  unsigned char *dp = dst;
  unsigned char *temp = dst;

  if(rotate == 0)
    return (src);
  else if(rotate == 180)
  {	
    // rotate page 180 degree
    if (strcmp(colorspace, "/DeviceGray") == 0)
    {
      // 1 byte per pixel(because output is b&w & 1 colour is used)
      bp = src + height * rowsize - 1;
      dp = dst;
      for (unsigned int h = 0; h < height; h++)
	for (unsigned int w = 0; w < width; w++, bp--, dp++)
	  *dp = *bp;
    }  
    else if (strcmp(colorspace, "/DeviceCMYK") == 0)
    {
      // 4 bytes per pixel(because output is colour & 4 colours are used)
      bp = src + height * rowsize - 4;
      dp = dst;
      for (unsigned int h = 0; h < height; h ++)
      {
	for (unsigned int w = 0; w < width; w ++, bp -= 4, dp += 4)
	{
	  dp[0] = bp[0];
	  dp[1] = bp[1];
	  dp[2] = bp[2];
	  dp[3] = bp[3];
	}
      }
    }
    else if (strcmp(colorspace, "/DeviceRGB") == 0)
    {
      // 3 bytes per pixel(because output is colour & 3 colours are used)
      bp = src + height * rowsize - 3;
      dp = dst;
      for (unsigned int h = 0; h < height; h ++)
      {
	for (unsigned int w = 0; w < width; w ++, bp -= 3, dp += 3)
	{
	  dp[0] = bp[0];
	  dp[1] = bp[1];
	  dp[2] = bp[2];
	}
      }
    }
  }
  else if (rotate == 270)
  {
    // Rotate 270 degrees (Counter-clockwise)
    if (strcmp(colorspace, "/DeviceGray") == 0)
    {
      // 1 byte per pixel(because output is b&w & 1 colour is used)
      bp = src;
      dp = dst;
      for (unsigned int h = 0; h < height; h ++)
      {
        bp = src + (height - h) - 1;
        for (unsigned int w = 0; w < width; w ++, bp += height , dp ++)
          *dp = *bp;
      }
    }
    else if (strcmp(colorspace, "/DeviceCMYK") == 0)
    {
      // 4 bytes per pixel(because output is colour & 4 colours are used)
      for (unsigned int h = 0; h < height; h++)
      {
        bp = src + (height - h) * 4 - 4;
        for (unsigned int i = 0; i < width; i ++, bp += height * 4 , dp += 4)
	{
          dp[0] = bp[0];
          dp[1] = bp[1];
          dp[2] = bp[2];
          dp[3] = bp[3];
        }
      }
    }
    else if (strcmp(colorspace, "/DeviceRGB") == 0)
    {
      // 3 bytes per pixel(because output is colour & 3 colours are used)
      bp = src;
      dp = dst;
      for (unsigned int h = 0; h < height; h ++)
      {
        bp = src + (height - h) * 3 - 3;
        for (unsigned int i = 0; i < width; i ++, bp += height * 3 , dp += 3)
	{
          dp[0] = bp[0];
          dp[1] = bp[1];
          dp[2] = bp[2];
        }
      }
    }
  }
  else if (rotate == 90)
  {
    // Rotate 90 degrees (Clockwise)
    if (strcmp(colorspace, "/DeviceGray") == 0)
    {
      // 1 byte per pixel(because output is b&w & 1 colour is used)
      for (unsigned int h = 0; h < height; h ++)
      {
        bp = src + (width - 1) * height + h;
        for (unsigned int i = 0; i < width; i ++, bp -= height , dp ++)
          *dp = *bp;
      }
    }
    else if (strcmp(colorspace, "/DeviceCMYK") == 0)
    {
      // 4 bytes per pixel(because output is colour & 4 colours are used)
      for (unsigned int h = 0; h < height; h ++)
      {
        bp = src + (width - 1) * height * 4 + 4 * h;
        for (unsigned int i = 0; i < width; i ++, bp -= height * 4 , dp += 4)
	{
          dp[0] = bp[0];
          dp[1] = bp[1];
          dp[2] = bp[2];
          dp[3] = bp[3];
        }
      }
    }
    else if (strcmp(colorspace, "/DeviceRGB") == 0)
    {
      // 3 bytes per pixel(because output is colour & 3 colours are used)
      for (unsigned int h = 0; h < height; h ++)
      {
	bp = src + (width - 1) * height * 3 + 3 * h;
        for (unsigned int i = 0; i < width; i ++, bp -= height * 3 , dp += 3)
	{
          dp[0] = bp[0];
          dp[1] = bp[1];
          dp[2] = bp[2];
        }
      }
    }
  }
  else
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPCLmToRaster: Incorrect Rotate Value %d, not rotating",
		 rotate);
    return (src);
  }	  

  return (temp);
}

// 
// Color space conversion functions below, 
//
// This converts a line of pixels from the source color space 
// to the destination
//

static unsigned char*				  // O - output path
rgb_to_rgbw_line(unsigned char *src,		// I - source path
		 unsigned char *dst,		// I - output path(output of func)
		 unsigned int row,		// I - row value
		 unsigned int pixels,		// I - number of pixels
		 pclmtoraster_data_t *data)	// I - (unused) conversion data
{
  cfImageRGBToCMYK(src, dst, pixels);
  // Invert CMYK to get RGBW-like behavior (often needed for specific raster modes)
  for (unsigned int i = 0; i < 4 * pixels; i ++)
    dst[i] = ~dst[i];
  return (dst);
}

static unsigned char*				  // O - output Path
rgb_to_cmyk_line(unsigned char *src,		// I - source path
		 unsigned char *dst,		// I - output path(output of func)
		 unsigned int row,		// I - row value
		 unsigned int pixels,		// I - number of pixels
		 pclmtoraster_data_t *data)	// I - (unused) conversion data
{
  cfImageRGBToCMYK(src, dst, pixels);
  return (dst);
}

static unsigned char*				  // O - output Path
rgb_to_cmy_line(unsigned char *src,		// I - source path
		unsigned char *dst,		// I - output path(output of func)
		unsigned int row,		// I - row value
		unsigned int pixels,		// I - number of pixels
		pclmtoraster_data_t *data)	// I - (unused) conversion data
{
  cfImageRGBToCMY(src, dst, pixels);
  return (dst);
}

static unsigned char*				  // O - output Path
rgb_to_white_line(unsigned char *src,		// I - source path
		  unsigned char *dst,		// I - output path(output of func)
		  unsigned int row,		// I - row value
		  unsigned int pixels,		// I - number of pixels
		  pclmtoraster_data_t *data)	// I - conversion data
{
  if (data->header.cupsBitsPerColor != 1)
    cfImageRGBToWhite(src, dst, pixels);
  else
  {
    cfImageRGBToWhite(src, src, pixels);
    cfOneBitLine(src, dst, data->header.cupsWidth, row, data->bi_level);
  }
  return (dst);
}

static unsigned char*				  // O - output path
rgb_to_black_line(unsigned char *src,		// I - source path
		  unsigned char *dst,		// I - output path(output of func)
		  unsigned int row,		// I - row value
		  unsigned int pixels,		// I - number of pixels
		  pclmtoraster_data_t *data)	// I - conversion data
{
  if (data->header.cupsBitsPerColor != 1)
    cfImageRGBToBlack(src, dst, pixels);
  else
  {
    cfImageRGBToBlack(src, src, pixels);
    cfOneBitLine(src, dst, data->header.cupsWidth, row, data->bi_level);
  }
  return (dst);
}

static unsigned char*				  // O - output path
cmyk_to_rgb_line(unsigned char *src,		// I - source path
		 unsigned char *dst,		// I - output path(output of func)
		 unsigned int row,		// I - row value
		 unsigned int pixels,		// I - number of pixels
		 pclmtoraster_data_t *data)	// I - (unused) conversion data
{
  cfImageCMYKToRGB(src, dst, pixels);
  return (dst);
}

static unsigned char*				  // O - output path
cmyk_to_rgbw_line(unsigned char *src,		// I - source path
		  unsigned char *dst,		// I - output path(output of func)
		  unsigned int row,		// I - row value
		  unsigned int pixels,		// I - number of pixels
		  pclmtoraster_data_t *data)	// I - (unused) conversion data
{
  for (unsigned int i = 0; i < 4 * pixels; i ++)
    dst[i] = ~src[i];
  return (dst);
}

static unsigned char*				  // O - output path
cmyk_to_cmy_line(unsigned char *src,		// I - source path
		 unsigned char *dst,		// I - output path(output of func)
		 unsigned int row,		// I - row value
		 unsigned int pixels,		// I - number of pixels
		 pclmtoraster_data_t *data)	// I - (unused) conversion data
{
  // Converted first to RGB and then to cmy for better outputs.
  cfImageCMYKToRGB(src, src, pixels);
  cfImageRGBToCMY(src, dst, pixels);
  return (dst);
}

static unsigned char*				  // O - output path
cmyk_to_white_line(unsigned char *src,		// I - source path
		   unsigned char *dst,		// I - output path(output of func)
		   unsigned int row,		// I - row value
		   unsigned int pixels,		// I - number of pixels
		   pclmtoraster_data_t *data)	// I - conversion data
{
  if (data->header.cupsBitsPerColor != 1)
    cfImageCMYKToWhite(src, dst, pixels);
  else
  {
    cfImageCMYKToWhite(src, src, pixels);
    cfOneBitLine(src, dst, data->header.cupsWidth, row, data->bi_level);
  }
  return (dst);
}

static unsigned char*				  // O - output path
cmyk_to_black_line(unsigned char *src,		// I - source path
		   unsigned char *dst,		// I - output path(output of func)
		   unsigned int row,		// I - row value
		   unsigned int pixels,		// I - number of pixels
		   pclmtoraster_data_t *data)	// I - conversion data
{
  if (data->header.cupsBitsPerColor != 1)
    cfImageCMYKToBlack(src, dst, pixels);
  else
  {
    cfImageCMYKToBlack(src, src, pixels);
    cfOneBitLine(src, dst, data->header.cupsWidth, row, data->bi_level);
  }
  return (dst);
}

static unsigned char*				  // O - output path
gray_to_rgb_line(unsigned char *src,		// I - source path
		 unsigned char *dst,		// I - output path(output of func)
		 unsigned int row,		// I - row value
		 unsigned int pixels,		// I - number of pixels
		 pclmtoraster_data_t *data)	// I - (unused) conversion data
{
  cfImageWhiteToRGB(src, dst, pixels);
  return (dst);
}

static unsigned char*				  // O - output path
gray_to_rgbw_line(unsigned char *src,		// I - source path
		  unsigned char *dst,		// I - output path(output of func)
		  unsigned int row,		// I - row value
		  unsigned int pixels,		// I - number of pixels
		  pclmtoraster_data_t *data)	// I - (unused) conversion data
{
  cfImageWhiteToCMYK(src, dst, pixels);
  for (unsigned int i = 0; i < 4 * pixels; i ++)
    dst[i] = ~dst[i];
  return (dst);
}

static unsigned char*				  // O - output path
gray_to_cmyk_line(unsigned char *src,		// I - source path 
		  unsigned char *dst,		// I - output path(output of func)
		  unsigned int row,		// I - row value
		  unsigned int pixels,		// I - number of pixels
		  pclmtoraster_data_t *data)	// I - (unused) conversion data
{
  cfImageWhiteToCMYK(src, dst, pixels);
  return (dst);
}

static unsigned char*				  // O - output path
gray_to_cmy_line(unsigned char *src,		// I - source path
		 unsigned char *dst,		// I - output path(output of func)
		 unsigned int row,		// I - row value
		 unsigned int pixels,		// I - number of pixels
		 pclmtoraster_data_t *data)	// I - (unused) conversion data
{
  cfImageWhiteToCMY(src, dst, pixels);
  return (dst);
}

static unsigned char*				  // O - output path
gray_to_white_line(unsigned char *src,		// I - source path
		   unsigned char *dst,		// I - output path(output of func)
		   unsigned int row,		// I - row value
		   unsigned int pixels,		// I - number of pixels
		   pclmtoraster_data_t *data)	// I - conversion data
{
  if (data->header.cupsBitsPerColor != 1)
    return (src);
  cfOneBitLine(src, dst, data->header.cupsWidth, row, data->bi_level);
  return (dst);
}

static unsigned char*				  // O - output path
gray_to_black_line(unsigned char *src,		// I - source path
		   unsigned char *dst,		// I - output path(output of func)
		   unsigned int row,		// I - row value
		   unsigned int pixels,		// I - number of pixels
		   pclmtoraster_data_t *data)	// I - conversion data
{
  if (data->header.cupsBitsPerColor != 1)
    cfImageWhiteToBlack(src, dst, pixels);
  else
  {
    cfImageWhiteToBlack(src, src, pixels);
    cfOneBitLine(src, dst, data->header.cupsWidth, row, data->bi_level);
  }
  return (dst);
}

static unsigned char*				  // O - ouptut path
convert_cspace_no_op(unsigned char *src,	// I - source path
		     unsigned char *dst,	// I - output path (output of func)
		     unsigned int row,		// I - row value
		     unsigned int pixels,	// I - number of pixels
		     pclmtoraster_data_t *data)	// I - (unused) conversion data
{
  return (src);
}

//
// 'convert_line()' - Function to convert colorspace and bits-per-pixel
//                    of a single line of raster data.
//

static unsigned char *			// O - Output string
convert_line(unsigned char 	*src,	// I - Input line
	     unsigned char 	*dst,	// O - Destination string
	     unsigned char 	*buf,	// I - Buffer string
	     unsigned int 	row,	// I - Current Row
	     unsigned int 	plane,	// I - Plane/Band
	     pclmtoraster_data_t *data,
	     convert_cspace_func convertcspace)
{
  //
  // Use only convertcspace if conversion of bits and conversion of color order
  // is not required, or if dithering is required, for faster processing of
  // raster output.
  //

  unsigned int pixels = data->header.cupsWidth;
  if ((data->header.cupsBitsPerColor == 1 &&
       data->header.cupsNumColors == 1) ||
      (data->header.cupsBitsPerColor == 8 &&
       data->header.cupsColorOrder == CUPS_ORDER_CHUNKED))
    dst = convertcspace(src, dst, row, pixels, data);
  else
  {
    // Handle bit depth conversion if necessary
    for (unsigned int i = 0; i < pixels; i ++)
    {
      unsigned char pixelBuf1[MAX_BYTES_PER_PIXEL];
      unsigned char pixelBuf2[MAX_BYTES_PER_PIXEL];
      unsigned char *pb;
      pb = convertcspace(src + i * data->numcolors, pixelBuf1, row, 1, data);
      pb = cfConvertBits(pb, pixelBuf2, i, row, data->header.cupsNumColors,
			 data->header.cupsBitsPerColor);
      cfWritePixel(dst, plane, i, pb, data->header.cupsNumColors,
		   data->header.cupsBitsPerColor, data->header.cupsColorOrder);
    }
  }
  return (dst);
}


//
// 'convert_reverse_line()' - Function to convert colorspace and bits-per-pixel
//                            of a single line of raster data and reverse the
//                            line.
//

static unsigned char *					// O - Output string
convert_reverse_line(unsigned char	*src,		// I - Input line
		     unsigned char	*dst,		// O - Destination
		                                        //     string
		     unsigned char	*buf,		// I - Buffer string
		     unsigned int	row,		// I - Current Row
		     unsigned int	plane,		// I - Plane/Band
		     pclmtoraster_data_t *data,		// I - pclmtoraster
							//     filter data
		     convert_cspace_func convertcspace)	// I - Function for
							//     conversion of
							//     colorspace
{
  //
  // Use only convertcspace if conversion of bits and conversion of color order
  // is not required, or if dithering is required, for faster processing of
  // raster output.
  //
  
  unsigned int pixels = data->header.cupsWidth;
  if (data->header.cupsBitsPerColor == 1 && data->header.cupsNumColors == 1)
  {
    // Reverse 1-bit line
    buf = convertcspace(src, buf, row, pixels, data);
    dst = cfReverseOneBitLine(buf, dst, pixels, data->bytesPerLine);
  }
  else if (data->header.cupsBitsPerColor == 8 &&
	   data->header.cupsColorOrder == CUPS_ORDER_CHUNKED)
  {
    unsigned char *dp = dst;
    // Assign each pixel of buf to dst in the reverse order.
    buf = convertcspace(src, buf, row, pixels, data) +
      (data->header.cupsWidth - 1) * data->header.cupsNumColors;
    for (unsigned int i = 0; i < pixels;
	 i ++, buf-=data->header.cupsNumColors, dp+=data->header.cupsNumColors)
      for (unsigned int j = 0; j < data->header.cupsNumColors; j ++)
	dp[j] = buf[j];
  }
  else
  {
    // General reverse with bit conversion
    for (unsigned int i = 0; i < pixels; i ++)
    {
      unsigned char pixelBuf1[MAX_BYTES_PER_PIXEL];
      unsigned char pixelBuf2[MAX_BYTES_PER_PIXEL];
      unsigned char *pb;
      pb = convertcspace(src + (pixels - i - 1) * (data->numcolors), pixelBuf1,
			 row, 1, data);
      pb = cfConvertBits(pb, pixelBuf2, i, row, data->header.cupsNumColors,
			 data->header.cupsBitsPerColor);
      cfWritePixel(dst, plane, i, pb, data->header.cupsNumColors,
		   data->header.cupsBitsPerColor, data->header.cupsColorOrder);
    }
  }
  return (dst);
}

//
// 'select_convert_func()' - Select the appropriate conversion function 
// 			     based on input/output color spaces
//

static void					   // O - Exit status
select_convert_func(int			pgno,	 // I - Page number
		    cf_logfunc_t	log,	 // I - Log function
		    void		*ld,	 // I - Aux. data for log
						 //     function
		    pclmtoraster_data_t	*data,	 // I - pclmtoraster filter
						 //     data
		    pclm_conversion_function_t *convert)// I - Conversion function
{
  // Set rowsize and numcolors based on colorspace of raster data
  cups_page_header_t header = data->header;
  char *colorspace = data->colorspace;
  if (strcmp(colorspace, "/DeviceRGB") == 0)
  {
    data->rowsize = (size_t)header.cupsWidth * 3;
    data->numcolors = 3;
  }
  else if (strcmp(colorspace, "/DeviceCMYK") == 0)
  {
    data->rowsize = (size_t)header.cupsWidth * 4;
    data->numcolors = 4;
  }
  else if (strcmp(colorspace, "/DeviceGray") == 0)
  {
    data->rowsize = (size_t)header.cupsWidth;
    data->numcolors = 1;
  }
  else
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPCLmToRaster: Colorspace %s not supported, "
		 "defaulting to /deviceRGB",
		 colorspace);
    strcpy(data->colorspace, "/DeviceRGB");  
    data->rowsize = (size_t)header.cupsWidth * 3;
    data->numcolors = 3;
  }

  convert->convertcspace = convert_cspace_no_op; //Default function
  // Select convertcspace function
  switch (header.cupsColorSpace)
  {
    case CUPS_CSPACE_K:
  	if (strcmp(colorspace, "/DeviceRGB") == 0)
	  convert->convertcspace = rgb_to_black_line;
  	else if (strcmp(colorspace, "/DeviceCMYK") == 0)
	  convert->convertcspace = cmyk_to_black_line;
  	else if (strcmp(colorspace, "/DeviceGray") == 0)
	  convert->convertcspace = gray_to_black_line;
	break;
    case CUPS_CSPACE_W:
    case CUPS_CSPACE_SW:
  	if (strcmp(colorspace, "/DeviceRGB") == 0)
	  convert->convertcspace = rgb_to_white_line;
  	else if (strcmp(colorspace, "/DeviceCMYK") == 0)
	  convert->convertcspace = cmyk_to_white_line;
	else if (strcmp(colorspace, "/DeviceGray") == 0)
	  convert->convertcspace = gray_to_white_line;
	break;
    case CUPS_CSPACE_CMY:
  	if (strcmp(colorspace, "/DeviceRGB") == 0)
	  convert->convertcspace = rgb_to_cmy_line;
  	else if (strcmp(colorspace, "/DeviceCMYK") == 0)
	  convert->convertcspace = cmyk_to_cmy_line;
  	else if (strcmp(colorspace, "/DeviceGray") == 0)
	  convert->convertcspace = gray_to_cmy_line;
	break;
    case CUPS_CSPACE_CMYK:
  	if (strcmp(colorspace, "/DeviceRGB") == 0)
	  convert->convertcspace = rgb_to_cmyk_line;
  	else if (strcmp(colorspace, "/DeviceGray") == 0)
	  convert->convertcspace = gray_to_cmyk_line;
	break;
    case CUPS_CSPACE_RGBW:
  	if (strcmp(colorspace, "/DeviceRGB") == 0)
	  convert->convertcspace = rgb_to_rgbw_line;
  	else if (strcmp(colorspace, "/DeviceCMYK") == 0)
	  convert->convertcspace = cmyk_to_rgbw_line;
  	else if (strcmp(colorspace, "/DeviceGray") == 0)
	  convert->convertcspace = gray_to_rgbw_line;
	break;
    case CUPS_CSPACE_RGB:
    case CUPS_CSPACE_ADOBERGB:
    case CUPS_CSPACE_SRGB:
    default:
  	if (strcmp(colorspace, "/DeviceCMYK") == 0)
	  convert->convertcspace = cmyk_to_rgb_line;
  	else if (strcmp(colorspace, "/DeviceGray") == 0)
	  convert->convertcspace = gray_to_rgb_line;
	break;
  }

  // Select convertline function
  if (header.Duplex && (pgno & 1) && data->swap_image_x)
    convert->convertline = convert_reverse_line;
  else
    convert->convertline = convert_line;
}


typedef struct
{
  pdfio_obj_t   *image;
  double        sx;
  double        sy;
  double        tx;
  double        ty;
  int           width;
  int           height;
  int           bpc;
  char          colorspace[64];
  unsigned char *pixels;
  size_t        pixel_bytes;
} pclm_strip_t;

typedef struct
{
  pclm_strip_t *strips;
  size_t       num_strips;
  size_t       cap_strips;
  int          has_placement;
} pclm_page_layout_t;

static void
free_pclm_layout(pclm_page_layout_t *layout)
{
  if (!layout)
    return;
  for (size_t i = 0; i < layout->num_strips; i++)
    free(layout->strips[i].pixels);
  free(layout->strips);
  layout->strips = NULL;
  layout->num_strips = 0;
  layout->cap_strips = 0;
}

static bool
append_pclm_strip(pclm_page_layout_t *layout,
                  pdfio_obj_t        *image,
                  double             sx,
                  double             sy,
                  double             tx,
                  double             ty)
{
  if (layout->num_strips == layout->cap_strips)
  {
    size_t ncap = layout->cap_strips ? layout->cap_strips * 2 : 16;
    pclm_strip_t *tmp = (pclm_strip_t *)realloc(layout->strips, ncap * sizeof(pclm_strip_t));
    if (!tmp)
      return (false);
    layout->strips = tmp;
    layout->cap_strips = ncap;
  }
  pclm_strip_t *st = &layout->strips[layout->num_strips++];
  memset(st, 0, sizeof(*st));
  st->image = image;
  st->sx = sx;
  st->sy = sy;
  st->tx = tx;
  st->ty = ty;
  return (true);
}

static void
mul_ctm(double dst[6], const double a[6], const double b[6])
{
  double r[6];
  r[0] = a[0] * b[0] + a[1] * b[2];
  r[1] = a[0] * b[1] + a[1] * b[3];
  r[2] = a[2] * b[0] + a[3] * b[2];
  r[3] = a[2] * b[1] + a[3] * b[3];
  r[4] = a[4] * b[0] + a[5] * b[2] + b[4];
  r[5] = a[4] * b[1] + a[5] * b[3] + b[5];
  memcpy(dst, r, sizeof(r));
}

static bool
collect_fallback_strip(pdfio_dict_t *dict, const char *key, void *cb_data)
{
  pclm_page_layout_t *layout = (pclm_page_layout_t *)cb_data;
  pdfio_obj_t *image = pdfioDictGetObj(dict, key);
  const char *subtype = image ? pdfioObjGetSubtype(image) : NULL;
  if (!subtype || strcmp(subtype, "Image"))
    return (true);
  return (append_pclm_strip(layout, image, 0.0, 0.0, 0.0, 0.0));
}

static bool
parse_content_stream_strips(pdfio_obj_t        *page,
                            pdfio_dict_t       *xobjects,
                            pclm_page_layout_t *layout)
{
  size_t nstreams = pdfioPageGetNumStreams(page);
  if (nstreams == 0)
  {
    if (xobjects)
      pdfioDictIterateKeys(xobjects, collect_fallback_strip, layout);
    return (true);
  }

  layout->has_placement = 1;
  double ctm_stack[32][6];
  int depth = 0;
  ctm_stack[0][0] = 1.0; ctm_stack[0][1] = 0.0;
  ctm_stack[0][2] = 0.0; ctm_stack[0][3] = 1.0;
  ctm_stack[0][4] = 0.0; ctm_stack[0][5] = 0.0;

  double nums[16];
  int n_nums = 0;
  char last_name[512] = "";
  char tok[512];

  for (size_t s = 0; s < nstreams; s++)
  {
    pdfio_stream_t *st = pdfioPageOpenStream(page, s, true);
    if (!st)
      continue;
    while (pdfioStreamGetToken(st, tok, sizeof(tok)))
    {
      if (tok[0] == '/')
      {
        snprintf(last_name, sizeof(last_name), "%s", tok);
        n_nums = 0;
      }
      else if (!strcmp(tok, "q"))
      {
        if (depth < 31)
        {
          memcpy(ctm_stack[depth + 1], ctm_stack[depth], sizeof(ctm_stack[0]));
          depth++;
        }
        n_nums = 0;
      }
      else if (!strcmp(tok, "Q"))
      {
        if (depth > 0)
          depth--;
        n_nums = 0;
      }
      else if (!strcmp(tok, "cm"))
      {
        if (n_nums >= 6)
        {
          double m[6] = { nums[n_nums - 6], nums[n_nums - 5], nums[n_nums - 4],
                        nums[n_nums - 3], nums[n_nums - 2], nums[n_nums - 1] };
          mul_ctm(ctm_stack[depth], m, ctm_stack[depth]);
        }
        n_nums = 0;
      }
      else if (!strcmp(tok, "Do"))
      {
        if (last_name[0] == '/' && xobjects)
        {
          pdfio_obj_t *img = pdfioDictGetObj(xobjects, last_name + 1);
          const char *subtype = img ? pdfioObjGetSubtype(img) : NULL;
          if (subtype && !strcmp(subtype, "Image"))
          {
            if (!append_pclm_strip(layout, img,
                                   ctm_stack[depth][0], ctm_stack[depth][3],
                                   ctm_stack[depth][4], ctm_stack[depth][5]))
            {
              pdfioStreamClose(st);
              return (false);
            }
          }
        }
        last_name[0] = '\0';
        n_nums = 0;
      }
      else
      {
        char *endp = NULL;
        double val = strtod(tok, &endp);
        if (endp && endp != tok && *endp == '\0')
        {
          if (n_nums < 16)
            nums[n_nums++] = val;
        }
        else
        {
          n_nums = 0;
        }
      }
    }
    pdfioStreamClose(st);
  }
  return (true);
}

typedef struct
{
  pclm_page_layout_t *layout;
  bool valid;
} pclm_xobject_check_t;

static bool
validate_unreferenced_xobject(pdfio_dict_t *dict, const char *key, void *cb_data)
{
  pclm_xobject_check_t *chk = (pclm_xobject_check_t *)cb_data;
  pdfio_obj_t *image = pdfioDictGetObj(dict, key);
  const char *subtype = image ? pdfioObjGetSubtype(image) : NULL;
  if (!subtype || strcmp(subtype, "Image"))
    return (true);

  for (size_t i = 0; i < chk->layout->num_strips; i++)
  {
    if (chk->layout->strips[i].image == image)
      return (true);
  }

  pdfio_stream_t *img_str = pdfioObjOpenStream(image, true);
  if (!img_str)
  {
    chk->valid = false;
    return (false);
  }
  unsigned char buf[4096];
  ssize_t n;
  while ((n = pdfioStreamRead(img_str, buf, sizeof(buf))) > 0)
    ;
  if (!pdfioStreamClose(img_str) || n < 0)
  {
    chk->valid = false;
    return (false);
  }
  return (true);
}

static bool
decode_pclm_strip(pclm_strip_t *st)
{
  pdfio_dict_t *imgdict = pdfioObjGetDict(st->image);
  if (!imgdict)
    return (false);

  const char *cs = pdfioDictGetName(imgdict, "ColorSpace");
  if (cs)
    snprintf(st->colorspace, sizeof(st->colorspace), "/%s", cs);
  else
    snprintf(st->colorspace, sizeof(st->colorspace), "/DeviceRGB");

  st->width = (int)pdfioDictGetNumber(imgdict, "Width");
  st->height = (int)pdfioDictGetNumber(imgdict, "Height");
  st->bpc = (int)pdfioDictGetNumber(imgdict, "BitsPerComponent");
  if (st->bpc <= 0)
    st->bpc = 8;

  pdfio_stream_t *img_str = pdfioObjOpenStream(st->image, true);
  if (!img_str)
    return (false);

  unsigned char buffer[8192];
  ssize_t bytes;
  while ((bytes = pdfioStreamRead(img_str, buffer, sizeof(buffer))) > 0)
  {
    if ((size_t)bytes > SIZE_MAX - st->pixel_bytes)
    {
      pdfioStreamClose(img_str);
      return (false);
    }
    unsigned char *tmp = (unsigned char *)realloc(st->pixels, st->pixel_bytes + (size_t)bytes);
    if (!tmp)
    {
      pdfioStreamClose(img_str);
      return (false);
    }
    st->pixels = tmp;
    memcpy(st->pixels + st->pixel_bytes, buffer, (size_t)bytes);
    st->pixel_bytes += (size_t)bytes;
  }

  if (!pdfioStreamClose(img_str) || bytes < 0)
    return (false);

  int bpp = !strcmp(st->colorspace, "/DeviceCMYK") ? 4 :
            (!strcmp(st->colorspace, "/DeviceGray") ? 1 : 3);
  if (st->width <= 0 || st->height <= 0 ||
      (size_t)st->width > SIZE_MAX / (size_t)bpp ||
      (size_t)st->height > SIZE_MAX / ((size_t)st->width * (size_t)bpp) ||
      st->pixel_bytes < (size_t)st->width * (size_t)st->height * (size_t)bpp)
    return (false);

  return (true);
}

//
// 'out_page()' - Function to convert a single page of raster-only PDF/PCLm
//                input to CUPS/PWG Raster.
//

static int				  // O - Exit status
out_page(cups_raster_t*	 raster, 	// I - Raster stream
	 pdfio_obj_t* 	 page,		// I - PDFio Page Object
	 int		 pgno,		// I - Page number
	 cf_logfunc_t    log,		// I - Log function
	 void*		 ld,		// I - Aux. data for log function
	 pclmtoraster_data_t *data,	// I - pclmtoraster filter data
	 cf_filter_data_t *filter_data,	// I - filter data
	 pclm_conversion_function_t *convert)// I - Conversion functions
{
  int                   i;
  long long		rotate = 0;
  float			paperdimensions[2], margins[4], l, swap;
  int			temp = 0;
  float 		mediaBox[4];
  unsigned char 	*colordata = NULL,
			*lineBuf = NULL,
			*line = NULL,
			*dp = NULL;


  // Check if page is rotated.
  pdfio_dict_t *pageDict = pdfioObjGetDict(page);
  if(pdfioDictGetNumber(pageDict, "Rotate"))
  {
    rotate = pdfioDictGetNumber(pageDict, "Rotate");

    // rotate_bitmap() only implements 90/180/270; for any other value it logs
    // and returns its *source* pointer unchanged, instead of the destination
    // buffer the caller allocated. The caller below cannot tell the two
    // cases apart (both look like "rotate_bitmap succeeded"): it frees the
    // source, keeps using the now-dangling pointer, and frees it a second
    // time at the end of this function. Reject the page here, before that
    // allocate/rotate/free sequence ever runs, the same way an invalid
    // mediaBox is rejected a few lines below.
    if (rotate != 0 && rotate != 90 && rotate != 180 && rotate != 270)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterPCLmToRaster: Page %d has an unsupported /Rotate "
		   "value %lld", pgno + 1, rotate);
      return (1);
    }
  }

  // Get pagesize by the mediabox key of the page.
  if (!media_box_lookup(page, mediaBox))
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPCLmToRaster: PDF page %d doesn't contain a valid mediaBox",
		 pgno + 1);
    return (1);
  }
  else
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterPCLmToRaster: mediaBox = [%f %f %f %f]: ",
		 mediaBox[0], mediaBox[1], mediaBox[2], mediaBox[3]);
    l = mediaBox[2] - mediaBox[0];
    if (l < 0)
      l = -l;
    if (rotate == 90 || rotate == 270)
    {
      data->header.cupsPageSize[1] = (float)l;
      data->header.PageSize[1] = (unsigned)l;
    }
    else
    {
      data->header.cupsPageSize[0] = (float)l;
      data->header.PageSize[0] = (unsigned)l;
    }
    l = mediaBox[3] - mediaBox[1];
    if (l < 0)
      l = -l;
    if (rotate == 90 || rotate == 270)
    {
      data->header.cupsPageSize[0] = (float)l;
      data->header.PageSize[0] = (unsigned)l;
    }
    else
    {
      data->header.cupsPageSize[1] = (float)l;
      data->header.PageSize[1] = (unsigned)l;
    }
  }

  memset(paperdimensions, 0, sizeof(paperdimensions));
  for (i = 0; i < 4; i ++)
    margins[i] = -1.0;
  if (filter_data != NULL)
  {
    cfGetPageDimensions(filter_data->printer_attrs, filter_data->job_attrs,
			filter_data->num_options, filter_data->options,
			&(data->header), 0,
			&(paperdimensions[0]), &(paperdimensions[1]),
			&(margins[0]), &(margins[1]),
			&(margins[2]), &(margins[3]), NULL, NULL);

    cfSetPageDimensionsToDefault(&(paperdimensions[0]), &(paperdimensions[1]),
				 &(margins[0]), &(margins[1]),
				 &(margins[2]), &(margins[3]),
				 log, ld);

    if (data->outformat != CF_FILTER_OUT_FORMAT_CUPS_RASTER)
      memset(margins, 0, sizeof(margins));
  }
  else
  {
    for (int i = 0; i < 2; i ++)
      paperdimensions[i] = data->header.PageSize[i];
    if (data->header.cupsImagingBBox[3] > 0.0)
    {
      // Set margins if we have a bounding box defined ...
      if (data->outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER)
      {
	margins[0] = data->header.cupsImagingBBox[0];
	margins[1] = data->header.cupsImagingBBox[1];
	margins[2] = paperdimensions[0] - data->header.cupsImagingBBox[2];
	margins[3] = paperdimensions[1] - data->header.cupsImagingBBox[3];
      }
    }
    else
      // ... otherwise use zero margins
      for (int i = 0; i < 4; i ++)
	margins[i] = 0.0;
  }

  if (data->header.Duplex && (pgno & 1))
  {
    // backside: change margin if needed
    if (data->swap_margin_x)
    {
      swap = margins[2]; margins[2] = margins[0]; margins[0] = swap;
    }
    if (data->swap_margin_y)
    {
      swap = margins[3]; margins[3] = margins[1]; margins[1] = swap;
    }
  }

  // write page header
  for (int i = 0; i < 2; i ++)
  {
    data->header.cupsPageSize[i] = paperdimensions[i];
    data->header.PageSize[i] = (unsigned int)(data->header.cupsPageSize[i] +
					      0.5);
    if (data->outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER)
      data->header.Margins[i] = margins[i] + 0.5;
    else
      data->header.Margins[i] = 0;
  }
  if (data->outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER)
  {
    data->header.cupsImagingBBox[0] = margins[0];
    data->header.cupsImagingBBox[1] = margins[1];
    data->header.cupsImagingBBox[2] = paperdimensions[0] - margins[2];
    data->header.cupsImagingBBox[3] = paperdimensions[1] - margins[3];
    for (int i = 0; i < 4; i ++)
      data->header.ImagingBoundingBox[i] =
	(unsigned int)(data->header.cupsImagingBBox[i] + 0.5);
  }
  else
  {
    for (int i = 0; i < 4; i ++)
    {
      data->header.cupsImagingBBox[i] = 0.0;
      data->header.ImagingBoundingBox[i] = 0;
    }
  }

  data->header.cupsWidth = 0;
  data->header.cupsHeight = 0;

  // Parse page content stream for XObject image placements (or fallback if no stream)
  pdfio_dict_t *resources = pdfioDictGetDict(pdfioObjGetDict(page), "Resources");
  pdfio_dict_t *xobjects = pdfioDictGetDict(resources, "XObject");

  data->pixel_count = 0;
  data->bitmap = NULL;
  data->image_error = 0;
  data->colorspace[0] = '\0';

  pclm_page_layout_t layout = {0};
  pclm_xobject_check_t xchk = { &layout, true };
  if (!parse_content_stream_strips(page, xobjects, &layout))
  {
    free_pclm_layout(&layout);
    return (1);
  }
  if (xobjects)
  {
    pdfioDictIterateKeys(xobjects, validate_unreferenced_xobject, &xchk);
    if (!xchk.valid)
    {
      free_pclm_layout(&layout);
      return (1);
    }
  }

  bool has_rgb = false, has_cmyk = false, has_gray = false;
  double scale_x = 0.0, scale_y = 0.0;
  int max_w = 0, sum_h = 0;

  for (size_t si = 0; si < layout.num_strips; si++)
  {
    if (!decode_pclm_strip(&layout.strips[si]))
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
                   "cfFilterPCLmToRaster: Unable to read image streams on page %d",
                   pgno + 1);
      free_pclm_layout(&layout);
      return (1);
    }
    pclm_strip_t *st = &layout.strips[si];
    if (!strcmp(st->colorspace, "/DeviceCMYK"))
      has_cmyk = true;
    else if (!strcmp(st->colorspace, "/DeviceGray"))
      has_gray = true;
    else
      has_rgb = true;

    if (st->width > max_w)
      max_w = st->width;
    sum_h += st->height;
    if (scale_x <= 0.0 && st->sx > 0.0 && st->sy > 0.0)
    {
      scale_x = (double)st->width / st->sx;
      scale_y = (double)st->height / st->sy;
    }
  }

  if (has_cmyk)
    snprintf(data->colorspace, sizeof(data->colorspace), "/DeviceCMYK");
  else if (has_rgb || !has_gray)
    snprintf(data->colorspace, sizeof(data->colorspace), "/DeviceRGB");
  else
    snprintf(data->colorspace, sizeof(data->colorspace), "/DeviceGray");

  int out_bpp = !strcmp(data->colorspace, "/DeviceCMYK") ? 4 :
                (!strcmp(data->colorspace, "/DeviceGray") ? 1 : 3);

  if (layout.num_strips > 0)
  {
    int page_w = max_w;
    int page_h = sum_h;
    double media_w = mediaBox[2] - mediaBox[0];
    double media_h = mediaBox[3] - mediaBox[1];
    if (layout.has_placement && scale_x > 0.0 && scale_y > 0.0 &&
        media_w > 0.0 && media_h > 0.0)
    {
      double mw = media_w * scale_x + 0.5;
      double mh = media_h * scale_y + 0.5;
      if (mw > INT_MAX || mh > INT_MAX)
      {
        free_pclm_layout(&layout);
        return (1);
      }
      if (mw >= 1.0 && mh >= 1.0)
      {
        page_w = (int)mw;
        page_h = (int)mh;
      }
    }

    if ((size_t)page_w > SIZE_MAX / (size_t)out_bpp ||
        (size_t)page_h > SIZE_MAX / ((size_t)page_w * (size_t)out_bpp) ||
        (size_t)page_w * (size_t)page_h * (size_t)out_bpp > (size_t)INT_MAX)
    {
      free_pclm_layout(&layout);
      return (1);
    }

    size_t total_bytes = (size_t)page_w * (size_t)page_h * (size_t)out_bpp;
    data->bitmap = (unsigned char *)malloc(total_bytes);
    if (!data->bitmap)
    {
      free_pclm_layout(&layout);
      return (1);
    }
    memset(data->bitmap, has_cmyk ? 0x00 : 0xff, total_bytes);
    data->pixel_count = (int)total_bytes;
    data->header.cupsWidth = (unsigned)page_w;
    data->header.cupsHeight = (unsigned)page_h;

    int cur_y = 0;
    for (size_t si = 0; si < layout.num_strips; si++)
    {
      pclm_strip_t *st = &layout.strips[si];
      int dst_x = 0, dst_y = cur_y;
      cur_y += st->height;
      if (layout.has_placement && scale_x > 0.0 && scale_y > 0.0 &&
          st->sx > 0.0 && st->sy > 0.0)
      {
        double dx = (st->tx - mediaBox[0]) * scale_x + 0.5;
        double dy = (mediaBox[3] - (st->ty + st->sy)) * scale_y + 0.5;
        // Off-page strips draw nothing, and their offsets may not fit in an int
        if (!(dx > -st->width && dx < page_w &&
              dy > -st->height && dy < page_h))
          continue;
        dst_x = (int)dx;
        dst_y = (int)dy;
      }

      int src_bpp = !strcmp(st->colorspace, "/DeviceCMYK") ? 4 :
                    (!strcmp(st->colorspace, "/DeviceGray") ? 1 : 3);
      for (int row = 0; row < st->height; row++)
      {
        int py = dst_y + row;
        if (py < 0 || py >= page_h)
          continue;
        const unsigned char *srow = st->pixels + (size_t)row * (size_t)st->width * (size_t)src_bpp;
        unsigned char *drow = data->bitmap + (size_t)py * (size_t)page_w * (size_t)out_bpp;
        for (int col = 0; col < st->width; col++)
        {
          int px = dst_x + col;
          if (px < 0 || px >= page_w)
            continue;
          const unsigned char *sp = srow + (size_t)col * (size_t)src_bpp;
          unsigned char *dstp = drow + (size_t)px * (size_t)out_bpp;
          if (src_bpp == out_bpp)
            memcpy(dstp, sp, (size_t)out_bpp);
          else if (src_bpp == 1 && out_bpp == 3)
          {
            dstp[0] = dstp[1] = dstp[2] = sp[0];
          }
          else if (src_bpp == 1 && out_bpp == 4)
          {
            dstp[0] = dstp[1] = dstp[2] = 0;
            dstp[3] = 255 - sp[0];
          }
          else if (src_bpp == 3 && out_bpp == 4)
          {
            unsigned char c = 255 - sp[0], m = 255 - sp[1], y = 255 - sp[2];
            unsigned char k = c < m ? (c < y ? c : y) : (m < y ? m : y);
            dstp[0] = c - k; dstp[1] = m - k; dstp[2] = y - k; dstp[3] = k;
          }
        }
      }
    }
  }
  free_pclm_layout(&layout);

  // Swap width and height in landscape images
  if(rotate == 270 || rotate == 90)
  {
    temp = data->header.cupsHeight;
    data->header.cupsHeight = data->header.cupsWidth;
    data->header.cupsWidth = temp;
  }
	
  data->bytesPerLine = data->header.cupsBytesPerLine =
    (data->header.cupsBitsPerPixel * data->header.cupsWidth + 7) / 8;
  if (data->header.cupsColorOrder == CUPS_ORDER_BANDED)
    data->header.cupsBytesPerLine *= data->header.cupsNumColors;

  if (!cupsRasterWriteHeader(raster, &(data->header)))
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPCLmToRaster: Can't write page %d header", pgno + 1);
    return (1);
  }

  // Select convertline and convertscpace function
  select_convert_func(pgno, log, ld, data, convert);

  //
  // data->bitmap only holds as many bytes as process_image() actually
  // read from the PDF image stream(s) (data->pixel_count), but
  // rotate_bitmap() and the pixel-conversion loop below both walk it
  // using the page's *declared* geometry (data->rowsize *
  // cupsHeight, via data->header.cupsWidth/cupsHeight and the
  // selected colorspace). A PDF that declares a larger image than it
  // actually supplies reaches a heap-buffer-overflow read (and, after
  // rotation, a write) past the end of that allocation. Reject the
  // page instead of trusting the declared dimensions over what was
  // actually decoded.
  //

  if (data->header.cupsHeight > 0 && data->rowsize > 0 &&
      (size_t)data->pixel_count <
      (size_t)data->rowsize * (size_t)data->header.cupsHeight)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPCLmToRaster: Page %d's image stream(s) supplied "
		 "fewer bytes (%d) than its declared dimensions require",
		 pgno + 1, data->pixel_count);
    free(data->bitmap);
    data->bitmap = NULL;
    data->pixel_count = 0;
    return (1);
  }

  // If page is to be swapped in both x and y, rotate it by 180 degress
  if (data->header.Duplex && (pgno & 1) && data->swap_image_y &&
      data->swap_image_x)
  {
    rotate = (rotate + 180) % 360;
    data->swap_image_y = false;
    data->swap_image_x = false;
  }

  // Rotate Bitmap
  if (rotate)
  {
    unsigned char *bitmap2 = (unsigned char *) malloc(data->pixel_count);
    if (bitmap2 == NULL)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterPCLmToRaster: Unable to allocate rotation buffer "
		   "for page %d", pgno + 1);
      return (1);
    }
    bitmap2 = rotate_bitmap(data->bitmap, bitmap2, rotate,
			    data->header.cupsHeight,
			    data->header.cupsWidth, data->rowsize,
			    data->colorspace, log, ld);
    free(data->bitmap);
    data->bitmap = bitmap2;
  }

  colordata = data->bitmap;

  // Write page image
  lineBuf = (unsigned char *)malloc(data->bytesPerLine * sizeof(unsigned char));
  line = (unsigned char *)malloc(data->bytesPerLine * sizeof(unsigned char));
  if (lineBuf == NULL || line == NULL)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPCLmToRaster: Unable to allocate line buffers for "
		 "page %d", pgno + 1);
    free(lineBuf);
    free(line);
    return (1);
  }

  if (data->header.Duplex && (pgno & 1) && data->swap_image_y)
  {
    for (unsigned int plane = 0; plane < data->nplanes; plane ++)
    {
      unsigned char *bp = colordata +
	(data->header.cupsHeight - 1) * (data->rowsize);
      for (unsigned int h = data->header.cupsHeight; h > 0; h--)
      {
        for (unsigned int band = 0; band < data->nbands; band ++)
	{
          dp = convert->convertline(bp, line, lineBuf, h - 1, plane + band,
				    data, convert->convertcspace);
          cupsRasterWritePixels(raster, dp, data->bytesPerLine);
        }
        bp -= data->rowsize;
      }
    }
  }
  else
  {
    for (unsigned int plane = 0; plane < data->nplanes; plane ++)
    {
      unsigned char *bp = colordata;
      for (unsigned int h = 0; h < data->header.cupsHeight; h ++)
      {
        for (unsigned int band = 0; band < data->nbands; band ++)
	{
          dp = convert->convertline(bp, line, lineBuf, h, plane + band,
				    data, convert->convertcspace);
          cupsRasterWritePixels(raster, dp, data->bytesPerLine);
        }
        bp += data->rowsize;
      }
    }
  }
  free(lineBuf);
  free(line);
  free(data->bitmap);
  data->bitmap = NULL;
  data->pixel_count = 0;

  return (0);
}

//
// 'cfFilterPCLmToRaster()' - Filter function to convert raster-only PDF/PCLm
//                            input to CUPS/PWG Raster output.
//

int					    // O - Error status
cfFilterPCLmToRaster(int inputfd,         // I - File descriptor input stream
		     int outputfd,        // I - File descriptor output stream
		     int inputseekable,   // I - Is input stream seekable?
					  //     (unused)
		     cf_filter_data_t *data, // I - Job and printer data
		     void *parameters)    // I - Filter-specific parameters
					  //     (unused)
{
  cf_filter_out_format_t outformat;
  FILE			*inputfp;		// Input file pointer
  int			fd = 0;			// Copy file descriptor
  char			*filename,		// PDF file to convert
			tempfile[1024];		// Temporary file
  char			buffer[8192];		// Copy buffer
  int			bytes;			// Bytes copied
  int			npages = 0;
  int			status = 0;
  pdfio_file_t		*pdf = NULL;
  cups_raster_t		*raster;
  pclmtoraster_data_t	pclmtoraster_data;
  pclm_conversion_function_t convert;
  cf_logfunc_t		log = data->logfunc;
  void			*ld = data->logdata;
  cf_filter_iscanceledfunc_t iscanceled = data->iscanceledfunc;
  void			*icd = data->iscanceleddata;

  if (parameters)
  {
    outformat = *(cf_filter_out_format_t *)parameters;
    if (outformat != CF_FILTER_OUT_FORMAT_CUPS_RASTER &&
	outformat != CF_FILTER_OUT_FORMAT_PWG_RASTER &&
	outformat != CF_FILTER_OUT_FORMAT_APPLE_RASTER)
      outformat = CF_FILTER_OUT_FORMAT_PWG_RASTER;
  }
  else
    outformat = CF_FILTER_OUT_FORMAT_PWG_RASTER;

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterPCLmToRaster: Output format: %s",
	       (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ? "CUPS Raster" :
		(outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ? "PWG Raster" :
		 "Apple Raster")));

  if (inputfd >= 0 && inputfd == outputfd)
  {
    int dupfd = dup(outputfd);
    if (dupfd < 0)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterPCLmToRaster: Unable to duplicate output descriptor.");
      close(inputfd);
      return (1);
    }
    outputfd = dupfd;
  }

  // Open the input data stream specified by the inputfd...
  if ((inputfp = fdopen(inputfd, "r")) == NULL)
  {
    if (!iscanceled || !iscanceled(icd))
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterPCLmToRaster: Unable to open input data stream.");
    }
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0)
      close(outputfd);
    return (1);
  }

  if ((fd = cupsCreateTempFd(NULL, NULL, tempfile, sizeof(tempfile))) < 0)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPCLmToRaster: Unable to copy PDF file: %s",
		 strerror(errno));
    fclose(inputfp);
    if (outputfd >= 0)
      close(outputfd);
    return (1);
  }

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterPCLmToRaster: Copying input to temp file \"%s\"",
	       tempfile);

  while ((bytes = fread(buffer, 1, sizeof(buffer), inputfp)) > 0)
  {
    char *ptr = buffer;
    while (bytes > 0)
    {
      ssize_t written = write(fd, ptr, (size_t)bytes);
      if (written < 0)
      {
	if (errno == EINTR)
	  continue;
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterPCLmToRaster: Unable to copy PDF file: %s",
		     strerror(errno));
	fclose(inputfp);
	close(fd);
	unlink(tempfile);
	if (outputfd >= 0)
	  close(outputfd);
	return (1);
      }
      if (written == 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterPCLmToRaster: Short write copying PDF file");
	fclose(inputfp);
	close(fd);
	unlink(tempfile);
	if (outputfd >= 0)
	  close(outputfd);
	return (1);
      }
      ptr += written;
      bytes -= written;
    }
  }

  fclose(inputfp);
  close(fd);

  // as the pdf is temporary, we will treat tempfile as filename 
  filename = tempfile;
  pdf = pdfioFileOpen(filename, NULL, NULL, NULL, NULL);
  if (!pdf)
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR,
	  "cfFilterPCLmToRaster: Unable to open PDF file.");
    if (outputfd >= 0)
      close(outputfd);
    unlink(tempfile);
    return (1);
  }

  init_pclmtoraster_data_t(&pclmtoraster_data);

  if (parse_opts(data, outformat, &pclmtoraster_data) != 0)
  {
    if (outputfd >= 0)
      close(outputfd);
    pdfioFileClose(pdf);
    unlink(tempfile);
    return (1);
  }

  if (pclmtoraster_data.header.cupsBitsPerColor != 1
     && pclmtoraster_data.header.cupsBitsPerColor != 2
     && pclmtoraster_data.header.cupsBitsPerColor != 4
     && pclmtoraster_data.header.cupsBitsPerColor != 8
     && pclmtoraster_data.header.cupsBitsPerColor != 16)
  {
    if(log) log(ld, CF_LOGLEVEL_ERROR,
		"cfFilterPCLmToRaster: Specified color format is not supported: %s",
		strerror(errno));
    if (outputfd >= 0)
      close(outputfd);
    pdfioFileClose(pdf);
    unlink(tempfile);
    return (1);
  }

  if (pclmtoraster_data.header.cupsColorOrder == CUPS_ORDER_PLANAR)
    pclmtoraster_data.nplanes = pclmtoraster_data.header.cupsNumColors;
  else
    pclmtoraster_data.nplanes = 1;
  if (pclmtoraster_data.header.cupsColorOrder == CUPS_ORDER_BANDED)
    pclmtoraster_data.nbands = pclmtoraster_data.header.cupsNumColors;
  else
    pclmtoraster_data.nbands = 1;

  if (outputfd < 0 ||
      (raster = cupsRasterOpen(outputfd,
			       (pclmtoraster_data.outformat ==
				  CF_FILTER_OUT_FORMAT_CUPS_RASTER ?
				  CUPS_RASTER_WRITE :
				(pclmtoraster_data.outformat ==
				   CF_FILTER_OUT_FORMAT_PWG_RASTER ?
				   CUPS_RASTER_WRITE_PWG :
				 CUPS_RASTER_WRITE_APPLE)))) == 0)
  {
    if(log) log(ld, CF_LOGLEVEL_ERROR,
		"cfFilterPCLmToRaster: Can't open raster stream: %s",
		strerror(errno));
    if (outputfd >= 0)
      close(outputfd);
    pdfioFileClose(pdf);
    unlink(tempfile);
    return (1);
  }


  npages = pdfioFileGetNumPages(pdf); 

  // Set the total page count for PWG and Apple Raster, also if the header
  // is based on a sample header (PPD). Use the pages we have actually
  // counted, as "job-impressions" does not consider page ranges, N-up, ...
  if (pclmtoraster_data.outformat != CF_FILTER_OUT_FORMAT_CUPS_RASTER &&
      npages > 0)
    pclmtoraster_data.header.cupsInteger[0] = npages;

  for (int i = 0; i < npages; ++i)
  {
    pdfio_obj_t *pages = pdfioFileGetPage(pdf, i);

    if (iscanceled && iscanceled(icd))
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterPCLmToRaster: Job canceled");
      break;
    }

    if (log) log(ld, CF_LOGLEVEL_INFO,
		 "cfFilterPCLmToRaster: Starting page %d.", i + 1);
    if ((status = out_page(raster, pages, i, log, ld, &pclmtoraster_data,
			   data, &convert)) != 0)
      break;
  }

  free(pclmtoraster_data.bitmap);
  cupsRasterClose(raster);
  close(outputfd);
  pdfioFileClose(pdf);
  unlink(tempfile);
  return (status);
}
