//
// TIFF file routines for libcupsfilters.
//
// Copyright 2007-2011 by Apple Inc.
// Copyright 1993-2007 by Easy Software Products.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//
// Contents:
//
//   _cfImageReadTIFF() - Read a TIFF image file.
//   tiff_get_sample()  - Get a packed sample from a scanline.
//

//
// Include necessary headers...
//

#include "image-private.h"
#include <limits.h>

#ifdef HAVE_LIBTIFF
#  include <tiff.h>	// TIFF image definitions
#  include <tiffio.h>
#  include <unistd.h>


//
// Local functions...
//

static int	tiff_get_sample(const cf_ib_t *scanline, size_t sample,
				int bits);


//
// '_cfImageReadTIFF()' - Read a TIFF image file.
//

int					// O - Read status
_cfImageReadTIFF(
    cf_image_t      *img,		// IO - Image
    FILE            *fp,		// I - Image file
    cf_icspace_t    primary,		// I - Primary choice for colorspace
    cf_icspace_t    secondary,		// I - Secondary choice for colorspace
    int             saturation,		// I - Color saturation (%)
    int             hue,		// I - Color hue (degrees)
    const cf_ib_t   *lut)		// I - Lookup table for gamma/brightness
{
  TIFF		*tif;			// TIFF file
  uint32_t	width, height;		// Size of image
  uint16_t	photometric,		// Colorspace
    planar,         // Color components in separate planes
		compression,		// Type of compression
		orientation,		// Orientation
		resunit,		// Units for resolution
		samples,		// Number of samples/pixel
		bits,			// Number of bits/pixel
		inkset,			// Ink set for color separations
		numinks;		// Number of inks in set
  float		xres,			// Horizontal resolution
		yres;			// Vertical resolution
  uint16_t	*redcmap,		// Red colormap information
		*greencmap,		// Green colormap information
		*bluecmap;		// Blue colormap information
  int		c,			// Color index
		num_colors,		// Number of colors
		bpp,			// Bytes per pixel
		x, y,			// Current x & y
		row,			// Current row in image
		xstart, ystart,		// Starting x & y
		xdir, ydir,		// X & y direction
		xcount, ycount,		// X & Y counters
		pstep,			// Pixel step (= bpp or -2 * bpp)
		scanwidth,		// Width of scanline
		r, g, b, k, a,		// Red, green, blue, black, and alpha values
		maxval,			// Largest packed sample value
		alpha;			// Image includes alpha?
  size_t	sample;			// Index of packed sample in scanline
  cf_ib_t	*in = NULL,		// Input buffer
		*out = NULL,		// Output buffer
		*p,			// Pointer into buffer
		*scanline = NULL,	// Scanline buffer
		*scanptr,		// Pointer into scanline buffer
		bit,			// Current bit
		pixel,			// Current pixel
		zero,			// Zero value (bitmaps)
		one;			// One value (bitmaps)


  //
  // Open the TIFF file and get the required parameters...
  //

  int fd = dup(fileno(fp));
  if (fd < 0)
  {
    DEBUG_puts("DEBUG: dup() failed!\n");
    fclose(fp);
    return (-1);
  }

  lseek(fd, 0, SEEK_SET); // Work around "feature" in some stdio's

  if ((tif = TIFFFdOpen(fd, "", "r")) == NULL)
  {
    DEBUG_puts("DEBUG: TIFFFdOpen() failed!\n");
    close(fd);
    fclose(fp);
    return (-1);
  }

  if (!TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width))
  {
    DEBUG_puts("DEBUG: No image width tag in the file!\n");
    TIFFClose(tif);
    fclose(fp);
    return (-1);
  }

  if (!TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &height))
  {
    DEBUG_puts("DEBUG: No image height tag in the file!\n");
    TIFFClose(tif);
    fclose(fp);
    return (-1);
  }

  if (!TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &photometric))
  {
    DEBUG_puts("DEBUG: No photometric tag in the file!\n");
    TIFFClose(tif);
    fclose(fp);
    return (-1);
  }

  if (TIFFGetField(tif, TIFFTAG_PLANARCONFIG, &planar) &&
      planar == PLANARCONFIG_SEPARATE)
  {
    fputs("DEBUG: Images with planar color configuration are not supported!\n", stderr);
    TIFFClose(tif);
    fclose(fp);
    return (-1);
  }

  if (!TIFFGetField(tif, TIFFTAG_COMPRESSION, &compression))
  {
    DEBUG_puts("DEBUG: No compression tag in the file!\n");
    TIFFClose(tif);
    fclose(fp);
    return (-1);
  }

  if (!TIFFGetField(tif, TIFFTAG_SAMPLESPERPIXEL, &samples))
    samples = 1;

  if (!TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &bits))
    bits = 1;

  if (bits == 1 && samples > 1)
  {
    fprintf(stderr, "ERROR: Color images with 1 bit per sample not supported! "
                    "Samples per pixel: %d; Bits per sample: %d\n", samples, bits);
    TIFFClose(tif);
    fclose(fp);
    return (-1);
  }

  //
  // Get the image orientation...
  //

  if (!TIFFGetField(tif, TIFFTAG_ORIENTATION, &orientation))
    orientation = 0;

  //
  // Get the image resolution...
  //
  
  int temp = -1;

#ifdef HAVE_EXIF
  //
  // Scan image file for EXIF data
  //

  temp = _cfImageReadEXIF(img, fp);
