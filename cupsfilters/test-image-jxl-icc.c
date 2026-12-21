//
// Regression test for the output color space of _cfImageReadJPEGXL() in
// libcupsfilters.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//
// For a lossy JPEG XL image with an ICC profile that libjxl cannot describe
// as a JxlColorEncoding, libjxl hands out linear sRGB unless the caller asks
// for another output color space.  _cfImageReadJPEGXL() takes the pixels as
// gamma encoded sRGB, so these images were read far too dark: mid gray 128
// came out as 56.
//
// The test builds an RGB profile with the Adobe RGB (1998) primaries and a
// gamma of 563/256 with lcms2, encodes an 8x8 image of RGB 128 with it with
// libjxl, lossy and lossless, opens each with cfImageOpen() and checks the
// pixels.  Generating the image here keeps binary sample files out of the
// repository.
//

#include <cupsfilters/image.h>
#include <jxl/encode.h>
#include <lcms2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TEST_SIZE	8


//
// 'write_jxl()' - Write a gray 128 JPEG XL image with an Adobe RGB like
//                 ICC profile.
//

static int				// O - 0 on success, -1 on error
write_jxl(const char *filename,		// I - File to write
          int        lossless)		// I - Lossless encoding?
{
  cmsCIExyY		white;		// D65 white point
  cmsCIExyYTRIPLE	primaries =	// Adobe RGB (1998) primaries
  {
    { 0.64, 0.33, 1.0 },
    { 0.21, 0.71, 1.0 },
    { 0.15, 0.06, 1.0 }
  };
  cmsToneCurve		*curve,		// Transfer curve
			*curves[3];	// Curves for R, G and B
  cmsHPROFILE		profile;	// ICC profile
  cmsUInt32Number	icc_size = 0;	// Size of the profile
  unsigned char		*icc = NULL;	// Profile data
  unsigned char		pixels[TEST_SIZE * TEST_SIZE * 3];
					// Image data
  unsigned char		out[65536],	// Encoded image
			*outptr = out;	// Current position in it
  size_t		avail = sizeof(out);
					// Space left
  JxlEncoder		*enc;		// Encoder
  JxlEncoderFrameSettings *settings;	// Frame settings
  JxlBasicInfo		info;		// Image information
  JxlPixelFormat	format = { 3, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0 };
  FILE			*fp;		// Output file
  int			ret = -1;	// Return value


  cmsWhitePointFromTemp(&white, 6504);
  curve = cmsBuildGamma(NULL, 563.0 / 256.0);
  curves[0] = curves[1] = curves[2] = curve;
  profile = cmsCreateRGBProfile(&white, &primaries, curves);
  cmsFreeToneCurve(curve);
  if (!profile)
    return (-1);

  if (cmsSaveProfileToMem(profile, NULL, &icc_size) &&
      (icc = malloc(icc_size)) != NULL &&
      !cmsSaveProfileToMem(profile, icc, &icc_size))
  {
    free(icc);
    icc = NULL;
  }
  cmsCloseProfile(profile);
  if (!icc)
    return (-1);

  memset(pixels, 128, sizeof(pixels));

  enc = JxlEncoderCreate(NULL);
  JxlEncoderInitBasicInfo(&info);
  info.xsize                 = TEST_SIZE;
  info.ysize                 = TEST_SIZE;
  info.bits_per_sample       = 8;
  info.uses_original_profile = lossless ? JXL_TRUE : JXL_FALSE;
  settings                   = JxlEncoderFrameSettingsCreate(enc, NULL);

  if (JxlEncoderSetBasicInfo(enc, &info) == JXL_ENC_SUCCESS &&
      JxlEncoderSetICCProfile(enc, icc, icc_size) == JXL_ENC_SUCCESS &&
      (lossless ? JxlEncoderSetFrameLossless(settings, JXL_TRUE) :
		  JxlEncoderSetFrameDistance(settings, 0.5)) ==
	  JXL_ENC_SUCCESS &&
      JxlEncoderAddImageFrame(settings, &format, pixels, sizeof(pixels)) ==
	  JXL_ENC_SUCCESS)
  {
    JxlEncoderCloseInput(enc);
    if (JxlEncoderProcessOutput(enc, &outptr, &avail) == JXL_ENC_SUCCESS &&
	(fp = fopen(filename, "wb")) != NULL)
    {
      if (fwrite(out, 1, (size_t)(outptr - out), fp) ==
	  (size_t)(outptr - out))
	ret = 0;
      fclose(fp);
    }
  }

  JxlEncoderDestroy(enc);
  free(icc);

  return (ret);
}


//
// 'check_image()' - Write a test image, read it back and check the pixels.
//

static int				// O - 0 on success, 1 on failure
check_image(const char *name,		// I - Test case name
            const char *filename,	// I - Scratch file
            int        lossless)	// I - Lossless encoding?
{
  cf_image_t	*img;			// Image
  cf_ib_t	row[TEST_SIZE * 3];	// Row of pixels
  int		i, failed = 0;		// Looping var and result


  if (write_jxl(filename, lossless))
  {
    printf("FAIL: %s: unable to write the test image\n", name);
    return (1);
  }

  if ((img = cfImageOpen(filename, CF_IMAGE_RGB, CF_IMAGE_WHITE, 100, 0,
                         NULL)) == NULL)
  {
    printf("FAIL: %s: cfImageOpen() returned NULL\n", name);
    return (1);
  }

  // Lossy encoding moves the values a little
  cfImageGetRow(img, 0, TEST_SIZE / 2, TEST_SIZE, row);
  for (i = 0; i < TEST_SIZE * 3; i ++)
    if (row[i] < 120 || row[i] > 136)
    {
      printf("FAIL: %s: pixel value %d, expected about 128\n", name, row[i]);
      failed = 1;
      break;
    }

  cfImageClose(img);

  if (!failed)
    printf("PASS: %s\n", name);

  return (failed);
}


//
// 'main()' - Run the regression test.
//

int					// O - Exit status
main(void)
{
  char		filename[1024];		// Scratch file
  const char	*tmpdir;		// Temporary directory
  int		fd,			// Scratch file descriptor
		failures = 0;		// Number of failures


  if ((tmpdir = getenv("TMPDIR")) == NULL)
    tmpdir = "/tmp";

  snprintf(filename, sizeof(filename), "%s/test-image-jxl-XXXXXX", tmpdir);
  if ((fd = mkstemp(filename)) < 0)
  {
    perror(filename);
    return (1);
  }
  close(fd);

  failures += check_image("lossy JPEG XL with an Adobe RGB profile", filename,
                          0);
  failures += check_image("lossless JPEG XL with an Adobe RGB profile",
                          filename, 1);

  unlink(filename);

  return (failures ? 1 : 0);
}
