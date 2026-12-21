//
// JPEG image routines for libcupsfilters.
//
// Copyright 2007-2011 by Apple Inc.
// Copyright 1993-2007 by Easy Software Products.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//
// Contents:
//
//   _cfImageReadJPEG() - Read a JPEG image file.
//

//
// Include necessary headers...
//

#include "image-private.h"

#ifdef HAVE_LIBJPEG
#  include <jpeglib.h> // JPEG/JFIF image definitions
#  include <setjmp.h>
#  ifdef HAVE_EXIF
#    include <libexif/exif-utils.h>
#  endif // HAVE_EXIF

#define JPEG_APP0 0xE0 // APP0 marker code


//
// Error manager struct that extends jpeg_error_mgr with a jmp_buf,
// so our error handler can longjmp() back to the caller.
//

typedef struct	// @private@
{
  struct jpeg_error_mgr errmgr;		// Standard libjpeg error manager
  jmp_buf		jmpbuf;		// setjmp/longjmp buffer
} cf_image_jpeg_err_t;


//
// Custom error handler for libjpeg — longjmp() back to the setjmp()
// point in the caller instead of the default exit(), so a malformed
// JPEG results in a graceful error return.
//

static void
cf_image_jpeg_error_callback(j_common_ptr cinfo)
{
  cf_image_jpeg_err_t *err = (cf_image_jpeg_err_t *)cinfo->err;

  (*cinfo->err->output_message)(cinfo);
  longjmp(err->jmpbuf, 1);
}


#ifdef HAVE_EXIF
//
// 'cf_image_jpeg_orientation()' - Get the Exif Orientation (1-8) from the
//                                 data of an APP1 marker, or 0.
//

static int				// O - Orientation or 0
cf_image_jpeg_orientation(
    const JOCTET *data,			// I - Marker data
    unsigned int length)		// I - Length of the data
{
  ExifData	*ed;			// Exif data
  ExifEntry	*entry;			// Orientation entry
  int		orientation = 0;	// Orientation


  if (length < 6 || memcmp(data, "Exif\0\0", 6) ||
      (ed = exif_data_new_from_data(data, length)) == NULL)
    return (0);

  if ((entry = exif_content_get_entry(ed->ifd[EXIF_IFD_0],
				      EXIF_TAG_ORIENTATION)) != NULL &&
      entry->format == EXIF_FORMAT_SHORT && entry->components == 1 &&
      entry->data && entry->size >= 2)
    orientation = exif_get_short(entry->data, exif_data_get_byte_order(ed));

  exif_data_unref(ed);

  return (orientation >= 1 && orientation <= 8 ? orientation : 0);
}
#endif // HAVE_EXIF


//
// 'cf_image_jpeg_put()' - Put a decoded row of the JPEG image where its Exif
//                         orientation puts it in the image.
//
// For orientations 5 to 8 the rows of the JPEG image are the columns of the
// image.
//

static void
cf_image_jpeg_put(cf_image_t *img,	// I - Image
                  int        orientation,// I - Exif orientation or 0
                  int        y,		// I - Row in the JPEG image
                  cf_ib_t    *row)	// I - Decoded row
{
  int		width,			// Width of the JPEG image
		height,			// Height of the JPEG image
		bpp = cfImageGetDepth(img);	// Bytes per pixel
  cf_ib_t	*left, *right,		// Pixels to swap
		temp;			// Swapped byte
  int		i;			// Looping var


  width  = orientation >= 5 ? img->ysize : img->xsize;
  height = orientation >= 5 ? img->xsize : img->ysize;

  if (orientation == 2 || orientation == 3 || orientation == 7 ||
      orientation == 8)
  {
    // The row runs from right to left...
    for (left = row, right = row + (width - 1) * bpp; left < right;
	 right -= 2 * bpp)
      for (i = 0; i < bpp; i ++, left ++, right ++)
      {
        temp   = *left;
        *left  = *right;
        *right = temp;
      }
  }

  switch (orientation)
  {
    case 3 :
    case 4 :
        _cfImagePutRow(img, 0, height - 1 - y, width, row);
	break;
    case 5 :
    case 8 :
        _cfImagePutCol(img, y, 0, width, row);
	break;
    case 6 :
    case 7 :
        _cfImagePutCol(img, height - 1 - y, 0, width, row);
	break;
    default :
        _cfImagePutRow(img, 0, y, width, row);
	break;
  }
}