#endif

  //
  // Check headers only if EXIF contains no info about ppi
  //

  if (temp != 1 && TIFFGetField(tif, TIFFTAG_XRESOLUTION, &xres) &&
      TIFFGetField(tif, TIFFTAG_YRESOLUTION, &yres) &&
      TIFFGetField(tif, TIFFTAG_RESOLUTIONUNIT, &resunit))
  {
    if (resunit == RESUNIT_CENTIMETER)
    {
      xres *= 2.54;
      yres *= 2.54;
    }

    if (resunit != RESUNIT_INCH && resunit != RESUNIT_CENTIMETER)
    {
      img->xppi = 200;
      img->yppi = 200;
    }
    else if (xres >= 1.0 && xres < INT_MAX && yres >= 1.0 && yres < INT_MAX)
    {
      img->xppi = xres + 0.5;
      img->yppi = yres + 0.5;
    }
    else
    {
      DEBUG_puts("DEBUG: Bad TIFF resolution.\n");
      img->xppi = img->yppi = 128;
    }

    DEBUG_printf(("DEBUG: TIFF resolution = %fx%f PPI, units=%d\n",
		  xres, yres, resunit));
    DEBUG_printf(("DEBUG: Stored resolution = %dx%d PPI\n",
		  img->xppi, img->yppi));
  }

  //
  // See if the image has an alpha channel...
  //

  if (samples == 2 || (samples == 4 && photometric == PHOTOMETRIC_RGB))
    alpha = 1;
  else
    alpha = 0;

  //
  // Check whether number of samples per pixel corresponds with color space
  //

  if ((photometric == PHOTOMETRIC_RGB && (samples < 3 || samples > 4)) ||
      (photometric == PHOTOMETRIC_SEPARATED && samples != 4))
  {
    fprintf(stderr, "DEBUG: Number of samples per pixel does not correspond to color space! "
                    "Color space: %s; Samples per pixel: %d\n",
                    (photometric == PHOTOMETRIC_RGB ? "RGB" :
                     (photometric == PHOTOMETRIC_SEPARATED ? "CMYK" : "Unknown")),
                    samples);
    TIFFClose(tif);
    fclose(fp);
    return (1);
  }

  //
  // Check the size of the image...
  //

  if (width == 0 || width > CF_IMAGE_MAX_WIDTH ||
      height == 0 || height > CF_IMAGE_MAX_HEIGHT ||
      (bits != 1 && bits != 2 && bits != 4 && bits != 8) ||
      samples < 1 || samples > 4)
  {
    DEBUG_printf(("DEBUG: Bad TIFF dimensions %ux%ux%ux%u!\n",
		  (unsigned)width, (unsigned)height, (unsigned)bits,
		  (unsigned)samples));
    TIFFClose(tif);
    fclose(fp);
    return (-1);
  }

  //
  // Setup the image size and colorspace...
  //

  img->xsize = width;
  img->ysize = height;
  if (photometric == PHOTOMETRIC_MINISBLACK ||
      photometric == PHOTOMETRIC_MINISWHITE)
    img->colorspace = secondary;
  else if (photometric == PHOTOMETRIC_SEPARATED && primary == CF_IMAGE_RGB_CMYK)
    img->colorspace = CF_IMAGE_CMYK;
  else if (primary == CF_IMAGE_RGB_CMYK)
    img->colorspace = CF_IMAGE_RGB;
  else
    img->colorspace = primary;

  DEBUG_printf(("DEBUG: img->colorspace = %d\n", img->colorspace));

  bpp = cfImageGetDepth(img);

  cfImageSetMaxTiles(img, 0);

  //
  // Set the X & Y start and direction according to the image orientation...
  //

  switch (orientation)
  {
    case ORIENTATION_TOPRIGHT :
        DEBUG_puts("DEBUG: orientation = top-right\n");
        break;
    case ORIENTATION_RIGHTTOP :
        DEBUG_puts("DEBUG: orientation = right-top\n");
        break;
    default :
    case ORIENTATION_TOPLEFT :
        DEBUG_puts("DEBUG: orientation = top-left\n");
        break;
    case ORIENTATION_LEFTTOP :
        DEBUG_puts("DEBUG: orientation = left-top\n");
        break;
    case ORIENTATION_BOTLEFT :
        DEBUG_puts("DEBUG: orientation = bottom-left\n");
        break;
    case ORIENTATION_LEFTBOT :
        DEBUG_puts("DEBUG: orientation = left-bottom\n");
        break;
    case ORIENTATION_BOTRIGHT :
        DEBUG_puts("DEBUG: orientation = bottom-right\n");
        break;
    case ORIENTATION_RIGHTBOT :
        DEBUG_puts("DEBUG: orientation = right-bottom\n");
        break;
  }

  if (orientation >= ORIENTATION_LEFTTOP)
  {
    fputs("ERROR: TIFF files with vertical scanlines are not supported!\n", stderr);
    TIFFClose(tif);
    fclose(fp);
    return (-1);
  }

  switch (orientation)
  {
    case ORIENTATION_TOPRIGHT :
    case ORIENTATION_RIGHTTOP :
        xstart = img->xsize - 1;
        xdir   = -1;
        ystart = 0;
        ydir   = 1;
        break;
    default :
    case ORIENTATION_TOPLEFT :
    case ORIENTATION_LEFTTOP :
        xstart = 0;
        xdir   = 1;
        ystart = 0;
        ydir   = 1;
        break;
    case ORIENTATION_BOTLEFT :
    case ORIENTATION_LEFTBOT :
        xstart = 0;
        xdir   = 1;
        ystart = img->ysize - 1;
        ydir   = -1;
        break;
    case ORIENTATION_BOTRIGHT :
    case ORIENTATION_RIGHTBOT :
        xstart = img->xsize - 1;
        xdir   = -1;
        ystart = img->ysize - 1;
        ydir   = -1;
        break;
  }

  //
  // Allocate a scanline buffer...  Every scanline is read into it, never
  // into the input buffer, and holds the packed samples of one row...
  //

  scanwidth = TIFFScanlineSize(tif);
  if (scanwidth <= 0 ||
      (size_t)scanwidth < ((size_t)width * samples * bits + 7) / 8)
  {
    DEBUG_puts("DEBUG: Bad TIFF scanline size!\n");
    goto fail;
  }

  if ((scanline = _TIFFmalloc(scanwidth)) == NULL)
  {
    DEBUG_puts("DEBUG: No enough memory for scanline buffer.\n");
    goto fail;
  }

  memset(scanline, 0, scanwidth);

  //
  // Allocate input and output buffers...
  //

  int multi_pixel = (photometric != PHOTOMETRIC_MINISWHITE &&
                    photometric != PHOTOMETRIC_MINISBLACK &&
                    (samples > 1 || photometric == PHOTOMETRIC_PALETTE));

  if (orientation < ORIENTATION_LEFTTOP)
  {
    if (multi_pixel)
      pstep = xdir * 3;
    else
      pstep = xdir;

    if ((in  = (cf_ib_t*)calloc(img->xsize * 3 + 3, sizeof(cf_ib_t))) == NULL)
    {
      DEBUG_puts("DEBUG: No enough memory.\n");
      goto fail;
    }
    if ((out = (cf_ib_t*)calloc(img->xsize * bpp, sizeof(cf_ib_t))) == NULL)
    {
      DEBUG_puts("DEBUG: No enough memory.\n");
      goto fail;
    }
  }
  else
  {
    if (multi_pixel)
      pstep = ydir * 3;
    else
      pstep = ydir;

    if ((in  = (cf_ib_t*)calloc(img->ysize * 3 + 3, sizeof(cf_ib_t))) == NULL)
    {
      DEBUG_puts("DEBUG: No enough memory.\n");
      goto fail;
    }
    if ((out = (cf_ib_t*)calloc(img->ysize * bpp, sizeof(cf_ib_t))) == NULL)
    {
      DEBUG_puts("DEBUG: No enough memory.\n");
      goto fail;
    }
  }

  //
  // Read the image.  This is greatly complicated by the fact that TIFF
  // supports literally hundreds of different colorspaces and orientations,
  // each which must be handled separately...
  //

  DEBUG_printf(("DEBUG: photometric = %d\n", photometric));
  DEBUG_printf(("DEBUG: compression = %d\n", compression));

  switch (photometric)
  {
    case PHOTOMETRIC_MINISWHITE :
    case PHOTOMETRIC_MINISBLACK :
        if (photometric == PHOTOMETRIC_MINISWHITE)
        {
          zero = 255;
          one  = 0;
        }
        else
        {
          zero = 0;
          one  = 255;
        }

        if (orientation < ORIENTATION_LEFTTOP)
        {
	  //
	  // Row major order...
	  //

          for (y = ystart, ycount = img->ysize, row = 0;
               ycount > 0;
               ycount --, y += ydir, row ++)
          {
            if (bits == 1)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (xcount = img->xsize, scanptr = scanline, p = in + xstart, bit = 128;
                   xcount > 0;
                   xcount --, p += pstep)
              {
        	if (*scanptr & bit)
                  *p = one;
                else
                  *p = zero;

        	if (bit > 1)
                  bit >>= 1;
        	else
        	{
                  bit = 128;
                  scanptr ++;
        	}
              }
            }
            else if (bits == 2)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (xcount = img->xsize, scanptr = scanline, p = in + xstart, bit = 0xc0;
                   xcount > 0;
                   xcount --, p += pstep)
              {
                pixel = *scanptr & bit;
                while (pixel > 3)
                  pixel >>= 2;
                *p = (255 * pixel / 3) ^ zero;

        	if (bit > 3)
                  bit >>= 2;
        	else
        	{
                  bit = 0xc0;
                  scanptr ++;
        	}
              }
            }
            else if (bits == 4)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (xcount = img->xsize, scanptr = scanline, p = in + xstart, bit = 0xf0;
                   xcount > 0;
                   xcount --, p += pstep)
              {
                if (bit == 0xf0)
                {
                  *p = (255 * ((*scanptr & 0xf0) >> 4) / 15) ^ zero;
                  bit = 0x0f;
                }
                else
        	{
                  *p = (255 * (*scanptr & 0x0f) / 15) ^ zero;
                  bit = 0xf0;
                  scanptr ++;
        	}
              }
            }
            else
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;

              if (alpha)
	      {
        	if (zero)
        	{
                  for (xcount = img->xsize, p = in + xstart, scanptr = scanline;
                       xcount > 0;
                       xcount --, p += pstep, scanptr += 2)
                    *p = (scanptr[1] * (255 - scanptr[0]) +
		          (255 - scanptr[1]) * 255) / 255;
        	}
        	else
        	{
                  for (xcount = img->xsize, p = in + xstart, scanptr = scanline;
                       xcount > 0;
                       xcount --, p += pstep, scanptr += 2)
                    *p = (scanptr[1] * scanptr[0] +
		          (255 - scanptr[1]) * 255) / 255;
        	}
	      }
	      else
	      {
        	if (zero)
        	{
                  for (xcount = img->xsize, p = in + xstart, scanptr = scanline;
                       xcount > 0;
                       xcount --, p += pstep, scanptr += samples)
                    *p = 255 - *scanptr;
        	}
        	else
        	{
                  for (xcount = img->xsize, p = in + xstart, scanptr = scanline;
                       xcount > 0;
                       xcount --, p += pstep, scanptr += samples)
                    *p = *scanptr;
        	}
              }
            }

            if (img->colorspace == CF_IMAGE_WHITE)
	    {
	      if (lut)
	        cfImageLut(in, img->xsize, lut);

              _cfImagePutRow(img, 0, y, img->xsize, in);
	    }
            else
            {
	      switch (img->colorspace)
	      {
		default :
		    break;

		case CF_IMAGE_RGB :
		    cfImageWhiteToRGB(in, out, img->xsize);
		    break;
		case CF_IMAGE_BLACK :
		    cfImageWhiteToBlack(in, out, img->xsize);
		    break;
		case CF_IMAGE_CMY :
		    cfImageWhiteToCMY(in, out, img->xsize);
		    break;
		case CF_IMAGE_CMYK :
		    cfImageWhiteToCMYK(in, out, img->xsize);
		    break;
	      }

	      if (lut)
	        cfImageLut(out, img->xsize * bpp, lut);

              _cfImagePutRow(img, 0, y, img->xsize, out);
	    }
          }
        }
        else
        {
	  //
	  // Column major order...
	  //

          for (x = xstart, xcount = img->xsize, row = 0;
               xcount > 0;
               xcount --, x += xdir, row ++)
          {
            if (bits == 1)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (ycount = img->ysize, scanptr = scanline, p = in + ystart, bit = 128;
                   ycount > 0;
                   ycount --, p += ydir)
              {
        	if (*scanptr & bit)
                  *p = one;
                else
                  *p = zero;

        	if (bit > 1)
                  bit >>= 1;
        	else
        	{
                  bit = 128;
                  scanptr ++;
        	}
              }
            }
            else if (bits == 2)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (ycount = img->ysize, scanptr = scanline, p = in + ystart, bit = 0xc0;
                   ycount > 0;
                   ycount --, p += ydir)
              {
                pixel = *scanptr & 0xc0;
                while (pixel > 3)
                  pixel >>= 2;

                *p = (255 * pixel / 3) ^ zero;

        	if (bit > 3)
                  bit >>= 2;
        	else
        	{
                  bit = 0xc0;
                  scanptr ++;
        	}
              }
            }
            else if (bits == 4)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (ycount = img->ysize, scanptr = scanline, p = in + ystart, bit = 0xf0;
                   ycount > 0;
                   ycount --, p += ydir)
              {
        	if (bit == 0xf0)
        	{
                  *p = (255 * ((*scanptr & 0xf0) >> 4) / 15) ^ zero;
                  bit = 0x0f;
                }
        	else
        	{
                  *p = (255 * (*scanptr & 0x0f) / 15) ^ zero;
                  bit = 0xf0;
                  scanptr ++;
        	}
              }
            }
            else
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;

              if (alpha)
	      {
		if (zero)
        	{
                  for (ycount = img->ysize, p = in + ystart, scanptr = scanline;
                       ycount > 0;
                       ycount --, p += ydir, scanptr += 2)
                    *p = (scanptr[1] * (255 - scanptr[0]) +
		          (255 - scanptr[1]) * 255) / 255;
        	}
        	else
        	{
                  for (ycount = img->ysize, p = in + ystart, scanptr = scanline;
                       ycount > 0;
                       ycount --, p += ydir, scanptr += 2)
                    *p = (scanptr[1] * scanptr[0] +
		          (255 - scanptr[1]) * 255) / 255;
        	}
              }
	      else
	      {
		if (zero)
        	{
                  for (ycount = img->ysize, p = in + ystart, scanptr = scanline;
                       ycount > 0;
                       ycount --, p += ydir, scanptr += samples)
                    *p = 255 - *scanptr;
        	}
        	else
        	{
                  for (ycount = img->ysize, p = in + ystart, scanptr = scanline;
                       ycount > 0;
                       ycount --, p += ydir, scanptr += samples)
                    *p = *scanptr;
        	}
	      }
            }

            if (img->colorspace == CF_IMAGE_WHITE)
	    {
	      if (lut)
	        cfImageLut(in, img->ysize, lut);

              _cfImagePutCol(img, x, 0, img->ysize, in);
	    }
            else
            {
	      switch (img->colorspace)
	      {
		default :
		    break;

		case CF_IMAGE_RGB :
		    cfImageWhiteToRGB(in, out, img->ysize);
		    break;
		case CF_IMAGE_BLACK :
		    cfImageWhiteToBlack(in, out, img->ysize);
		    break;
		case CF_IMAGE_CMY :
		    cfImageWhiteToCMY(in, out, img->ysize);
		    break;
		case CF_IMAGE_CMYK :
		    cfImageWhiteToCMYK(in, out, img->ysize);
		    break;
	      }

	      if (lut)
	        cfImageLut(out, img->ysize * bpp, lut);

              _cfImagePutCol(img, x, 0, img->ysize, out);
	    }
          }
        }
        break;

    case PHOTOMETRIC_PALETTE :
	if (!TIFFGetField(tif, TIFFTAG_COLORMAP, &redcmap, &greencmap, &bluecmap))
	{
	  DEBUG_puts("DEBUG: No colormap tag in the file!\n");
	  goto fail;
	}

        num_colors = 1 << bits;

        for (c = 0; c < num_colors; c ++)
	{
	  redcmap[c]   >>= 8;
	  greencmap[c] >>= 8;
	  bluecmap[c]  >>= 8;
	}

        if (orientation < ORIENTATION_LEFTTOP)
        {
	  //
	  // Row major order...
	  //

          for (y = ystart, ycount = img->ysize, row = 0;
               ycount > 0;
               ycount --, y += ydir, row ++)
          {
            if (bits == 1)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (xcount = img->xsize, scanptr = scanline,
	               p = in + xstart * 3, bit = 128;
                   xcount > 0;
                   xcount --, p += pstep)
              {
        	if (*scanptr & bit)
		{
                  p[0] = redcmap[1];
                  p[1] = greencmap[1];
                  p[2] = bluecmap[1];
		}
                else
		{
                  p[0] = redcmap[0];
                  p[1] = greencmap[0];
                  p[2] = bluecmap[0];
		}

        	if (bit > 1)
                  bit >>= 1;
        	else
        	{
                  bit = 128;
                  scanptr ++;
        	}
              }
            }
            else if (bits == 2)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (xcount = img->xsize, scanptr = scanline,
	               p = in + xstart * 3, bit = 0xc0;
                   xcount > 0;
                   xcount --, p += pstep)
              {
                pixel = *scanptr & bit;
                while (pixel > 3)
                  pixel >>= 2;

                p[0] = redcmap[pixel];
                p[1] = greencmap[pixel];
                p[2] = bluecmap[pixel];

        	if (bit > 3)
                  bit >>= 2;
        	else
        	{
                  bit = 0xc0;
                  scanptr ++;
        	}
              }
            }
            else if (bits == 4)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (xcount = img->xsize, scanptr = scanline,
	               p = in + 3 * xstart, bit = 0xf0;
                   xcount > 0;
                   xcount --, p += pstep)
              {
                if (bit == 0xf0)
                {
		  pixel = (*scanptr & 0xf0) >> 4;
                  p[0]  = redcmap[pixel];
                  p[1]  = greencmap[pixel];
                  p[2]  = bluecmap[pixel];
                  bit   = 0x0f;
                }
                else
        	{
		  pixel = *scanptr++ & 0x0f;
                  p[0]  = redcmap[pixel];
                  p[1]  = greencmap[pixel];
                  p[2]  = bluecmap[pixel];
                  bit   = 0xf0;
        	}
              }
            }
            else
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;

              for (xcount = img->xsize, p = in + 3 * xstart, scanptr = scanline;
                   xcount > 0;
                   xcount --, p += pstep)
              {
	        p[0] = redcmap[*scanptr];
	        p[1] = greencmap[*scanptr];
	        p[2] = bluecmap[*scanptr++];
	      }
            }

	    switch (img->colorspace)
	    {
	      default :
		  break;

	      case CF_IMAGE_WHITE :
		  cfImageRGBToWhite(in, out, img->xsize);
		  break;
	      case CF_IMAGE_RGB :
		  cfImageRGBToRGB(in, out, img->xsize);
		  break;
	      case CF_IMAGE_BLACK :
		  cfImageRGBToBlack(in, out, img->xsize);
		  break;
	      case CF_IMAGE_CMY :
		  cfImageRGBToCMY(in, out, img->xsize);
		  break;
	      case CF_IMAGE_CMYK :
		  cfImageRGBToCMYK(in, out, img->xsize);
		  break;
	    }

	    if (lut)
	      cfImageLut(out, img->xsize * bpp, lut);

            _cfImagePutRow(img, 0, y, img->xsize, out);
          }
        }
        else
        {
	  //
	  // Column major order...
	  //

          for (x = xstart, xcount = img->xsize, row = 0;
               xcount > 0;
               xcount --, x += xdir, row ++)
          {
            if (bits == 1)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (ycount = img->ysize, scanptr = scanline,
	               p = in + 3 * ystart, bit = 128;
                   ycount > 0;
                   ycount --, p += ydir)
              {
        	if (*scanptr & bit)
		{
                  p[0] = redcmap[1];
                  p[1] = greencmap[1];
                  p[2] = bluecmap[1];
		}
                else
		{
                  p[0] = redcmap[0];
                  p[1] = greencmap[0];
                  p[2] = bluecmap[0];
		}

        	if (bit > 1)
                  bit >>= 1;
        	else
        	{
                  bit = 128;
                  scanptr ++;
        	}
              }
            }
            else if (bits == 2)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (ycount = img->ysize, scanptr = scanline,
	               p = in + 3 * ystart, bit = 0xc0;
                   ycount > 0;
                   ycount --, p += ydir)
              {
                pixel = *scanptr & 0xc0;
                while (pixel > 3)
                  pixel >>= 2;

                p[0] = redcmap[pixel];
                p[1] = greencmap[pixel];
                p[2] = bluecmap[pixel];

        	if (bit > 3)
                  bit >>= 2;
        	else
        	{
                  bit = 0xc0;
                  scanptr ++;
        	}
              }
            }
            else if (bits == 4)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (ycount = img->ysize, scanptr = scanline,
	               p = in + 3 * ystart, bit = 0xf0;
                   ycount > 0;
                   ycount --, p += ydir)
              {
                if (bit == 0xf0)
                {
		  pixel = (*scanptr & 0xf0) >> 4;
                  p[0]  = redcmap[pixel];
                  p[1]  = greencmap[pixel];
                  p[2]  = bluecmap[pixel];
                  bit   = 0x0f;
                }
                else
        	{
		  pixel = *scanptr++ & 0x0f;
                  p[0]  = redcmap[pixel];
                  p[1]  = greencmap[pixel];
                  p[2]  = bluecmap[pixel];
                  bit   = 0xf0;
        	}
              }
            }
            else
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;

              for (ycount = img->ysize, p = in + 3 * ystart, scanptr = scanline;
                   ycount > 0;
                   ycount --, p += ydir)
              {
	        p[0] = redcmap[*scanptr];
	        p[1] = greencmap[*scanptr];
	        p[2] = bluecmap[*scanptr++];
	      }
            }

	    switch (img->colorspace)
	    {
	      default :
		  break;

	      case CF_IMAGE_WHITE :
		  cfImageRGBToWhite(in, out, img->ysize);
		  break;
	      case CF_IMAGE_RGB :
		  cfImageRGBToRGB(in, out, img->ysize);
		  break;
	      case CF_IMAGE_BLACK :
		  cfImageRGBToBlack(in, out, img->ysize);
		  break;
	      case CF_IMAGE_CMY :
		  cfImageRGBToCMY(in, out, img->ysize);
		  break;
	      case CF_IMAGE_CMYK :
		  cfImageRGBToCMYK(in, out, img->ysize);
		  break;
	    }

	    if (lut)
	      cfImageLut(out, img->ysize * bpp, lut);

            _cfImagePutCol(img, x, 0, img->ysize, out);
	  }
        }
        break;

    case PHOTOMETRIC_RGB :
        if (orientation < ORIENTATION_LEFTTOP)
        {
	  //
	  // Row major order...
	  //

          for (y = ystart, ycount = img->ysize, row = 0;
               ycount > 0;
               ycount --, y += ydir, row ++)
          {
            if (bits == 1)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (xcount = img->xsize, scanptr = scanline, p = in + xstart * 3, bit = 0xf0;
                   xcount > 0;
                   xcount --, p += pstep)
              {
        	if (*scanptr & bit & 0x88)
                  p[0] = 255;
                else
                  p[0] = 0;

        	if (*scanptr & bit & 0x44)
                  p[1] = 255;
                else
                  p[1] = 0;

        	if (*scanptr & bit & 0x22)
                  p[2] = 255;
                else
                  p[2] = 0;

        	if (bit == 0xf0)
                  bit = 0x0f;
        	else
        	{
                  bit = 0xf0;
                  scanptr ++;
        	}
              }
            }
            else if (bits == 2 || bits == 4)
            {
	      //
	      // 3 samples per pixel, or 4 with alpha, packed without regard
	      // to byte boundaries...
	      //

              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;

              maxval = (1 << bits) - 1;

              for (xcount = img->xsize, sample = 0, p = in + xstart * 3;
                   xcount > 0;
                   xcount --, p += pstep, sample += samples)
              {
                r = 255 * tiff_get_sample(scanline, sample, bits) / maxval;
                g = 255 * tiff_get_sample(scanline, sample + 1, bits) / maxval;
                b = 255 * tiff_get_sample(scanline, sample + 2, bits) / maxval;

                if (alpha)
                {
                  a = 255 * tiff_get_sample(scanline, sample + 3, bits) / maxval;
                  r = (r * a + 255 * (255 - a)) / 255;
                  g = (g * a + 255 * (255 - a)) / 255;
                  b = (b * a + 255 * (255 - a)) / 255;
                }

                p[0] = r;
                p[1] = g;
                p[2] = b;
              }
            }
            else
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;

              if (alpha)
	      {
        	for (xcount = img->xsize, p = in + xstart * 3, scanptr = scanline;
                     xcount > 0;
                     xcount --, p += pstep, scanptr += 4)
        	{
                  p[0] = (scanptr[0] * scanptr[3] + 255 * (255 - scanptr[3])) / 255;
                  p[1] = (scanptr[1] * scanptr[3] + 255 * (255 - scanptr[3])) / 255;
                  p[2] = (scanptr[2] * scanptr[3] + 255 * (255 - scanptr[3])) / 255;
        	}
              }
	      else
              {
	      	for (xcount = img->xsize, p = in + xstart * 3, scanptr = scanline;
                     xcount > 0;
                     xcount --, p += pstep, scanptr += 3)
        	{
                  p[0] = scanptr[0];
                  p[1] = scanptr[1];
                  p[2] = scanptr[2];
        	}
	      }
            }

            if ((saturation != 100 || hue != 0) && bpp > 1)
              cfImageRGBAdjust(in, img->xsize, saturation, hue);

	    switch (img->colorspace)
	    {
	      default :
		  break;

	      case CF_IMAGE_WHITE :
		  cfImageRGBToWhite(in, out, img->xsize);
		  break;
	      case CF_IMAGE_RGB :
		  cfImageRGBToRGB(in, out, img->xsize);
		  break;
	      case CF_IMAGE_BLACK :
		  cfImageRGBToBlack(in, out, img->xsize);
		  break;
	      case CF_IMAGE_CMY :
		  cfImageRGBToCMY(in, out, img->xsize);
		  break;
	      case CF_IMAGE_CMYK :
		  cfImageRGBToCMYK(in, out, img->xsize);
		  break;
	    }

	    if (lut)
	      cfImageLut(out, img->xsize * bpp, lut);

            _cfImagePutRow(img, 0, y, img->xsize, out);
          }
        }
        else
        {
	  //
	  // Column major order...
	  //

          for (x = xstart, xcount = img->xsize, row = 0;
               xcount > 0;
               xcount --, x += xdir, row ++)
          {
            if (bits == 1)
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;
              for (ycount = img->ysize, scanptr = scanline, p = in + ystart * 3, bit = 0xf0;
                   ycount > 0;
                   ycount --, p += pstep)
              {
        	if (*scanptr & bit & 0x88)
                  p[0] = 255;
                else
                  p[0] = 0;

        	if (*scanptr & bit & 0x44)
                  p[1] = 255;
                else
                  p[1] = 0;

        	if (*scanptr & bit & 0x22)
                  p[2] = 255;
                else
                  p[2] = 0;

        	if (bit == 0xf0)
                  bit = 0x0f;
        	else
        	{
                  bit = 0xf0;
                  scanptr ++;
        	}
              }
            }
            else if (bits == 2 || bits == 4)
            {
	      //
	      // 3 samples per pixel, or 4 with alpha, packed without regard
	      // to byte boundaries...
	      //

              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;

              maxval = (1 << bits) - 1;

              for (ycount = img->ysize, sample = 0, p = in + ystart * 3;
                   ycount > 0;
                   ycount --, p += pstep, sample += samples)
              {
                r = 255 * tiff_get_sample(scanline, sample, bits) / maxval;
                g = 255 * tiff_get_sample(scanline, sample + 1, bits) / maxval;
                b = 255 * tiff_get_sample(scanline, sample + 2, bits) / maxval;

                if (alpha)
                {
                  a = 255 * tiff_get_sample(scanline, sample + 3, bits) / maxval;
                  r = (r * a + 255 * (255 - a)) / 255;
                  g = (g * a + 255 * (255 - a)) / 255;
                  b = (b * a + 255 * (255 - a)) / 255;
                }

                p[0] = r;
                p[1] = g;
                p[2] = b;
              }
            }
            else
            {
              if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
                goto fail;

              if (alpha)
	      {
		for (ycount = img->ysize, p = in + ystart * 3, scanptr = scanline;
                     ycount > 0;
                     ycount --, p += pstep, scanptr += 4)
        	{
                  p[0] = (scanptr[0] * scanptr[3] + 255 * (255 - scanptr[3])) / 255;
                  p[1] = (scanptr[1] * scanptr[3] + 255 * (255 - scanptr[3])) / 255;
                  p[2] = (scanptr[2] * scanptr[3] + 255 * (255 - scanptr[3])) / 255;
        	}
              }
	      else
	      {
		for (ycount = img->ysize, p = in + ystart * 3, scanptr = scanline;
                     ycount > 0;
                     ycount --, p += pstep, scanptr += 3)
        	{
                  p[0] = scanptr[0];
                  p[1] = scanptr[1];
                  p[2] = scanptr[2];
        	}
	      }
            }

            if ((saturation != 100 || hue != 0) && bpp > 1)
              cfImageRGBAdjust(in, img->ysize, saturation, hue);

	    switch (img->colorspace)
	    {
	      default :
		  break;

	      case CF_IMAGE_WHITE :
		  cfImageRGBToWhite(in, out, img->ysize);
		  break;
	      case CF_IMAGE_RGB :
		  cfImageRGBToRGB(in, out, img->ysize);
		  break;
	      case CF_IMAGE_BLACK :
		  cfImageRGBToBlack(in, out, img->ysize);
		  break;
	      case CF_IMAGE_CMY :
		  cfImageRGBToCMY(in, out, img->ysize);
		  break;
	      case CF_IMAGE_CMYK :
		  cfImageRGBToCMYK(in, out, img->ysize);
		  break;
	    }

	    if (lut)
	      cfImageLut(out, img->ysize * bpp, lut);

            _cfImagePutCol(img, x, 0, img->ysize, out);
          }
        }
        break;

    case PHOTOMETRIC_SEPARATED :
        inkset  = INKSET_CMYK;
        numinks = 4;

#ifdef TIFFTAG_NUMBEROFINKS
        if (!TIFFGetField(tif, TIFFTAG_INKSET, &inkset) &&
	    !TIFFGetField(tif, TIFFTAG_NUMBEROFINKS, &numinks))
#else
        if (!TIFFGetField(tif, TIFFTAG_INKSET, &inkset))
#endif // TIFFTAG_NUMBEROFINKS
	{
          DEBUG_puts("WARNING: No inkset or number-of-inks tag in the file!\n");
	}

	if (inkset == INKSET_CMYK || numinks == 4)
	{
          if (orientation < ORIENTATION_LEFTTOP)
          {
	    //
	    // Row major order...
	    //

            for (y = ystart, ycount = img->ysize, row = 0;
        	 ycount > 0;
        	 ycount --, y += ydir, row ++)
            {
              if (bits == 1)
              {
        	if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
        	  goto fail;
        	for (xcount = img->xsize, scanptr = scanline, p = in + xstart * 3, bit = 0xf0;
                     xcount > 0;
                     xcount --, p += pstep)
        	{
        	  if (*scanptr & bit & 0x11)
        	  {
                    p[0] = 0;
                    p[1] = 0;
                    p[2] = 0;
                  }
                  else
                  {
        	    if (*scanptr & bit & 0x88)
                      p[0] = 0;
                    else
                      p[0] = 255;

        	    if (*scanptr & bit & 0x44)
                      p[1] = 0;
                    else
                      p[1] = 255;

        	    if (*scanptr & bit & 0x22)
                      p[2] = 0;
                    else
                      p[2] = 255;
                  }

        	  if (bit == 0xf0)
                    bit = 0x0f;
        	  else
        	  {
                    bit = 0xf0;
                    scanptr ++;
        	  }
        	}
              }
              else if (bits == 2)
              {
        	if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
        	  goto fail;
        	for (xcount = img->xsize, scanptr = scanline, p = in + xstart * 3;
                     xcount > 0;
                     xcount --, p += pstep, scanptr ++)
        	{
        	  pixel = *scanptr;
        	  k     = 255 * (pixel & 3) / 3;
        	  if (k == 255)
        	  {
        	    p[0] = 0;
        	    p[1] = 0;
        	    p[2] = 0;
        	  }
        	  else
        	  {
                    pixel >>= 2;
                    b = 255 - 255 * (pixel & 3) / 3 - k;
                    if (b < 0)
                      p[2] = 0;
                    else if (b < 256)
                      p[2] = b;
                    else
                      p[2] = 255;

                    pixel >>= 2;
                    g = 255 - 255 * (pixel & 3) / 3 - k;
                    if (g < 0)
                      p[1] = 0;
                    else if (g < 256)
                      p[1] = g;
                    else
                      p[1] = 255;

                    pixel >>= 2;
                    r = 255 - 255 * (pixel & 3) / 3 - k;
                    if (r < 0)
                      p[0] = 0;
                    else if (r < 256)
                      p[0] = r;
                    else
                      p[0] = 255;
                  }
        	}
              }
              else if (bits == 4)
              {
        	if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
        	  goto fail;
        	for (xcount = img->xsize, scanptr = scanline, p = in + xstart * 3;
                     xcount > 0;
                     xcount --, p += pstep, scanptr += 2)
        	{
        	  pixel = scanptr[1];
        	  k     = 255 * (pixel & 15) / 15;
        	  if (k == 255)
        	  {
        	    p[0] = 0;
        	    p[1] = 0;
        	    p[2] = 0;
        	  }
        	  else
        	  {
                    pixel >>= 4;
                    b = 255 - 255 * (pixel & 15) / 15 - k;
                    if (b < 0)
                      p[2] = 0;
                    else if (b < 256)
                      p[2] = b;
                    else
                      p[2] = 255;

                    pixel = scanptr[0];
                    g = 255 - 255 * (pixel & 15) / 15 - k;
                    if (g < 0)
                      p[1] = 0;
                    else if (g < 256)
                      p[1] = g;
                    else
                      p[1] = 255;

                    pixel >>= 4;
                    r = 255 - 255 * (pixel & 15) / 15 - k;
                    if (r < 0)
                      p[0] = 0;
                    else if (r < 256)
                      p[0] = r;
                    else
                      p[0] = 255;
                  }
        	}
              }
              else if (img->colorspace == CF_IMAGE_CMYK)
	      {
	        //
	        // Copy the CMYK samples as they are and store the row here:
	        // the RGB conversion below works on "in", which this branch
	        // does not fill, and would overwrite the row with black
	        // (OpenPrinting/cups-filters#602).
	        //

	        if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
	          goto fail;

		for (xcount = img->xsize, p = out + xstart * 4, scanptr = scanline;
		     xcount > 0;
		     xcount --, p += xdir * 4, scanptr += 4)
		  memcpy(p, scanptr, 4);

		if (lut)
		  cfImageLut(out, img->xsize * 4, lut);

		_cfImagePutRow(img, 0, y, img->xsize, out);
		continue;
	      }
	      else
              {
        	if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
        	  goto fail;

        	for (xcount = img->xsize, p = in + xstart * 3, scanptr = scanline;
                     xcount > 0;
                     xcount --, p += pstep, scanptr += 4)
        	{
        	  k = scanptr[3];
        	  if (k == 255)
        	  {
        	    p[0] = 0;
        	    p[1] = 0;
        	    p[2] = 0;
        	  }
        	  else
        	  {
                    r = 255 - scanptr[0] - k;
                    if (r < 0)
                      p[0] = 0;
                    else if (r < 256)
                      p[0] = r;
                    else
                      p[0] = 255;

                    g = 255 - scanptr[1] - k;
                    if (g < 0)
                      p[1] = 0;
                    else if (g < 256)
                      p[1] = g;
                    else
                      p[1] = 255;

                    b = 255 - scanptr[2] - k;
                    if (b < 0)
                      p[2] = 0;
                    else if (b < 256)
                      p[2] = b;
                    else
                      p[2] = 255;
        	  }
        	}
              }

              if ((saturation != 100 || hue != 0) && bpp > 1)
        	cfImageRGBAdjust(in, img->xsize, saturation, hue);

	      switch (img->colorspace)
	      {
		default :
		    break;

		case CF_IMAGE_WHITE :
		    cfImageRGBToWhite(in, out, img->xsize);
		    break;
		case CF_IMAGE_RGB :
		    cfImageRGBToRGB(in, out, img->xsize);
		    break;
		case CF_IMAGE_BLACK :
		    cfImageRGBToBlack(in, out, img->xsize);
		    break;
		case CF_IMAGE_CMY :
		    cfImageRGBToCMY(in, out, img->xsize);
		    break;
		case CF_IMAGE_CMYK :
		    cfImageRGBToCMYK(in, out, img->xsize);
		    break;
	      }

	      if (lut)
	        cfImageLut(out, img->xsize * bpp, lut);

              _cfImagePutRow(img, 0, y, img->xsize, out);
            }
          }
          else
          {
	    //
	    // Column major order...
	    //

            for (x = xstart, xcount = img->xsize, row = 0;
        	 xcount > 0;
        	 xcount --, x += xdir, row ++)
            {
              if (bits == 1)
              {
        	if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
        	  goto fail;
        	for (ycount = img->ysize, scanptr = scanline, p = in + xstart * 3, bit = 0xf0;
                     ycount > 0;
                     ycount --, p += pstep)
        	{
        	  if (*scanptr & bit & 0x11)
        	  {
                    p[0] = 0;
                    p[1] = 0;
                    p[2] = 0;
                  }
                  else
                  {
        	    if (*scanptr & bit & 0x88)
                      p[0] = 0;
                    else
                      p[0] = 255;

        	    if (*scanptr & bit & 0x44)
                      p[1] = 0;
                    else
                      p[1] = 255;

        	    if (*scanptr & bit & 0x22)
                      p[2] = 0;
                    else
                      p[2] = 255;
                  }

        	  if (bit == 0xf0)
                    bit = 0x0f;
        	  else
        	  {
                    bit = 0xf0;
                    scanptr ++;
        	  }
        	}
              }
              else if (bits == 2)
              {
        	if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
        	  goto fail;
        	for (ycount = img->ysize, scanptr = scanline, p = in + xstart * 3;
                     ycount > 0;
                     ycount --, p += pstep, scanptr ++)
        	{
        	  pixel = *scanptr;
        	  k     = 255 * (pixel & 3) / 3;
        	  if (k == 255)
        	  {
        	    p[0] = 0;
        	    p[1] = 0;
        	    p[2] = 0;
        	  }
        	  else
        	  {
                    pixel >>= 2;
                    b = 255 - 255 * (pixel & 3) / 3 - k;
                    if (b < 0)
                      p[2] = 0;
                    else if (b < 256)
                      p[2] = b;
                    else
                      p[2] = 255;

                    pixel >>= 2;
                    g = 255 - 255 * (pixel & 3) / 3 - k;
                    if (g < 0)
                      p[1] = 0;
                    else if (g < 256)
                      p[1] = g;
                    else
                      p[1] = 255;

                    pixel >>= 2;
                    r = 255 - 255 * (pixel & 3) / 3 - k;
                    if (r < 0)
                      p[0] = 0;
                    else if (r < 256)
                      p[0] = r;
                    else
                      p[0] = 255;
                  }
        	}
              }
              else if (bits == 4)
              {
        	if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
        	  goto fail;
        	for (ycount = img->ysize, scanptr = scanline, p = in + xstart * 3;
                     ycount > 0;
                     ycount --, p += pstep, scanptr += 2)
        	{
        	  pixel = scanptr[1];
        	  k     = 255 * (pixel & 15) / 15;
        	  if (k == 255)
        	  {
        	    p[0] = 0;
        	    p[1] = 0;
        	    p[2] = 0;
        	  }
        	  else
        	  {
                    pixel >>= 4;
                    b = 255 - 255 * (pixel & 15) / 15 - k;
                    if (b < 0)
                      p[2] = 0;
                    else if (b < 256)
                      p[2] = b;
                    else
                      p[2] = 255;

                    pixel = scanptr[0];
                    g = 255 - 255 * (pixel & 15) / 15 - k;
                    if (g < 0)
                      p[1] = 0;
                    else if (g < 256)
                      p[1] = g;
                    else
                      p[1] = 255;

                    pixel >>= 4;
                    r = 255 - 255 * (pixel & 15) / 15 - k;
                    if (r < 0)
                      p[0] = 0;
                    else if (r < 256)
                      p[0] = r;
                    else
                      p[0] = 255;
                  }
        	}
              }
              else if (img->colorspace == CF_IMAGE_CMYK)
	      {
	        if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
	          goto fail;
		_cfImagePutCol(img, x, 0, img->ysize, scanline);
	      }
              else
              {
        	if (TIFFReadScanline(tif, scanline, row, 0) <= 0)
        	  goto fail;

        	for (ycount = img->ysize, p = in + xstart * 3, scanptr = scanline;
                     ycount > 0;
                     ycount --, p += pstep, scanptr += 4)
        	{
        	  k = scanptr[3];
        	  if (k == 255)
        	  {
        	    p[0] = 0;
        	    p[1] = 0;
        	    p[2] = 0;
        	  }
        	  else
        	  {
                    r = 255 - scanptr[0] - k;
                    if (r < 0)
                      p[0] = 0;
                    else if (r < 256)
                      p[0] = r;
                    else
                      p[0] = 255;

                    g = 255 - scanptr[1] - k;
                    if (g < 0)
                      p[1] = 0;
                    else if (g < 256)
                      p[1] = g;
                    else
                      p[1] = 255;

                    b = 255 - scanptr[2] - k;
                    if (b < 0)
                      p[2] = 0;
                    else if (b < 256)
                      p[2] = b;
                    else
                      p[2] = 255;
        	  }
        	}
              }

              if ((saturation != 100 || hue != 0) && bpp > 1)
        	cfImageRGBAdjust(in, img->ysize, saturation, hue);

	      switch (img->colorspace)
	      {
		default :
		    break;

		case CF_IMAGE_WHITE :
		    cfImageRGBToWhite(in, out, img->ysize);
		    break;
		case CF_IMAGE_RGB :
		    cfImageRGBToRGB(in, out, img->ysize);
		    break;
		case CF_IMAGE_BLACK :
		    cfImageRGBToBlack(in, out, img->ysize);
		    break;
		case CF_IMAGE_CMY :
		    cfImageRGBToCMY(in, out, img->ysize);
		    break;
		case CF_IMAGE_CMYK :
		    cfImageRGBToCMYK(in, out, img->ysize);
		    break;
	      }

	      if (lut)
	        cfImageLut(out, img->ysize * bpp, lut);

              _cfImagePutCol(img, x, 0, img->ysize, out);
            }
          }

          break;
	}

    default :
	DEBUG_puts("DEBUG: Unknown TIFF photometric value!\n");
	goto fail;
  }

  //
  // Free temporary buffers, close the TIFF file, and return.
  //

  _TIFFfree(scanline);
  free(in);
  free(out);

  TIFFClose(tif);
  fclose(fp);
  return (0);

fail:
  _TIFFfree(scanline);
  free(in);
  free(out);

  TIFFClose(tif);
  fclose(fp);
  return (-1);
}


//
// 'tiff_get_sample()' - Get a packed sample from a scanline.
//
// Samples of 1, 2, or 4 bits are packed from the most significant bit on and
// never span two bytes.
//

static int				// O - Sample value
tiff_get_sample(
    const cf_ib_t *scanline,		// I - Scanline buffer
    size_t        sample,		// I - Index of sample in scanline
    int           bits)			// I - Bits per sample (1, 2, or 4)
{
  size_t	pos = sample * bits;	// Bit position of sample


  return ((scanline[pos / 8] >> (8 - bits - pos % 8)) & ((1 << bits) - 1));
}
#endif // HAVE_LIBTIFF