//
// '_cfImageReadJPEG()' - Read a JPEG image file.
//

int					// O  - Read status
_cfImageReadJPEG(
    cf_image_t      *img,		// IO - Image
    FILE            *fp,		// I  - Image file
    cf_icspace_t    primary,		// I  - Primary choice for colorspace
    cf_icspace_t    secondary,		// I  - Secondary choice for colorspace
    int             saturation,		// I  - Color saturation (%)
    int             hue,		// I  - Color hue (degrees)
    const cf_ib_t   *lut)		// I  - Lookup table for
                                        //      gamma/brightness
{
  struct jpeg_decompress_struct	cinfo;	// Decompressor info
  cf_image_jpeg_err_t	jerr;		// Error handler with jmp_buf
  cf_ib_t		*volatile in = NULL,	// Input pixels
			*volatile out = NULL;	// Output pixels
  jpeg_saved_marker_ptr	marker;		// Pointer to marker data
  int			psjpeg = 0;	// Non-zero if Photoshop CMYK JPEG
  int			orientation = 0;// Exif orientation or 0
  int			width;		// Width of a decoded row
  static const char	*cspaces[] =
			{		// JPEG colorspaces...
			  "JCS_UNKNOWN",
			  "JCS_GRAYSCALE",
			  "JCS_RGB",
			  "JCS_YCbCr",
			  "JCS_CMYK",
			  "JCS_YCCK"
			};

  (void)cspaces;

  //
  // Setup the JPEG decompressor with custom error handler so that
  // a malformed JPEG causes an error return instead of exit().
  // setjmp() must be called before jpeg_create_decompress() so
  // that even allocation failures during creation are caught.
  //

  cinfo.err = jpeg_std_error(&jerr.errmgr);
  jerr.errmgr.error_exit = cf_image_jpeg_error_callback;

  //
  // Error handling jump point — if any jpeg_*() call below triggers
  // a fatal error, our callback longjmp()s back here.
  //

  if (setjmp(jerr.jmpbuf))
  {
    free(in);
    free(out);
    jpeg_destroy_decompress(&cinfo);
    fclose(fp);
    return (1);
  }

  jpeg_create_decompress(&cinfo);

  //
  // Read the JPEG header...
  //

  jpeg_save_markers(&cinfo, JPEG_APP0 + 14, 0xffff); // Adobe JPEG
#ifdef HAVE_EXIF
  jpeg_save_markers(&cinfo, JPEG_APP0 + 1, 0xffff); // Exif
#endif // HAVE_EXIF
  jpeg_stdio_src(&cinfo, fp);
  jpeg_read_header(&cinfo, 1);

  //
  // Parse any Adobe APPE data embedded in the JPEG file.  Since Adobe doesn't
  // bother following standards, we have to invert the CMYK JPEG data written by
  // Adobe apps...
  //

  for (marker = cinfo.marker_list; marker; marker = marker->next)
    if (marker->marker == (JPEG_APP0 + 14) && marker->data_length >= 12 &&
        !memcmp(marker->data, "Adobe", 5))
    {
      DEBUG_puts("DEBUG: Adobe CMYK JPEG detected (inverting color values)\n");
      psjpeg = 1;
    }
#ifdef HAVE_EXIF
    else if (marker->marker == (JPEG_APP0 + 1) && !orientation)
      orientation = cf_image_jpeg_orientation(marker->data,
					      marker->data_length);
#endif // HAVE_EXIF

  cinfo.quantize_colors = 0;

  DEBUG_printf(("DEBUG: num_components = %d\n", cinfo.num_components));
  DEBUG_printf(("DEBUG: jpeg_color_space = %s\n",
		cspaces[cinfo.jpeg_color_space]));

  if (cinfo.num_components == 1)
  {
    DEBUG_puts("DEBUG: Converting image to grayscale...\n");

    cinfo.out_color_space      = JCS_GRAYSCALE;
    cinfo.out_color_components = 1;
    cinfo.output_components    = 1;

    img->colorspace = secondary;
  }
  else if (cinfo.num_components == 4)
  {
    DEBUG_puts("DEBUG: Converting image to CMYK...\n");

    cinfo.out_color_space      = JCS_CMYK;
    cinfo.out_color_components = 4;
    cinfo.output_components    = 4;

    img->colorspace = (primary == CF_IMAGE_RGB_CMYK) ? CF_IMAGE_CMYK : primary;
  }
  else
  {
    DEBUG_puts("DEBUG: Converting image to RGB...\n");

    cinfo.out_color_space      = JCS_RGB;
    cinfo.out_color_components = 3;
    cinfo.output_components    = 3;

    img->colorspace = (primary == CF_IMAGE_RGB_CMYK) ? CF_IMAGE_RGB : primary;
  }

  jpeg_calc_output_dimensions(&cinfo);

  if (cinfo.output_width <= 0 || cinfo.output_width > CF_IMAGE_MAX_WIDTH ||
      cinfo.output_height <= 0 || cinfo.output_height > CF_IMAGE_MAX_HEIGHT)
  {
    DEBUG_printf(("DEBUG: Bad JPEG dimensions %dx%d!\n",
		  cinfo.output_width, cinfo.output_height));

    jpeg_destroy_decompress(&cinfo);

    fclose(fp);
    return (1);
  }

  img->xsize      = cinfo.output_width;
  img->ysize      = cinfo.output_height;
  
  int temp = -1;

#ifdef HAVE_EXIF
  //
  // Scan image file for exif data
  //

  temp = _cfImageReadEXIF(img, fp);
#endif

  //
  // Check headers only if EXIF contains no info about ppi
  //

  if (temp != 1 && cinfo.X_density > 0 && cinfo.Y_density > 0 && cinfo.density_unit > 0)
  {
    if (cinfo.density_unit == 1)
    {
      img->xppi = cinfo.X_density;
      img->yppi = cinfo.Y_density;
    }
    else
    {
      img->xppi = (int)((float)cinfo.X_density * 2.54);
      img->yppi = (int)((float)cinfo.Y_density * 2.54);
    }

    if (img->xppi == 0 || img->yppi == 0)
    {
      DEBUG_printf(("DEBUG: Bad JPEG image resolution %dx%d PPI.\n",
		    img->xppi, img->yppi));
      img->xppi = img->yppi = 200;
    }
  }

  //
  // Orientations 5 to 8 store the image transposed: its rows are our columns.
  //

  width = img->xsize;

  if (orientation >= 5)
  {
    int t;				// Swapped value

    img->xsize = cinfo.output_height;
    img->ysize = cinfo.output_width;

    t          = img->xppi;
    img->xppi  = img->yppi;
    img->yppi  = t;
  }

  DEBUG_printf(("DEBUG: JPEG image %dx%dx%d, %dx%d PPI, Exif orientation %d\n",
		img->xsize, img->ysize, cinfo.output_components,
		img->xppi, img->yppi, orientation));

  cfImageSetMaxTiles(img, 0);

  if ((in  = (cf_ib_t*)calloc((size_t)width * cinfo.output_components, sizeof(cf_ib_t))) == NULL)
  {
    DEBUG_printf("DEBUG: Not enough memory.");

    jpeg_destroy_decompress(&cinfo);

    fclose(fp);
    return (1);
  }

  if ((out = (cf_ib_t*)calloc((size_t)width * cfImageGetDepth(img), sizeof(cf_ib_t))) == NULL)
  {
    DEBUG_printf("DEBUG: Not enough memory.");

    jpeg_destroy_decompress(&cinfo);

    free(in);
    fclose(fp);
    return (1);
  }

  jpeg_start_decompress(&cinfo);

  while (cinfo.output_scanline < cinfo.output_height)
  {
    jpeg_read_scanlines(&cinfo, (JSAMPROW *)&in, (JDIMENSION)1);

    if (psjpeg && cinfo.output_components == 4)
    {
     //
     // Invert CMYK data from Photoshop...
     

      cf_ib_t	*ptr;	// Pointer into buffer
      int	i;	// Looping var


      for (ptr = in, i = width * 4; i > 0; i --, ptr ++)
        *ptr = 255 - *ptr;
    }

    if ((saturation != 100 || hue != 0) && cinfo.output_components == 3)
      cfImageRGBAdjust(in, width, saturation, hue);

    if ((img->colorspace == CF_IMAGE_WHITE && cinfo.out_color_space == JCS_GRAYSCALE) ||
	(img->colorspace == CF_IMAGE_CMYK && cinfo.out_color_space == JCS_CMYK))
    {
#ifdef DEBUG
      int	i, j;
      cf_ib_t	*ptr;


      DEBUG_puts("DEBUG: Direct Data...\n");

      DEBUG_puts("DEBUG:");

      for (i = 0, ptr = in; i < width; i ++)
      {
        DEBUG_puts(" ");
	for (j = 0; j < cinfo.output_components; j ++, ptr ++)
	  DEBUG_printf(("%02X", *ptr & 255));
      }

      DEBUG_puts("\n");
#endif // DEBUG

      if (lut)
        cfImageLut(in, width * cfImageGetDepth(img), lut);

      cf_image_jpeg_put(img, orientation, cinfo.output_scanline - 1, in);
    }
    else if (cinfo.out_color_space == JCS_GRAYSCALE)
    {
      switch (img->colorspace)
      {
        default :
	    break;

        case CF_IMAGE_BLACK :
            cfImageWhiteToBlack(in, out, width);
            break;
        case CF_IMAGE_RGB :
            cfImageWhiteToRGB(in, out, width);
            break;
        case CF_IMAGE_CMY :
            cfImageWhiteToCMY(in, out, width);
            break;
        case CF_IMAGE_CMYK :
            cfImageWhiteToCMYK(in, out, width);
            break;
      }

      if (lut)
        cfImageLut(out, width * cfImageGetDepth(img), lut);

      cf_image_jpeg_put(img, orientation, cinfo.output_scanline - 1, out);
    }
    else if (cinfo.out_color_space == JCS_RGB)
    {
      switch (img->colorspace)
      {
        default :
	    break;

        case CF_IMAGE_RGB :
            cfImageRGBToRGB(in, out, width);
	    break;
        case CF_IMAGE_WHITE :
            cfImageRGBToWhite(in, out, width);
            break;
        case CF_IMAGE_BLACK :
            cfImageRGBToBlack(in, out, width);
            break;
        case CF_IMAGE_CMY :
            cfImageRGBToCMY(in, out, width);
            break;
        case CF_IMAGE_CMYK :
            cfImageRGBToCMYK(in, out, width);
            break;
      }

      if (lut)
        cfImageLut(out, width * cfImageGetDepth(img), lut);

      cf_image_jpeg_put(img, orientation, cinfo.output_scanline - 1, out);
    }
    else // JCS_CMYK
    {
      DEBUG_puts("DEBUG: JCS_CMYK\n");

      switch (img->colorspace)
      {
        default :
	    break;

        case CF_IMAGE_WHITE :
            cfImageCMYKToWhite(in, out, width);
            break;
        case CF_IMAGE_BLACK :
            cfImageCMYKToBlack(in, out, width);
            break;
        case CF_IMAGE_CMY :
            cfImageCMYKToCMY(in, out, width);
            break;
        case CF_IMAGE_RGB :
            cfImageCMYKToRGB(in, out, width);
            break;
      }

      if (lut)
        cfImageLut(out, width * cfImageGetDepth(img), lut);

      cf_image_jpeg_put(img, orientation, cinfo.output_scanline - 1, out);
    }
  }

  free(in);
  free(out);

  jpeg_finish_decompress(&cinfo);
  jpeg_destroy_decompress(&cinfo);

  fclose(fp);

  return (0);
}
#endif // HAVE_LIBJPEG
