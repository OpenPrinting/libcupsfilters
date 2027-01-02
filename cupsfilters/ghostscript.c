//
// Ghostscript filter function for libcupsfilters.
//
// Used for PostScript -> PDF, PDF -> Raster, PDF -> PCL-XL
//
// Copyright (c) 2008-2020, Till Kamppeter
// Copyright (c) 2011, Tim Waugh
// Copyright (c) 2011-2013, Richard Hughes
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <config.h>
#include <cups/cups.h>

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <fcntl.h>
#include <limits.h>
#include <cups/raster.h>
#include <cupsfilters/colormanager.h>
#include <cupsfilters/raster.h>
#include <cupsfilters/ipp.h>
#include <cupsfilters/filter.h>
#include <cupsfilters/pdf.h>
#include <cupsfilters/libcups2-private.h>
#include "ipp-options-private.h"
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>

#define PDF_MAX_CHECK_COMMENT_LINES	20

// Ghostscript document type.
typedef enum gs_doc_e	// @private@
{
  GS_DOC_TYPE_PDF,      // PDF document
  GS_DOC_TYPE_PS,       // PostScript document
  GS_DOC_TYPE_EMPTY,    // Empty document
  GS_DOC_TYPE_UNKNOWN   // Unknown document type
} gs_doc_t;

typedef cups_page_header_t gs_page_header;	// @private@

// Ghostscript halftone type.
typedef enum cups_halftone_type_e	// @private@
{
  HALFTONE_DEFAULT,         // Default halftone type
  HALFTONE_STOCHASTIC,      // Stochastic halftone type
  HALFTONE_FOO2ZJS,         // foo2zjs halftone type
  HALFTONE_BI_LEVEL,         // Bi-level halftone type
  HALFTONE_DITHERING,         // Dithering halftone type
  HALFTONE_GENORDERED,      // Generalized ordered halftone type
  HALFTONE_SPOT,           // Spot halftone type
} cups_halftone_type_t;

static const char *ht_spot_functions[] =
{
  "{dup mul exch dup mul add 1 exch sub}",         /* 0  SimpleDot */
  "{dup mul exch dup mul add 1 sub}",              /* 1  InvertedSimpleDot */
  "{360 mul sin 2 div exch 360 mul sin 2 div add}",/* 2  DoubleDot */
  "{360 mul sin 2 div exch 360 mul sin 2 div add neg}",/* 3 InvertedDoubleDot */
  "{180 mul cos exch 180 mul cos add 2 div}",      /* 4  CosineDot */
  "{360 mul sin 2 div exch 2 div 360 mul sin 2 div add}",    /* 5  Double */
  "{360 mul sin 2 div exch 2 div 360 mul sin 2 div add neg}",/* 6  InvertedDouble */
  "{exch pop abs neg}",                            /* 7  Line */
  "{pop}",                                         /* 8  LineX */
  "{exch pop}",                                    /* 9  LineY */
  "{abs exch abs 2 copy add 1.0 le"
  " {dup mul exch dup mul add 1 exch sub}"
  " {1 sub dup mul exch 1 sub dup mul add 1 sub}"
  " ifelse}",                                      /* 10 Round */
  "{abs exch abs 2 copy 3 mul exch 4 mul add 3 sub dup 0 lt"
  " {pop dup mul exch 0.75 div dup mul add 4 div 1 exch sub}"
  " {dup 1 gt"
  " {pop 1 exch sub dup mul exch 1 exch sub 0.75 div dup mul add 4 div 1 sub}"
  " {0.5 exch sub exch pop exch pop}}"
  " ifelse}ifelse}",                               /* 11 Ellipse */
  "{dup mul 0.9 mul exch dup mul add 1 exch sub}", /* 12 EllipseA */
  "{dup mul 0.9 mul exch dup mul add 1 sub}",      /* 13 InvertedEllipseA */
  "{dup 5 mul 8 div mul exch dup mul exch add sqrt 1 exch sub}", /* 14 EllipseB */
  "{dup mul exch dup mul 0.9 mul add 1 exch sub}", /* 15 EllipseC */
  "{dup mul exch dup mul 0.9 mul add 1 sub}",      /* 16 InvertedEllipseC */
  "{abs exch abs 2 copy lt {exch} if pop neg}",    /* 17 Square */
  "{abs exch abs 2 copy gt {exch} if pop neg}",    /* 18 Cross */
  "{abs exch abs 0.9 mul add 2 div}",              /* 19 Rhomboid */
  "{abs exch abs 2 copy add 0.75 le"
  " {dup mul exch dup mul add 1 exch sub}"
  " {2 copy add 1.23 le"
  " {0.85 mul add 1 exch sub}"
  " {1 sub dup mul exch 1 sub dup mul add 1 sub}"
  " ifelse} ifelse}"                               /* 20 Diamond */
};
#define HT_SPOT_FUNCTIONS_COUNT ((int)(sizeof(ht_spot_functions)/sizeof(ht_spot_functions[0])))

//
// Searchable PDF output uses the pdfocr8/pdfocr24 devices of Ghostscript,
// which run Tesseract on the rendered pages. Tesseract finds its
// "*.traineddata" files via TESSDATA_PREFIX, and the distributions
// install them in different places, so we locate them ourselves.
//

typedef struct ocr_settings_s           // Resolved OCR settings @private@
{
  char language[256];                   // Tesseract language(s), "eng+deu"
  int engine;                           // -dOCREngine, -1 = not set
  int fallback;                         // 1 = raster-only PDF on failure
  int resolution;                       // dpi, 0 = use Raster header
  char tessdata_dir[1024];              // Directory with *.traineddata
} ocr_settings_t;

static const char *ocr_tessdata_candidates[] =
{
  "/usr/share/tesseract-ocr/5/tessdata",
  "/usr/share/tesseract-ocr/4.00/tessdata",
  "/usr/share/tesseract/tessdata",
  "/usr/share/tessdata",
  "/usr/local/share/tesseract-ocr/5/tessdata",
  "/usr/local/share/tessdata",
  "/opt/homebrew/share/tessdata",
  "/opt/local/share/tessdata",
  NULL
};


static int                              // O - 1 if true/on/yes
ocr_option_is_true(const char *t)       // I - Option value
{
  return (t && (!strcasecmp(t, "true") || !strcasecmp(t, "on") ||
		!strcasecmp(t, "yes") || !strcmp(t, "1")));
}


//
// 'ocr_resolve_settings()' - Determine the OCR settings from the job
//                            options and the defaults
//

static void
ocr_resolve_settings(cf_filter_data_t *data, // I - Job data
		     ocr_settings_t *s)      // O - Settings
{
  const char *t;
  int num_options = data ? data->num_options : 0;
  cups_option_t *options = data ? data->options : NULL;
  char *q;

  memset(s, 0, sizeof(*s));
  strncpy(s->language, "eng", sizeof(s->language) - 1);
  s->engine = -1;
  s->fallback = 1;

  // Job options
  if ((t = cupsGetOption("ocr-language", num_options, options)) != NULL ||
      (t = cupsGetOption("OCRLanguage", num_options, options)) != NULL)
    strncpy(s->language, t, sizeof(s->language) - 1);
  if ((t = cupsGetOption("ocr-engine", num_options, options)) != NULL)
    s->engine = atoi(t);
  if ((t = cupsGetOption("ocr-fallback", num_options, options)) != NULL)
    s->fallback = ocr_option_is_true(t);
  if ((t = cupsGetOption("ocr-resolution", num_options, options)) != NULL)
    s->resolution = atoi(t);
  if ((t = cupsGetOption("ocr-tessdata-dir", num_options, options)) != NULL)
    strncpy(s->tessdata_dir, t, sizeof(s->tessdata_dir) - 1);

  // The language string goes onto the command line and into file names
  for (q = s->language; *q; q ++)
    if (!isalnum((unsigned char)*q) && *q != '_' && *q != '+' && *q != '/' &&
	*q != '-')
      *q = '_';
  if (s->engine > 3)
    s->engine = -1;
  if (s->resolution < 0)
    s->resolution = 0;
}


//
// 'ocr_gs_has_device()' - Check whether "gs -h" lists the given device
//

static int                              // O - 1 if device available
ocr_gs_has_device(const char *device,   // I - Device name
		  cf_logfunc_t log,     // I - Log function
		  void *ld)             // I - Log function data
{
  char command[2048];
  char *output = NULL,
       *p;
  size_t len = 0,
         size = 0,
         n,
         devlen = strlen(device);
  FILE *fp;
  int found = 0;

  snprintf(command, sizeof(command), "%s -h 2>&1", CUPS_GHOSTSCRIPT);
  if ((fp = popen(command, "r")) == NULL)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: OCR: Unable to run \"%s\": %s",
		 command, strerror(errno));
    return (0);
  }

  // Read the complete output
  while (1)
  {
    if (len + 4096 + 1 > size)
    {
      size = size ? size * 2 : 16384;
      if ((p = realloc(output, size)) == NULL)
	break;
      output = p;
    }
    n = fread(output + len, 1, 4096, fp);
    if (n == 0)
      break;
    len += n;
  }
  pclose(fp);
  if (!output)
    return (0);
  output[len] = '\0';

  // The device name must be a separate word
  for (p = output; (p = strstr(p, device)) != NULL; p += devlen)
    if ((p == output || isspace((unsigned char)p[-1])) &&
	(p[devlen] == '\0' || isspace((unsigned char)p[devlen])))
    {
      found = 1;
      break;
    }

  free(output);
  return (found);
}


//
// 'ocr_languages_in_dir()' - Check whether a directory has the
//                            "<lang>.traineddata" file of each language
//

static int                              // O - 1 if all found
ocr_languages_in_dir(const char *dir,   // I - Directory to check
		     const char *languages, // I - "eng" or "eng+deu"
		     char *missing,     // O - First missing language
		     size_t missing_size) // I - Size of missing buffer
{
  const char *start = languages,
             *end;
  char lang[256],
       path[2048];
  size_t n;

  if (!dir || !dir[0])
    return (0);

  while (*start)
  {
    if ((end = strchr(start, '+')) == NULL)
      end = start + strlen(start);
    n = (size_t)(end - start);
    if (n > 0)
    {
      if (n >= sizeof(lang))
	n = sizeof(lang) - 1;
      memcpy(lang, start, n);
      lang[n] = '\0';
      snprintf(path, sizeof(path), "%s/%s.traineddata", dir, lang);
      if (access(path, R_OK) != 0)
      {
	if (missing)
	  snprintf(missing, missing_size, "%s", lang);
	return (0);
      }
    }
    start = (*end == '+' ? end + 1 : end);
  }

  return (1);
}


//
// 'ocr_find_tessdata()' - Find the Tesseract language data: requested
//                         directory, TESSDATA_PREFIX, well-known places
//

static int                              // O - 1 if found
ocr_find_tessdata(ocr_settings_t *s,    // I/O - Settings (tessdata_dir gets
                                        //       set on success)
		  cf_logfunc_t log,     // I - Log function
		  void *ld)             // I - Log function data
{
  const char *t;
  char missing[256] = "";
  int i;

  if (s->tessdata_dir[0])
  {
    if (ocr_languages_in_dir(s->tessdata_dir, s->language, missing,
			     sizeof(missing)))
      return (1);
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: OCR: Tesseract language data for "
		 "\"%s\" not found in requested directory \"%s\"",
		 missing, s->tessdata_dir);
    return (0);
  }

  if ((t = getenv("TESSDATA_PREFIX")) != NULL && t[0] &&
      ocr_languages_in_dir(t, s->language, missing, sizeof(missing)))
  {
    strncpy(s->tessdata_dir, t, sizeof(s->tessdata_dir) - 1);
    return (1);
  }

  for (i = 0; ocr_tessdata_candidates[i]; i ++)
    if (ocr_languages_in_dir(ocr_tessdata_candidates[i], s->language,
			     missing, sizeof(missing)))
    {
      strncpy(s->tessdata_dir, ocr_tessdata_candidates[i],
	      sizeof(s->tessdata_dir) - 1);
      return (1);
    }

  if (log) log(ld, CF_LOGLEVEL_ERROR,
	       "cfFilterGhostscript: OCR: Tesseract language data "
	       "\"%s.traineddata\" (languages: \"%s\") not found. Install the "
	       "Tesseract language pack or set TESSDATA_PREFIX.",
	       missing[0] ? missing : s->language, s->language);
  return (0);
}


//
// 'ocr_check_available()' - Check whether OCR output is possible
//

static int                              // O - 1 if OCR is possible
ocr_check_available(ocr_settings_t *s,  // I/O - Settings
		    cf_logfunc_t log,   // I - Log function
		    void *ld)           // I - Log function data
{
  if (!ocr_gs_has_device("pdfocr8", log, ld))
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: OCR: Ghostscript (%s) does not provide "
		 "the \"pdfocr8\" output device, it is probably built without "
		 "Tesseract OCR support.", CUPS_GHOSTSCRIPT);
    return (0);
  }

  if (!ocr_find_tessdata(s, log, ld))
    return (0);

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterGhostscript: OCR: Using Tesseract language data for "
	       "\"%s\" from \"%s\"", s->language, s->tessdata_dir);
  return (1);
}


//
// 'copy_fd_to_fd()' - Copy the contents of one file descriptor to another
//

static int                              // O - 0 on success
copy_fd_to_fd(int infd,                 // I - Source
	      int outfd)                // I - Destination
{
  char buf[65536];
  ssize_t n, w, off;

  while ((n = read(infd, buf, sizeof(buf))) > 0)
    for (off = 0; off < n; off += w)
      if ((w = write(outfd, buf + off, (size_t)(n - off))) <= 0)
	return (-1);

  return (n < 0 ? -1 : 0);
}


static gs_doc_t
parse_doc_type(FILE *fp)
{
  char buf[5];
  int is_empty = 1;
  gs_doc_t type = GS_DOC_TYPE_UNKNOWN;

  // get the first few bytes of the file
  rewind(fp);
  // skip until PDF/PS start header
  while (fgets(buf, sizeof(buf), fp) != 0)
  {
    if (is_empty && buf[0] != '\n')
      is_empty = 0;
    if (strncmp(buf ,"%PDF", 4) == 0)
      type = GS_DOC_TYPE_PDF;
    if (strncmp(buf, "%!", 2) == 0)
      type = GS_DOC_TYPE_PS;
    if (type != GS_DOC_TYPE_UNKNOWN)
      break;
  }
  if (is_empty)
    type = GS_DOC_TYPE_EMPTY;
  rewind(fp);
  return (type);
}

static void
parse_pdf_header_options(FILE *fp,
			 gs_page_header *h)
{
  char buf[4096];
  int i;

  rewind(fp);
  // skip until PDF start header
  while (fgets(buf, sizeof(buf), fp) != 0)
    if (strncmp(buf, "%PDF", 4) == 0)
      break;
  for (i = 0; i < PDF_MAX_CHECK_COMMENT_LINES; i++)
  {
    if (fgets(buf, sizeof(buf), fp) == 0)
      break;
    if (strncmp(buf, "%%PDFTOPDFNumCopies", 19) == 0)
    {
      char *p;

      p = strchr(buf + 19, ':');
      if (!p)
      {
        h->NumCopies = 1;
        continue;
      }
      h->NumCopies = atoi(p + 1);
    }
    else if (strncmp(buf, "%%PDFTOPDFCollate", 17) == 0)
    {
      char *p;

      p = strchr(buf + 17, ':');
      if (!p)
      {
        h->Collate = CUPS_FALSE;
        continue;
      }
      p ++;
      while (*p == ' ' || *p == '\t')
	p ++;
      if (strncasecmp(p, "true", 4) == 0)
        h->Collate = CUPS_TRUE;
      else
        h->Collate = CUPS_FALSE;
    }
  }
}

static void
header_to_gs_args(gs_page_header *h,
		  cups_array_t *gs_args,
		  cf_filter_out_format_t outformat,
		  int pxlcolor)
{
  int i;
  char tmpstr[1024];

  // Simple boolean, enumerated choice, numerical, and string parameters
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
  {
    if (outformat != CF_FILTER_OUT_FORMAT_APPLE_RASTER &&
	(h->MediaClass[0] != '\0'))
    {
      snprintf(tmpstr, sizeof(tmpstr), "-sMediaClass=%s", h->MediaClass);
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->MediaColor[0] != '\0')
    {
      snprintf(tmpstr, sizeof(tmpstr), "-sMediaColor=%s", h->MediaColor);
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->MediaType[0] != '\0')
    {
      snprintf(tmpstr, sizeof(tmpstr), "-sMediaType=%s", h->MediaType);
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->OutputType[0] != '\0')
    {
      snprintf(tmpstr, sizeof(tmpstr), "-sOutputType=%s", h->OutputType);
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->AdvanceDistance)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dAdvanceDistance=%d",
	       (int)(h->AdvanceDistance));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->AdvanceMedia)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dAdvanceMedia=%d",
	       (int)(h->AdvanceMedia));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->Collate)
      cupsArrayAdd(gs_args, strdup("-dCollate"));
    if (h->CutMedia)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dCutMedia=%d",
	       (int)(h->CutMedia));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
  }
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PXL)
  {
    // PDF output is only for turning PostScript input data into PDF
    // not for sending PDF to a PDF printer (this is done by pdftopdf)
    // therefore we do not apply duplex/tumble here.
    if (h->Duplex)
      cupsArrayAdd(gs_args, strdup("-dDuplex"));
  }
  if (outformat != CF_FILTER_OUT_FORMAT_PCLM)
  {
    // In PCLM we have our own method to generate the needed
    // resolution, to respect the printer's supported resolutions for
    // PCLm, so this is only for non-PCLm output formats
    snprintf(tmpstr, sizeof(tmpstr), "-r%dx%d",
	     h->HWResolution[0], h->HWResolution[1]);
    cupsArrayAdd(gs_args, strdup(tmpstr));
  }
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
  {
    if (h->InsertSheet)
      cupsArrayAdd(gs_args, strdup("-dInsertSheet"));
    if (h->Jog)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dJog=%d",
	       (int)(h->Jog));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->LeadingEdge)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dLeadingEdge=%d",
	       (int)(h->LeadingEdge));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->ManualFeed)
      cupsArrayAdd(gs_args, strdup("-dManualFeed"));
  }
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PXL)
  {
    if (h->MediaPosition)
    {
      int mediapos;
      if (outformat == CF_FILTER_OUT_FORMAT_PXL)
      {
	// Convert PWG MediaPosition values to PXL-ones
	if (h->MediaPosition == 1) // Main
	  mediapos = 4;
	else if (h->MediaPosition == 2) // Alternate
	  mediapos = 5;
	else if (h->MediaPosition == 3) // Large Capacity
	  mediapos = 7;
	else if (h->MediaPosition == 4) // Manual
	  mediapos = 2;
	else if (h->MediaPosition == 5) // Envelope
	  mediapos = 6;
	else if (h->MediaPosition == 11) // Top
	  mediapos = 4;
	else if (h->MediaPosition == 12) // Middle
	  mediapos = 5;
	else if (h->MediaPosition == 13) // Bottom
	  mediapos = 7;
	else if (h->MediaPosition == 19) // Bypass
	  mediapos = 3;
	else if (h->MediaPosition == 20) // Tray 1
	  mediapos = 3;
	else if (h->MediaPosition == 21) // Tray 2
	  mediapos = 4;
	else if (h->MediaPosition == 22) // Tray 3
	  mediapos = 5;
	else if (h->MediaPosition == 23) // Tray 4
	  mediapos = 7;
	else
	  mediapos = 0;
      }
      else
	mediapos = h->MediaPosition;
      snprintf(tmpstr, sizeof(tmpstr), "-dMediaPosition=%d",
	       (int)(mediapos));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
  }
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
  {
    if (h->MediaWeight)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dMediaWeight=%d",
	       (int)(h->MediaWeight));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->MirrorPrint)
      cupsArrayAdd(gs_args, strdup("-dMirrorPrint"));
    if (h->NegativePrint)
      cupsArrayAdd(gs_args, strdup("-dNegativePrint"));
    if (h->NumCopies != 1)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dNumCopies=%d",
	       (int)(h->NumCopies));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->Orientation)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dOrientation=%d",
	       (int)(h->Orientation));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->OutputFaceUp)
      cupsArrayAdd(gs_args, strdup("-dOutputFaceUp"));
  }
  if (h->PageSize[0] > 0 && h->PageSize[1] > 0)
  {
    snprintf(tmpstr, sizeof(tmpstr), "-dDEVICEWIDTHPOINTS=%d", h->PageSize[0]);
    cupsArrayAdd(gs_args, strdup(tmpstr));
    snprintf(tmpstr, sizeof(tmpstr), "-dDEVICEHEIGHTPOINTS=%d", h->PageSize[1]);
    cupsArrayAdd(gs_args, strdup(tmpstr));
  }
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
  {
    if (h->Separations)
      cupsArrayAdd(gs_args, strdup("-dSeparations"));
    if (h->TraySwitch)
      cupsArrayAdd(gs_args, strdup("-dTraySwitch"));
  }
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PXL)
  {
    // PDF output is only for turning PostScript input data into PDF
    // not for sending PDF to a PDF printer (this is done by pdftopdf)
    // therefore we do not apply duplex/tumble here.
    if (h->Tumble)
      cupsArrayAdd(gs_args, strdup("-dTumble"));
  }
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
  {
    if (h->cupsMediaType)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dcupsMediaType=%d",
	       (int)(h->cupsMediaType));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    snprintf(tmpstr, sizeof(tmpstr), "-dcupsBitsPerColor=%d",
	     h->cupsBitsPerColor);
    cupsArrayAdd(gs_args, strdup(tmpstr));
    snprintf(tmpstr, sizeof(tmpstr), "-dcupsColorOrder=%d", h->cupsColorOrder);
    cupsArrayAdd(gs_args, strdup(tmpstr));
    snprintf(tmpstr, sizeof(tmpstr), "-dcupsColorSpace=%d", h->cupsColorSpace);
    cupsArrayAdd(gs_args, strdup(tmpstr));
  }
  
  if (outformat == CF_FILTER_OUT_FORMAT_PXL)
  {
    if (h->cupsColorSpace == CUPS_CSPACE_W ||
	h->cupsColorSpace == CUPS_CSPACE_K ||
	h->cupsColorSpace == CUPS_CSPACE_WHITE ||
	h->cupsColorSpace == CUPS_CSPACE_GOLD ||
	h->cupsColorSpace == CUPS_CSPACE_SILVER ||
	h->cupsColorSpace == CUPS_CSPACE_SW ||
	h->cupsColorSpace == CUPS_CSPACE_ICC1 ||
	h->cupsColorSpace == CUPS_CSPACE_DEVICE1)
      // Monochrome color spaces -> use "pxlmono" device
      pxlcolor = 0;
    if (pxlcolor == 1)
      cupsArrayAdd(gs_args, strdup("-sDEVICE=pxlcolor"));
    else
      cupsArrayAdd(gs_args, strdup("-sDEVICE=pxlmono"));
  }
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
  {
    if (h->cupsCompression)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dcupsCompression=%d",
	       (int)(h->cupsCompression));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->cupsRowCount)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dcupsRowCount=%d",
	       (int)(h->cupsRowCount));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->cupsRowFeed)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dcupsRowFeed=%d",
	       (int)(h->cupsRowFeed));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->cupsRowStep)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dcupsRowStep=%d",
	       (int)(h->cupsRowStep));
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
  }
#ifdef CUPS_RASTER_SYNCv1
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
  {
    if (h->cupsBorderlessScalingFactor != 1.0f)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-dcupsBorderlessScalingFactor=%.4f",
	       h->cupsBorderlessScalingFactor);
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    for (i = 0; i <= 15; i ++)
      if (h->cupsInteger[i])
      {
	snprintf(tmpstr, sizeof(tmpstr), "-dcupsInteger%d=%d",
		 i, (int)(h->cupsInteger[i]));
	cupsArrayAdd(gs_args, strdup(tmpstr));
      }
    for (i = 0; i <= 15; i ++)
      if (h->cupsReal[i])
      {
	snprintf(tmpstr, sizeof(tmpstr), "-dcupsReal%d=%.4f",
		 i, h->cupsReal[i]);
	cupsArrayAdd(gs_args, strdup(tmpstr));
      }
    for (i = 0; i <= 15; i ++)
      if (h->cupsString[i][0] != '\0')
      {
	snprintf(tmpstr, sizeof(tmpstr), "-scupsString%d=%s",
		 i, h->cupsString[i]);
	cupsArrayAdd(gs_args, strdup(tmpstr));
      }
    if (h->cupsMarkerType[0] != '\0')
    {
      snprintf(tmpstr, sizeof(tmpstr), "-scupsMarkerType=%s",
	       h->cupsMarkerType);
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->cupsRenderingIntent[0] != '\0')
    {
      snprintf(tmpstr, sizeof(tmpstr), "-scupsRenderingIntent=%s",
	       h->cupsRenderingIntent);
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
    if (h->cupsPageSizeName[0] != '\0')
    {
      snprintf(tmpstr, sizeof(tmpstr), "-scupsPageSizeName=%s",
	       h->cupsPageSizeName);
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }
  }
#endif // CUPS_RASTER_SYNCv1
}

static int
gs_spawn (const char *filename,
          cups_array_t *gs_args,
          char **envp,
          FILE *fp,
	  int outputfd,
	  cf_logfunc_t log,
	  void *ld,
	  cf_filter_iscanceledfunc_t iscanceled,
	  void *icd)
{
  char *argument;
  char buf[BUFSIZ];
  char gspath[1024];
  char **gsargv;
  const char* apos;
  int infds[2] = {-1, -1};
  int errfds[2] = {-1, -1};
  int i;
  int n;
  int numargs;
  int pid, gspid = -1, errpid = -1;
  cups_file_t *logfp;
  cf_loglevel_t log_level;
  char *msg;
  int status = 1;
  int wstatus;

  // Put Ghostscript command line argument into an array for the "exec()"
  // call
  numargs = cupsArrayGetCount(gs_args);
  gsargv = calloc(numargs + 1, sizeof(char *));
  if (!gsargv)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: Unable to allocate argument array");
    return (1);
  }
  for (argument = (char *)cupsArrayGetFirst(gs_args), i = 0; argument;
       argument = (char *)cupsArrayGetNext(gs_args), i++)
    gsargv[i] = argument;
  gsargv[i] = NULL;

  if (log)
  {
    // Debug output: Full Ghostscript command line and environment variables
    snprintf(buf, sizeof(buf),
	     "cfFilterGhostscript: Ghostscript command line:");
    for (i = 0; gsargv[i]; i ++)
    {
      if ((strchr(gsargv[i],' ')) || (strchr(gsargv[i], '\t')))
	apos = "'";
      else
	apos = "";
      snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf),
	       " %s%s%s", apos, gsargv[i], apos);
    }
    log(ld, CF_LOGLEVEL_DEBUG, "%s", buf);

    for (i = 0; envp[i]; i ++)
      log(ld, CF_LOGLEVEL_DEBUG,
	  "cfFilterGhostscript: envp[%d]=\"%s\"", i, envp[i]);
  }

  // Create a pipe for feeding the job into Ghostscript
  if (pipe(infds))
  {
    infds[0] = -1;
    infds[1] = -1;
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: Unable to establish stdin pipe for Ghostscript call");
    goto out;
  }

  // Create a pipe for stderr output of Ghostscript
  if (pipe(errfds))
  {
    errfds[0] = -1;
    errfds[1] = -1;
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: Unable to establish stderr pipe for Ghostscript call");
    goto out;
  }

  // Set the "close on exec" flag on each end of the pipes...
  if (fcntl(infds[0], F_SETFD, fcntl(infds[0], F_GETFD) | FD_CLOEXEC))
  {
    close(infds[0]);
    close(infds[1]);
    infds[0] = -1;
    infds[1] = -1;
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: Unable to set \"close on exec\" flag on read end of the stdin pipe for Ghostscript call");
    goto out;
  }
  if (fcntl(infds[1], F_SETFD, fcntl(infds[1], F_GETFD) | FD_CLOEXEC))
  {
    close(infds[0]);
    close(infds[1]);
    infds[0] = -1;
    infds[1] = -1;
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: Unable to set \"close on exec\" flag on write end of the stdin pipe for Ghostscript call");
    goto out;
  }
  if (fcntl(errfds[0], F_SETFD, fcntl(errfds[0], F_GETFD) | FD_CLOEXEC))
  {
    close(errfds[0]);
    close(errfds[1]);
    errfds[0] = -1;
    errfds[1] = -1;
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: Unable to set \"close on exec\" flag on read end of the stderr pipe for Ghostscript call");
    goto out;
  }
  if (fcntl(errfds[1], F_SETFD, fcntl(errfds[1], F_GETFD) | FD_CLOEXEC))
  {
    close(errfds[0]);
    close(errfds[1]);
    errfds[0] = -1;
    errfds[1] = -1;
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: Unable to set \"close on exec\" flag on write end of the stderr pipe for Ghostscript call");
    goto out;
  }

  if ((gspid = fork()) == 0)
  {
    // Couple infds pipe with stdin of Ghostscript process
    if (infds[0] >= 0)
    {
      if (infds[0] != 0)
      {
	if (dup2(infds[0], 0) < 0)
	{
	  if (log) log(ld, CF_LOGLEVEL_ERROR,
		       "cfFilterGhostscript: Unable to couple pipe with stdin of Ghostscript process");
	  exit(1);
	}
	close(infds[0]);
      }
      close(infds[1]);
    }
    else
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterGhostscript: invalid pipe file descriptor to couple with stdin of Ghostscript process");
      exit(1);
    }

    // Couple errfds pipe with stdin of Ghostscript process
    if (errfds[1] >= 2)
    {
      if (errfds[1] != 2)
      {
	if (dup2(errfds[1], 2) < 0)
	{
	  if (log) log(ld, CF_LOGLEVEL_ERROR,
		       "cfFilterGhostscript: Unable to couple pipe with stderr of Ghostscript process");
	  exit(1);
	}
	close(errfds[1]);
      }
      close(errfds[0]);
    }
    else
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterGhostscript: invalid pipe file descriptor to couple with stderr of Ghostscript process");
      exit(1);
    }

    // Couple stdout of Ghostscript process
    if (outputfd >= 1)
    {
      if (outputfd != 1)
      {
	if (dup2(outputfd, 1) < 0)
	{
	  if (log) log(ld, CF_LOGLEVEL_ERROR,
		       "cfFilterGhostscript: Unable to couple stdout of Ghostscript process");
	  exit(1);
	}
	close(outputfd);
      }
    }
    else
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterGhostscript: Invalid file descriptor to couple with stdout of Ghostscript process");
      exit(1);
    }

    // Execute Ghostscript command line ...
    // execvpe() is a GNU extension, search $PATH ourselves like CUPS does
    if (!strchr(filename, '/') &&
	cupsFileFind(filename, getenv("PATH"), 1, gspath, sizeof(gspath)))
      filename = gspath;
    execve(filename, gsargv, envp);
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: Unable to launch Ghostscript: %s: %s",
		 filename, strerror(errno));
    exit(1);
  }
  else if (gspid < 0)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: Unable to fork process for Ghostscript: %s",
		 strerror(errno));
    goto out;
  }
  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterGhostscript: Started Ghostscript (PID %d)", gspid);

  close(infds[0]);
  infds[0] = -1;
  close(errfds[1]);
  errfds[1] = -1;

  if ((errpid = fork()) == 0)
  {
    close(infds[1]);
    if ((logfp = cupsFileOpenFd(errfds[0], "r")) == NULL)
      _exit(1);
    while (cupsFileGets(logfp, buf, sizeof(buf)))
      if (log)
      {
	if (strncmp(buf, "DEBUG: ", 7) == 0)
	{
	  log_level = CF_LOGLEVEL_DEBUG;
	  msg = buf + 7;
	}
	else if (strncmp(buf, "DEBUG2: ", 8) == 0)
	{
	  log_level = CF_LOGLEVEL_DEBUG;
	  msg = buf + 8;
	}
	else if (strncmp(buf, "INFO: ", 6) == 0)
	{
	  log_level = CF_LOGLEVEL_INFO;
	  msg = buf + 6;
	}
	else if (strncmp(buf, "WARNING: ", 9) == 0)
	{
	  log_level = CF_LOGLEVEL_WARN;
	  msg = buf + 9;
	}
	else if (strncmp(buf, "ERROR: ", 7) == 0)
	{
	  log_level = CF_LOGLEVEL_ERROR;
	  msg = buf + 7;
	}
	else
	{
	  log_level = CF_LOGLEVEL_DEBUG;
	  msg = buf;
	}
	log(ld, log_level, "cfFilterGhostscript: %s", msg);
      }

    cupsFileClose(logfp);

    // No need to close the fd errfds[0], as cupsFileClose(fp) does this
    // already
    // Ignore errors of the logging process
    exit(0);
  }
  else if (errpid < 0)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: Unable to fork process for logging: %s",
		 strerror(errno));
    kill(gspid, SIGKILL);
    while (waitpid(gspid, NULL, 0) < 0 && errno == EINTR);
    gspid = -1;
    goto out;
  }
  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterGhostscript: Started logging (PID %d)", errpid);

  close(errfds[0]);
  errfds[0] = -1;

  // Feed job data into Ghostscript
  while ((!iscanceled || !iscanceled(icd)) &&
	 (n = fread(buf, 1, BUFSIZ, fp)) > 0)
  {
    int count;
  retry_write:
    count = write(infds[1], buf, n);
    if (count != n)
    {
      if (count == -1)
      {
        if (errno == EINTR)
          goto retry_write;
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterGhostscript: write failed: %s", strerror(errno));
      }
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterGhostscript: Can't feed job data into Ghostscript");
      goto out;
    }
  }
  close (infds[1]);
  infds[1] = -1;
  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterGhostscript: Input data feed completed");

  //
  // Initialize to exit status 'Success' first - any error exit status
  // from children process will rewrite it, and wait for children...
  //

  status = 0;

  while (gspid > 0 || errpid > 0)
  {
    int flags = (gspid > 0 && errpid > 0) ? WNOHANG : 0;

    pid = 0;
    if (gspid > 0)
    {
      pid = waitpid(gspid, &wstatus, flags);
      if (pid < 0 && errno != EINTR)
      {
	status = 1;
	gspid = -1;
	continue;
      }
    }
    if (pid == 0 && errpid > 0)
    {
      pid = waitpid(errpid, &wstatus, flags);
      if (pid < 0 && errno != EINTR)
      {
	status = 1;
	errpid = -1;
	continue;
      }
    }

    if (pid <= 0)
    {
      if ((pid == 0 || errno == EINTR) && iscanceled && iscanceled(icd))
      {
	if (log) log(ld, CF_LOGLEVEL_DEBUG,
		     "cfFilterGhostscript: Job canceled, killing Ghostscript ...");
	if (gspid > 0)
	{
	  kill(gspid, SIGTERM);
	  while (waitpid(gspid, NULL, 0) < 0 && errno == EINTR);
	  gspid = -1;
	}
	if (errpid > 0)
	{
	  kill(errpid, SIGTERM);
	  while (waitpid(errpid, NULL, 0) < 0 && errno == EINTR);
	  errpid = -1;
	}
	status = 1;
	break;
      }
      else if (pid == 0)
      {
	usleep(10000);
	continue;
      }
      else
	continue;
    }

    // How did the filter terminate
    if (wstatus)
    {
      if (WIFEXITED(wstatus))
      {
	// Via exit() anywhere or return() in the main() function
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterGhostscript: %s (PID %d) stopped with status %d",
		     (pid == gspid ? "Ghostscript" : "Logging"), pid,
		     WEXITSTATUS(wstatus));
	status = WEXITSTATUS(wstatus);
      }
      else
      {
	// Via signal
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterGhostscript: %s (PID %d) crashed on signal %d",
		     (pid == gspid ? "Ghostscript" : "Logging"), pid,
		     WTERMSIG(wstatus));
	status = 256 * WTERMSIG(wstatus);
      }
    }
    else
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterGhostscript: %s (PID %d) exited with no errors.",
		   (pid == gspid ? "Ghostscript" : "Logging"), pid);
    }
    if (pid == gspid)
      gspid = -1;
    else if (pid == errpid)
      errpid = -1;
  }

 out:
  if (infds[0] >= 0)
  {
    close(infds[0]);
    infds[0] = -1;
  }
  if (infds[1] >= 0)
  {
    close(infds[1]);
    infds[1] = -1;
  }
  if (errfds[0] >= 0)
  {
    close(errfds[0]);
    errfds[0] = -1;
  }
  if (errfds[1] >= 0)
  {
    close(errfds[1]);
    errfds[1] = -1;
  }
  if (gspid > 0)
  {
    kill(gspid, SIGTERM);
    while (waitpid(gspid, NULL, 0) < 0 && errno == EINTR)
      ;
  }
  if (errpid > 0)
  {
    kill(errpid, SIGTERM);
    while (waitpid(errpid, NULL, 0) < 0 && errno == EINTR)
      ;
  }
  free(gsargv);

  return (status);
}

//
// 'gs_count_ps_pages()' - Count PostScript pages via Ghostscript bbox device.
//                         Returns >= 0 on success, -1 if Ghostscript exited
//                         with an error, -2 if popen() failed.
//

static int
gs_count_ps_pages(const char *filename)
{
  char gscommand[65536];
  char line[1024];

  // Ghostscript runs too long on files converted from djvu files.
  // Using -dDEVICEWIDTHPOINTS=1 -dDEVICEHEIGHTPOINTS=1 solves the problem,
  // but some PostScript files fail on a 1x1 page size, so retry once with
  // normal page dimensions if Ghostscript exits with an error.
  // The bbox device renders at 4000 dpi by default, which takes minutes
  // for large images on slow machines. We only count the pages here, so
  // render at 300 dpi (OpenPrinting/cups-filters#848).
  for (int i = 0; i < 2; i ++)
  {
    int pagecount = 0;

    snprintf(gscommand, sizeof(gscommand),
	     "%s -q -dNOPAUSE -dBATCH -sDEVICE=bbox -r300 %s%s 2>&1",
	     CUPS_GHOSTSCRIPT,
	     i == 0 ? "-dDEVICEWIDTHPOINTS=1 -dDEVICEHEIGHTPOINTS=1 " : "",
	     filename);

    FILE *pd = popen(gscommand, "r");
    if (!pd)
      return (-2);

    while (fgets(line, sizeof(line), pd))
    {
      if (strstr(line, "HiResBoundingBox") != NULL)
	pagecount ++;
    }

    if (pclose(pd) == 0)
      return (pagecount);
  }

  return (-1);
}

//
// 'raster_pdf_is_color()' - Determine whether raster-only / OCR PDF output
//                           should use 24-bit RGB (`pdfimage24`/`pdfocr24`)
//                           instead of 8-bit gray (`pdfimage8`/`pdfocr8`).
//

static int
raster_pdf_is_color(ipp_t                *printer_attrs,
		    ipp_t                *job_attrs,
		    int                  num_options,
		    cups_option_t        *options,
		    const gs_page_header *h,
		    int                  default_color)
{
  ipp_attribute_t *ipp_attr;
  const char *val = NULL;

  if (printer_attrs &&
      (ipp_attr = ippFindAttribute(printer_attrs,
				   "color-supported", IPP_TAG_ZERO)) != NULL)
  {
    if (!ippGetBoolean(ipp_attr, 0))
      return (0);
    return (h->cupsNumColors > 1);
  }

  // Preserve the grayscale default for non-OCR, non-print-as-image callers
  // (e.g. pappl-retrofit PR_STREAM_PDF) when printer_attrs lacks color info.
  if (!default_color)
    return (0);

  // Without printer color capabilities, keep color unless the job explicitly
  // requested a monochrome / grayscale / bi-level color mode.
  if ((val = cupsGetOption("pwg-raster-document-type", num_options,
			   options)) == NULL &&
      (val = cupsGetOption("PwgRasterDocumentType", num_options,
			   options)) == NULL &&
      (val = cupsGetOption("color-space", num_options, options)) == NULL &&
      (val = cupsGetOption("ColorSpace", num_options, options)) == NULL &&
      (val = cupsGetOption("color-model", num_options, options)) == NULL &&
      (val = cupsGetOption("ColorModel", num_options, options)) == NULL &&
      (val = cupsGetOption("print-color-mode", num_options, options)) == NULL &&
      (val = cupsGetOption("output-mode", num_options, options)) == NULL &&
      (val = cupsGetOption("OutputMode", num_options, options)) == NULL &&
      job_attrs)
  {
    if ((val = cfIPPAttrEnumValForPrinter(NULL, job_attrs,
					  "print-color-mode")) == NULL)
      val = cfIPPAttrEnumValForPrinter(NULL, job_attrs, "output-mode");
  }

  if (val &&
      (!strcasecmp(val, "monochrome") ||
       !strcasecmp(val, "auto-monochrome") ||
       !strcasecmp(val, "process-monochrome") ||
       !strcasecmp(val, "bi-level") ||
       !strcasecmp(val, "process-bi-level") ||
       !strncasecmp(val, "gray", 4) ||
       !strncasecmp(val, "sgray", 5) ||
       !strncasecmp(val, "black", 5) ||
       !strncasecmp(val, "mono", 4) ||
       !strcasecmp(val, "FastGray") ||
       !strcasecmp(val, "ProcessFastGray")))
    return (0);

  return (1);
}

//
// 'ghostscript_filter()' - Worker of cfFilterGhostscript(): Use
//                          Ghostscript for print/scan data conversions
//

static int                                  // O - Error status
ghostscript_filter(int inputfd,            // I - File descriptor input stream
		   int outputfd,           // I - File descriptor output stream
		   int inputseekable,      // I - Is input stream seekable?
		   cf_filter_data_t *data, // I - Job and printer data
		   cf_filter_out_format_t outformat, // I - Output format
		   int scan_mode,          // I - Input is a scan: Keep pages
                                           //     as they are, no printer
                                           //     margins
		   int ocr_by_type)        // I - OCR selected via content
                                           //     type: PostScript input is
                                           //     only converted to PDF
{
  cf_filter_out_format_t hdr_outformat;   // Output format as seen by the
                                          // Raster header helpers
  char buf[BUFSIZ];
  char *filename = NULL;
  char *icc_profile = NULL;
  char *tmp;
  char tmpstr[1024],
       tempfile[1024];
  const char *t = NULL;
  char *envp[8];
  int num_env = 0;
  cups_array_t *gs_args = NULL;
  cups_option_t *options = NULL;
  FILE *fp = NULL;
  gs_doc_t doc_type;
  gs_page_header h;
  cups_cspace_t cspace = -1;
  int bytes;
  int fd;
  int cm_disabled = 0;
  int i;
  int num_options;
  int pages = 0;                          // Number of input pages, 0 if unknown
  int manual_copies;                      // Copies made by Ghostscript?
  int status = 1;
  ipp_t *printer_attrs = data->printer_attrs;
  ipp_t *job_attrs = data->job_attrs;
  struct sigaction sa;
  cf_cm_calibration_t cm_calibrate;
  int pxlcolor = 0; // 1 if printer is color printer otherwise 0.
  int raster_pdf_gray = 0; // 1 if we use an 8-bit gray raster PDF device
  cups_halftone_type_t halftonetype = HALFTONE_DEFAULT;
  int ht_frequency = 133, ht_angle = 45, ht_dotshape = 0, ht_gamma = 0;
  ipp_attribute_t *ipp_attr;
  cf_logfunc_t log = data->logfunc;
  void          *ld = data->logdata;
  cf_filter_iscanceledfunc_t iscanceled = data->iscanceledfunc;
  void          *icd = data->iscanceleddata;
  ocr_settings_t ocr;                     // Resolved OCR settings
  int ocr_active = 0;                     // Producing searchable PDF?
  int retry_fd = -1;                      // Copy of input fd for fallback
  int gs_outfd = outputfd;                // Where Ghostscript writes to
  int outputfd_closed = 0;                // Did the fallback close outputfd?
  char ocr_tempfile[1024];                // Temp file for OCR output
  int ocr_tempfd = -1;


  ocr_tempfile[0] = '\0';
  memset(&ocr, 0, sizeof(ocr));

  //
  // Note: With the CF_FILTER_OUT_FORMAT_APPLE_RASTER selection and a
  // Ghostscript version without "appleraster" output device (9.55.x
  // and older) the output is actually CUPS Raster but information
  // about available color spaces and depths is taken from the
  // urf-supported printer IPP attribute. This mode is for further
  // processing with rastertopwg. With Ghostscript supporting Apple
  // Raster output (9.56.0 and newer), we actually produce Apple
  // Raster and no further filter is required.
  //

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterGhostscript: Output format: %s",
	       (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ? "CUPS Raster" :
		(outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ? "PWG Raster" :
		 (outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER ?
		  "Apple Raster" :
		  (outformat == CF_FILTER_OUT_FORMAT_PDF ? "PDF" :
		   (outformat == CF_FILTER_OUT_FORMAT_PDF_IMAGE ?
		    "raster-only PDF" :
		    (outformat == CF_FILTER_OUT_FORMAT_PCLM ? "PCLm" :
		     (outformat == CF_FILTER_OUT_FORMAT_PDF_OCR ?
		      "searchable PDF (OCR)" :
		      "PCL XL"))))))));

  // Searchable PDF: Check whether OCR is possible, otherwise fall back
  // to raster-only PDF or fail
  if (outformat == CF_FILTER_OUT_FORMAT_PDF_OCR)
  {
    ocr_resolve_settings(data, &ocr);
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: OCR: language=%s engine=%d "
		 "fallback=%d resolution=%d",
		 ocr.language, ocr.engine, ocr.fallback, ocr.resolution);
    if (ocr_check_available(&ocr, log, ld))
      ocr_active = 1;
    else if (ocr.fallback)
    {
      if (log) log(ld, CF_LOGLEVEL_WARN,
		   "cfFilterGhostscript: OCR not available, falling back to "
		   "raster-only PDF without text layer");
      outformat = CF_FILTER_OUT_FORMAT_PDF_IMAGE;
    }
    else
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterGhostscript: OCR not available and fallback to "
		   "raster-only PDF disabled, failing job");
      if (inputfd >= 0)
        close(inputfd);
      if (outputfd >= 0 && outputfd != inputfd)
        close(outputfd);
      return (1);
    }
  }

  if (inputfd >= 0 && inputfd == outputfd)
  {
    int dupfd = dup(outputfd);
    if (dupfd < 0)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterGhostscript: Unable to duplicate output descriptor: %s",
		   strerror(errno));
      close(inputfd);
      return (1);
    }
    outputfd = dupfd;
    gs_outfd = dupfd;
  }

  // The Raster header helpers treat searchable PDF like raster-only PDF
  hdr_outformat = (outformat == CF_FILTER_OUT_FORMAT_PDF_OCR ?
		   CF_FILTER_OUT_FORMAT_PDF_IMAGE : outformat);
  
  memset(&sa, 0, sizeof(sa));
  // Ignore SIGPIPE and have write return an error instead
  sa.sa_handler = SIG_IGN;
  sigaction(SIGPIPE, &sa, NULL);

  //
  // CUPS option list
  //

  num_options = data->num_options;
  options = data->options;

  //
  // Environment variables for Ghostscript call ...
  // 

  if ((t = getenv("LD_LIBRARY_PATH")) != NULL)
  {
    snprintf(tmpstr, sizeof(tmpstr), "LD_LIBRARY_PATH=%s", t);
    envp[num_env] = strdup(tmpstr);
    num_env ++;
  }

  if ((t = getenv("RIP_MAX_CACHE")) != NULL)
  {
    snprintf(tmpstr, sizeof(tmpstr), "RIP_MAX_CACHE=%s", t);
    envp[num_env] = strdup(tmpstr);
    num_env ++;
  }

  if (ocr_active)
  {
    // Tell Ghostscript's Tesseract where the language data is
    char *tessenv = NULL;
    if (asprintf(&tessenv, "TESSDATA_PREFIX=%s", ocr.tessdata_dir) > 0 &&
	tessenv)
    {
      envp[num_env] = tessenv;
      num_env ++;
    }
  }

  envp[num_env] = NULL;

  // With fallback enabled we may have to run Ghostscript a second time
  // without OCR, so the input must be re-readable and the OCR output
  // goes into a temporary file first
  if (ocr_active && ocr.fallback)
  {
    if (!inputseekable)
    {
      if ((fd = cupsCreateTempFd(NULL, NULL, tempfile, sizeof(tempfile))) < 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterGhostscript: Unable to copy input file: %s",
		     strerror(errno));
	goto out;
      }
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterGhostscript: OCR: Copying input to temp file "
		   "\"%s\" to be able to re-run without OCR", tempfile);
      unlink(tempfile);
      if (copy_fd_to_fd(inputfd, fd) < 0 || lseek(fd, 0, SEEK_SET) < 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterGhostscript: Unable to copy input file: %s",
		     strerror(errno));
	close(fd);
	goto out;
      }
      close(inputfd);
      inputfd = fd;
      inputseekable = 1;
    }
    if ((retry_fd = dup(inputfd)) < 0)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterGhostscript: Unable to duplicate input file "
		   "descriptor: %s", strerror(errno));
      goto out;
    }
    if ((ocr_tempfd = cupsCreateTempFd(NULL, NULL, ocr_tempfile,
				       sizeof(ocr_tempfile))) < 0)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterGhostscript: Unable to create temporary output "
		   "file: %s", strerror(errno));
      ocr_tempfile[0] = '\0';
      goto out;
    }
    gs_outfd = ocr_tempfd;
  }

  //
  // Open the input data stream specified by the inputfd ...
  //

  if ((fp = fdopen(inputfd, "r")) == NULL)
  {
    if (!iscanceled || !iscanceled(icd))
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterGhostscript: Unable to open input data stream.");
    }

    goto out;
  }
  inputfd = -1;

  //
  // Streaming mode without pre-checking input format or zero-page jobs
  //

  if ((t = cupsGetOption("filter-streaming-mode", num_options, options)) ==
       NULL ||
      (!strcasecmp(t, "false") || !strcasecmp(t, "off") ||
       !strcasecmp(t, "no")))
  {

    //
    // Find out file type ...
    //

    if (inputseekable)
      doc_type = parse_doc_type(fp);

    //
    // Copy input into temporary file if needed ...
    // (If the input is not seekable or if it is PostScript, to be able
    //  to count the pages)
    //

    if (!inputseekable || doc_type == GS_DOC_TYPE_PS)
    {
      if ((fd = cupsCreateTempFd(NULL, NULL, tempfile, sizeof(tempfile))) < 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterGhostscript: Unable to copy PDF file: %s",
		     strerror(errno));
	goto out;
      }

      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterGhostscript: Copying input to temp file \"%s\"",
		   tempfile);

      while ((bytes = fread(buf, 1, sizeof(buf), fp)) > 0)
      {
	char *ptr = buf;

	while (bytes > 0)
	{
	  ssize_t written = write(fd, ptr, bytes);

	  if (written < 0)
	  {
	    if (errno == EINTR)
	      continue;
	    if (log) log(ld, CF_LOGLEVEL_ERROR,
			 "cfFilterGhostscript: Unable to copy PDF file: %s",
			 strerror(errno));
	    close(fd);
	    unlink(tempfile);
	    goto out;
	  }

	  ptr += written;
	  bytes -= (int)written;
	}
      }

      fclose(fp);
      fp = NULL;
      close(fd);

      filename = tempfile;

      //
      // Open the temporary file to read it instead of the original input ...
      //

      if ((fp = fopen(filename, "r")) == NULL)
      {
	if (!iscanceled || !iscanceled(icd))
        {
	  if (log) log(ld, CF_LOGLEVEL_DEBUG,
		       "cfFilterGhostscript: Unable to open temporary file.");
	}

	goto out;
      }
    }
    else
      filename = NULL;

    if (!inputseekable)
      doc_type = parse_doc_type(fp);

    if (doc_type == GS_DOC_TYPE_EMPTY)
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterGhostscript: Input is empty, outputting empty file.");
      status = 0;
      if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
	  outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
	  outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
	bytes = write(outputfd, "RaS2", 4);
      goto out;
    }
    if (doc_type == GS_DOC_TYPE_UNKNOWN)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterGhostscript: Can't detect file type");
      goto out;
    }

    // OCR selected via the content type and PostScript input: This is
    // the first step of a PostScript -> pdftopdf -> OCR chain, so only
    // convert to PDF, the OCR is done by the later run on the PDF
    if (ocr_active && ocr_by_type && doc_type == GS_DOC_TYPE_PS)
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterGhostscript: PostScript input, converting to PDF "
		   "without OCR");
      outformat = CF_FILTER_OUT_FORMAT_PDF;
      hdr_outformat = CF_FILTER_OUT_FORMAT_PDF;
      ocr_active = 0;
      scan_mode = 0;
      if (ocr_tempfd >= 0)
      {
	close(ocr_tempfd);
	ocr_tempfd = -1;
	unlink(ocr_tempfile);
	ocr_tempfile[0] = '\0';
      }
      if (retry_fd >= 0)
      {
	close(retry_fd);
	retry_fd = -1;
      }
      gs_outfd = outputfd;
    }

    if (doc_type == GS_DOC_TYPE_PDF)
    {
      pages = cfPDFPagesFP(fp);

      if (pages == 0)
      {
	if (log) log(ld, CF_LOGLEVEL_DEBUG,
		     "cfFilterGhostscript: No pages left, outputting empty file.");
	status = 0;
	if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
	    outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
	    outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
	  bytes = write(outputfd, "RaS2", 4);
	goto out;
      }
      if (pages < 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterGhostscript: Unexpected page count");
	goto out;
      }
    }
    else
    {
      pages = gs_count_ps_pages(filename);

      if (pages == -2)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterGhostscript: Failed to execute ghostscript to determine "
		     "number of input pages!");
	goto out;
      }

      if (pages == 0)
      {
	if (log) log(ld, CF_LOGLEVEL_DEBUG,
		     "cfFilterGhostscript: No pages left, outputting empty file.");
	status = 0;
	if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
	    outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
	    outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
	  bytes = write(outputfd, "RaS2", 4);
	goto out;
      }
      if (pages < 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterGhostscript: Unexpected page count");
	goto out;
      }
    }

    if (filename)
    {
      // Remove name of temp file
      unlink(filename);
      filename = NULL;
    }

    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: Input format: %s",
		 (doc_type == GS_DOC_TYPE_PDF ? "PDF" :
		  (doc_type == GS_DOC_TYPE_PS ? "PostScript" :
		   (doc_type == GS_DOC_TYPE_EMPTY ? "Empty file" :
		    "Unknown"))));
  }
  else
  {
    doc_type = GS_DOC_TYPE_UNKNOWN;
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: Input format: Not determined");
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: Streaming mode, no checks for input format, zero-page input, instructions from previous filter");
  }

  // Ghostscript parameters
  gs_args = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
  if (!gs_args)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterGhostscript: Unable to allocate memory for Ghostscript arguments array");
    goto out;
  }

  // Part of Ghostscript command line which is not dependent on the job and/or
  // the driver
  snprintf(tmpstr, sizeof(tmpstr), "%s", CUPS_GHOSTSCRIPT);
  cupsArrayAdd(gs_args, strdup(tmpstr));
  cupsArrayAdd(gs_args, strdup("-dQUIET"));
  //cupsArrayAdd(gs_args, strdup("-dDEBUG"));
  cupsArrayAdd(gs_args, strdup("-dSAFER"));
  cupsArrayAdd(gs_args, strdup("-dNOPAUSE"));
  cupsArrayAdd(gs_args, strdup("-dBATCH"));
  //
  // No -dNOINTERPOLATE: it overrides /Interpolate true in the document, so
  // upscaled images get nearest-neighbor artifacts. Without it Ghostscript
  // only interpolates images which ask for it (OpenPrinting/libcupsfilters#111)
  //
  //
  // PostScript from the Adobe Reader sets up its pages by itself, with
  // -dNOMEDIAATTRS the content of the first page gets shrunk to a small
  // fraction of its size (OpenPrinting/cups-filters#621)
  //
  if (!data->content_type ||
      strcasecmp(data->content_type,
		 "application/vnd.adobe-reader-postscript"))
    cupsArrayAdd(gs_args, strdup("-dNOMEDIAATTRS"));
  if (cm_disabled)
    cupsArrayAdd(gs_args, strdup("-dUseFastColor"));
  else
    cupsArrayAdd(gs_args, strdup("-dUsePDFX3Profile"));
  cupsArrayAdd(gs_args, strdup("-sstdout=%stderr"));
  cupsArrayAdd(gs_args, strdup("-sOutputFile=%stdout"));

  // Ghostscript output device
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER)
    cupsArrayAdd(gs_args, strdup("-sDEVICE=cups"));
  else if (outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
    cupsArrayAdd(gs_args, strdup("-sDEVICE=appleraster"));
  else if (outformat == CF_FILTER_OUT_FORMAT_PDF)
    cupsArrayAdd(gs_args, strdup("-sDEVICE=pdfwrite"));
  // In case of PCL XL, raster-obly PDF, or PCLm output we determine
  // the exact output device later

  // Special Ghostscript options for PDF output
  if (outformat == CF_FILTER_OUT_FORMAT_PDF)
  {
    //
    // If we output PDF we are running as a PostScript-to-PDF filter
    // for incoming PostScript jobs. If the client embeds a command
    // for multiple copies in the PostScript job instead of using the
    // CUPS argument for the number of copies, we need to run
    // Ghostscript with the "-dDoNumCopies" option so that it respects
    // the embedded command for the number of copies.
    //
    // We always supply this option if the number of copies CUPS got
    // told about is 1, as this is the case if a client sets the
    // number of copies as embedded PostScript command, and it is also
    // not doing the wrong thing if the command is missing when the
    // client only wants a single copy, independent how the client
    // actually triggers multiple copies. If the CUPS arguments tells
    // us that the clients wants more than one copy we do not supply
    // "-dDoNumCopies" as the client does the right, modern CUPS way,
    // and if the client got a "dirty" PostScript file with an
    // embedded multi-copy setting, he does not get unwished copies.
    // also a buggy client supplying the number of copies both via
    // PostScript and CUPS will not cause an unwished number of copies
    // this way.
    //
    // See https://github.com/OpenPrinting/cups-filters/issues/255
    //
    // This was already correctly implemented in the former pdftops
    // shell-script-based filter but overlooked when the filter's
    // functionality got folded into this gstoraster.c filter. It was
    // not seen for long time as clients sending PostScript jobs with
    // embedded number of copies are rare.
    //

    if (data->copies <= 1)
      cupsArrayAdd(gs_args, strdup("-dDoNumCopies"));

    cupsArrayAdd(gs_args, strdup("-dShowAcroForm"));
    cupsArrayAdd(gs_args, strdup("-dCompatibilityLevel=1.3"));
    cupsArrayAdd(gs_args, strdup("-dAutoRotatePages=/None"));
    cupsArrayAdd(gs_args, strdup("-dAutoFilterColorImages=false"));
    cupsArrayAdd(gs_args, strdup("-dNOPLATFONTS"));
    cupsArrayAdd(gs_args, strdup("-dColorImageFilter=/FlateEncode"));
    cupsArrayAdd(gs_args, strdup("-dPDFSETTINGS=/default"));
    cupsArrayAdd(gs_args,
		 strdup("-dColorConversionStrategy=/LeaveColorUnchanged"));
  }

  //
  // Generate a pseudo Raster header to collect all data from the
  // printer and job attributes and also from the options which is
  // relevant for the Raster output. The header is not actually
  // inserted into the output Raster stream, but instead, converted to
  // command line options for Ghostscript by the header_to_gs_args()
  // function. Then Ghostscript generates the actual headers by
  // itself.
  //
  // Ghostscript especially uses the sizes of each input page as
  // output page sizes and not the page size requested on the call of
  // this filter function. This means, for avoiding to send pages of
  // unsupported size to the printer, to pass the input data through
  // cfFilterPDFToPDF() before applying the cfFilterGhostscript()
  // filter function.
  //

  cspace = -1;
  cfRasterPrepareHeader(&h, data, hdr_outformat, hdr_outformat, 0, &cspace);

  // Find print-rendering-intent
  h.cupsRenderingIntent[0] = '\0';
  cfGetPrintRenderIntent(data, h.cupsRenderingIntent,
			 sizeof(h.cupsRenderingIntent));
  if(log) log(ld, CF_LOGLEVEL_DEBUG,
	      "Print rendering intent = %s", h.cupsRenderingIntent);

  // Check status of color management in CUPS
  cm_calibrate = cfCmGetCupsColorCalibrateMode(data);

  if (cm_calibrate == CF_CM_CALIBRATION_ENABLED)
    cm_disabled = 1;
  else
    cm_disabled = cfCmIsPrinterCmDisabled(data);

  if (!cm_disabled)
    cfCmGetPrinterIccProfile(data, cfRasterColorSpaceString(h.cupsColorSpace),
			     h.MediaType, h.HWResolution[0], h.HWResolution[1],
			     &icc_profile);

  // Special Ghostscript options for raster-only PDF output

  // We use PCLm instead of general raster PDF here if the printer
  // supports it, as PCLm can get streamed by the printer

  // Note that these output formats require Ghostscript 9.55.0 or later

  if (outformat == CF_FILTER_OUT_FORMAT_PDF_IMAGE ||
      outformat == CF_FILTER_OUT_FORMAT_PCLM ||
      outformat == CF_FILTER_OUT_FORMAT_PDF_OCR)
  {
    int res_x, res_y,
        sup_res_x, sup_res_y,
        best_res_x = 0, best_res_y = 0,
        n;
    long long res_diff,
        best_res_diff = LLONG_MAX;
    const char *res_str = NULL;
    char c;
    int allow_pclm = (!data->final_content_type ||
		      (!strcasestr(data->final_content_type, "/pdf") &&
		       !strcasestr(data->final_content_type, "/vnd.cups-pdf") &&
		       !strcasestr(data->final_content_type, "/postscript") &&
		       !strcasestr(data->final_content_type,
				   "/vnd.cups-postscript")));

    ipp_attr = NULL;
    if (outformat != CF_FILTER_OUT_FORMAT_PDF_OCR && // Never PCLm for OCR
	(outformat == CF_FILTER_OUT_FORMAT_PCLM ||   // PCLm forced
	 // PCLm supported according to printer IPP attributes
	 (allow_pclm && printer_attrs &&
	  (ipp_attr =
	   ippFindAttribute(printer_attrs, "pclm-source-resolution-supported",
			    IPP_TAG_ZERO)) != NULL)))
    {
      outformat = CF_FILTER_OUT_FORMAT_PCLM;
      hdr_outformat = CF_FILTER_OUT_FORMAT_PCLM;

      // Resolution

      // Check whether the job's resolution is supported pn PCLm mode and
      // correct if needed
      res_x = h.HWResolution[0];
      res_y = h.HWResolution[1];
      if (printer_attrs &&
	  (ipp_attr =
	   ippFindAttribute(printer_attrs, "pclm-source-resolution-supported",
			    IPP_TAG_ZERO)) != NULL)
      {
	ippAttributeString(ipp_attr, tmpstr, sizeof(tmpstr));
	res_str = tmpstr;
      }
      if (res_str)
	while ((n = sscanf(res_str, "%d%c%d",
			   &sup_res_x, &c, &sup_res_y)) > 0)
	{
	  if (n < 3 || (c != 'x' && c != 'X'))
	    sup_res_y = sup_res_x;
	  if (sup_res_x > 0 && sup_res_y > 0)
	  {
	    if (res_x == sup_res_x && res_y == sup_res_y)
	    {
	      best_res_x = res_x;
	      best_res_y = res_y;
	      break;
	    }
	    else
	    {
	      res_diff = ((long long)res_x * res_y) /
			 ((long long)sup_res_x * sup_res_y);
	      if (res_diff < 1)
		res_diff = ((long long)sup_res_x * sup_res_y) /
			   ((long long)res_x * res_y);
	      if (res_diff <= best_res_diff)
	      {
		best_res_diff = res_diff;
		best_res_x = sup_res_x;
		best_res_y = sup_res_y;
	      }
	    }
	  }
	  res_str = strchr(res_str, ',');
	  if (res_str == NULL)
	    break;
	  res_str ++;
	}
      if (best_res_x > 0 && best_res_y > 0)
      {
	snprintf(tmpstr, sizeof(tmpstr), "-r%dx%d", best_res_x, best_res_y);
	cupsArrayAdd(gs_args, strdup(tmpstr));
      }
      else if (printer_attrs &&
	       (ipp_attr =
		ippFindAttribute(printer_attrs,
				 "pclm-source-resolution-default",
				 IPP_TAG_ZERO)) != NULL)
      {
	ippAttributeString(ipp_attr, tmpstr, sizeof(tmpstr));
	if ((n = sscanf(tmpstr, "%d%c%d",
			&best_res_x, &c, &best_res_y)) > 0)
	{
	  if (n < 3 || (c != 'x' && c != 'X'))
	    best_res_y = best_res_x;
	  if (best_res_x > 0 && best_res_y > 0)
	  {
	    snprintf(tmpstr, sizeof(tmpstr), "-r%dx%d",
		     best_res_x, best_res_y);
	    cupsArrayAdd(gs_args, strdup(tmpstr));
	  }
	}
      }
      if (best_res_x <= 0 || best_res_y <= 0)
      {
	snprintf(tmpstr, sizeof(tmpstr), "-r%dx%d", res_x, res_y);
	cupsArrayAdd(gs_args, strdup(tmpstr));
      }

      // Ghostscript output device

      if (h.cupsColorSpace == CUPS_CSPACE_SW)
	cupsArrayAdd(gs_args, strdup("-sDEVICE=pclm8"));
      else
	cupsArrayAdd(gs_args, strdup("-sDEVICE=pclm"));

      // Strip/Band Height

      n = 0;
      if (printer_attrs &&
	  (ipp_attr =
	   ippFindAttribute(printer_attrs,
			    "pclm-strip-height-preferred",
			    IPP_TAG_ZERO)) != NULL)
	n = ippGetInteger(ipp_attr, 0);
      if (n <= 0)
	n = 16;
      snprintf(tmpstr, sizeof(tmpstr), "-dStripHeight=%d", n);
      cupsArrayAdd(gs_args, strdup(tmpstr));

      // Back side orientation for Duplex not (yet) supported by Ghostscript

      // Compression method

      if (printer_attrs &&
	  (ipp_attr =
	   ippFindAttribute(printer_attrs,
			    "pclm-compression-method-preferred",
			    IPP_TAG_ZERO)) != NULL)
      {
	ippAttributeString(ipp_attr, tmpstr, sizeof(tmpstr));
	if (strcasestr(tmpstr, "flate"))
	  cupsArrayAdd(gs_args, strdup("-sCompression=Flate"));
	else if (strcasestr(tmpstr, "rle"))
	  cupsArrayAdd(gs_args, strdup("-sCompression=RLE"));
	else if (strcasestr(tmpstr, "jpeg"))
	  cupsArrayAdd(gs_args, strdup("-sCompression=JPEG"));
	else
	  cupsArrayAdd(gs_args, strdup("-sCompression=Flate"));
      }
      else
	cupsArrayAdd(gs_args, strdup("-sCompression=Flate"));
    }
    else
    {
      // No PCLm supported or requested, use general raster PDF

      // Ghostscript output device and color/gray

      int default_color = (outformat == CF_FILTER_OUT_FORMAT_PDF_OCR ||
			   (outformat == CF_FILTER_OUT_FORMAT_PDF_IMAGE &&
			    _cfFilterOptionsIsPrintAsImage(
				(size_t)num_options, options, job_attrs)));

      raster_pdf_gray = !raster_pdf_is_color(printer_attrs, job_attrs,
					     num_options, options, &h,
					     default_color);
      if (outformat == CF_FILTER_OUT_FORMAT_PDF_OCR)
	cupsArrayAdd(gs_args, strdup(raster_pdf_gray ? "-sDEVICE=pdfocr8" :
				     "-sDEVICE=pdfocr24"));
      else
	cupsArrayAdd(gs_args, strdup(raster_pdf_gray ? "-sDEVICE=pdfimage8" :
				     "-sDEVICE=pdfimage24"));

      // Compression method

      cupsArrayAdd(gs_args, strdup("-sCompression=Flate"));

      // OCR (Tesseract) options

      if (outformat == CF_FILTER_OUT_FORMAT_PDF_OCR)
      {
	snprintf(tmpstr, sizeof(tmpstr), "-sOCRLanguage=%s", ocr.language);
	cupsArrayAdd(gs_args, strdup(tmpstr));
	if (ocr.engine >= 0)
	{
	  snprintf(tmpstr, sizeof(tmpstr), "-dOCREngine=%d", ocr.engine);
	  cupsArrayAdd(gs_args, strdup(tmpstr));
	}
      }
    }

    // Common option: Downscaling factor

    cupsArrayAdd(gs_args, strdup("-dDownScaleFactor=1"));
  }

  if (outformat == CF_FILTER_OUT_FORMAT_PXL)
  {
    if (printer_attrs)
    {
      if ((ipp_attr =
	   ippFindAttribute(printer_attrs,
			    "color-supported", IPP_TAG_BOOLEAN)) != NULL &&
	  ippGetBoolean(ipp_attr, 0))
        // Color PCL XL printer, according to printer attributes
        pxlcolor = 1;
    }

    if (job_attrs)
    {
      if ((ipp_attr =
	   ippFindAttribute(job_attrs, "pwg-raster-document-type",
			    IPP_TAG_ZERO)) != NULL ||
          (ipp_attr =
	   ippFindAttribute(job_attrs, "color-space", IPP_TAG_ZERO)) != NULL ||
          (ipp_attr =
	   ippFindAttribute(job_attrs, "color-model", IPP_TAG_ZERO)) != NULL ||
          (ipp_attr =
	   ippFindAttribute(job_attrs, "print-color-mode",
			    IPP_TAG_ZERO)) != NULL ||
          (ipp_attr =
	   ippFindAttribute(job_attrs, "output-mode", IPP_TAG_ZERO)) != NULL)
      {
        ippAttributeString(ipp_attr, buf, sizeof(buf));
        if (!strncasecmp(buf, "AdobeRgb", 8)      ||
	    !strncasecmp(buf, "adobe-rgb", 9)     ||
	    !strcasecmp(buf, "color")             ||
	    !strncasecmp(buf,"Cmyk", 4)           ||
	    !strncasecmp(buf, "Cmy", 3)           ||
	    !strncasecmp(buf, "Srgb", 4)          ||
	    !strncasecmp(buf, "Rgbw", 4)          ||
	    !strcasecmp(buf, "auto")              ||
	    !strncasecmp(buf, "Rgb", 3))
          pxlcolor = 1;
        else if(!strncasecmp(buf, "Device", 6))
        {
          char* ptr = buf + 6;
          if (strtol(ptr, (char **)&ptr, 10) > 1) // If printer seems to
	                                          // support more than 1
	                                          // color 
            pxlcolor = 1;
        }
      }
    }

    if (pxlcolor == 0)   //  Still printer seems to be mono
    {
      const char* val;
      if ((val = cupsGetOption("pwg-raster-document-type", num_options,
			       options)) != NULL ||
	  (val = cupsGetOption("PwgRasterDocumentType", num_options,
			       options)) != NULL ||
	  (val = cupsGetOption("color-space", num_options, options)) != NULL ||
	  (val = cupsGetOption("ColorSpace", num_options, options)) != NULL ||
	  (val = cupsGetOption("color-model", num_options, options)) != NULL ||
	  (val = cupsGetOption("ColorModel", num_options, options)) != NULL ||
	  (val = cupsGetOption("print-color-mode", num_options, options)) !=
	  NULL ||
	  (val = cupsGetOption("output-mode", num_options, options)) != NULL ||
	  (val = cupsGetOption("OutputMode", num_options, options)) != NULL)
      {
        if(!strncasecmp(val, "AdobeRgb", 8)  ||
	   !strncasecmp(val, "adobe-rgb", 9) ||
	   !strcasecmp(val, "color")         ||
	   !strncasecmp(val, "Cmyk", 4)      ||
	   !strncasecmp(val, "Cmy", 3)       ||
	   !strncasecmp(val, "Srgb", 4)      ||
	   !strncasecmp(val, "Rgbw", 4)      ||
	   !strncasecmp(val, "Rgb", 3)       ||
	   !strcasecmp(val, "auto"))
          pxlcolor = 1;
        else if(!strncasecmp(val, "Device", 6))
        {
          const char *ptr = val + 6;
          if (strtol(ptr, (char **)&ptr, 10) > 1) // Printer seems to support
	                                          // more then 1 color 
            pxlcolor = 1;
        }
      }
    } 
  }

  // set PDF-specific options
  if (doc_type == GS_DOC_TYPE_PDF)
    parse_pdf_header_options(fp, &h);

  // fixed other values that pdftopdf handles
  h.MirrorPrint = CUPS_FALSE;
  h.Orientation = CUPS_ORIENT_0;

  // Requested OCR or print-as-image resolution
  if (ocr_active && ocr.resolution > 0)
  {
    h.HWResolution[0] = ocr.resolution;
    h.HWResolution[1] = ocr.resolution;
  }
  else if (outformat == CF_FILTER_OUT_FORMAT_PDF_IMAGE &&
	   _cfFilterOptionsIsPrintAsImage((size_t)num_options, options,
					  job_attrs))
  {
    int rx = 0, ry = 0;

    if (_cfFilterOptionsResolvePrintAsImageResolution(
	    data, (size_t)num_options, options, &rx, &ry))
    {
      h.HWResolution[0] = rx;
      h.HWResolution[1] = ry;
    }
  }

  // Copies made by Ghostscript itself (hardware-copies=false)?
  manual_copies = ((t = cupsGetOption("hardware-copies",
				      num_options, options)) != NULL &&
		   (!strcasecmp(t, "false") || !strcasecmp(t, "off") ||
		    !strcasecmp(t, "no")));

  // Set the total page count for PWG and Apple Raster, also if the header
  // is based on a sample header (PPD). Prefer the pages we have actually
  // counted, as "job-impressions" does not consider page ranges, N-up, ...
  if (outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
      outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER)
  {
    if (pages > 0)
    {
      h.cupsInteger[0] = pages;
      if (manual_copies && h.NumCopies > 1)
	h.cupsInteger[0] *= h.NumCopies;
    }
    else if ((t = cupsGetOption("job-impressions",
				num_options, options)) != NULL &&
	     atoi(t) > 0)
      h.cupsInteger[0] = atoi(t);
  }

  // get all the data from the header and pass it to ghostscript
  header_to_gs_args(&h, gs_args, hdr_outformat, pxlcolor);

  // Enable anti-aliasing for 8-bit+ raster output; Ghostscript rejects
  // AlphaBits on vector devices (pdfwrite, pxlmono/pxlcolor) and it does
  // not help 1-bit/low-bit-depth dithered output.
  if (((outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
	outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
	outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER) &&
       h.cupsBitsPerColor >= 8) ||
      outformat == CF_FILTER_OUT_FORMAT_PCLM ||
      outformat == CF_FILTER_OUT_FORMAT_PDF_IMAGE)
  {
    cupsArrayAdd(gs_args, strdup("-dGraphicsAlphaBits=4"));
    cupsArrayAdd(gs_args, strdup("-dTextAlphaBits=4"));
  }

  // CUPS Raster versions: 2 = compressed; 3 = uncompressed
  // Requires Ghostscript 10.00.0 or later
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER &&
      (t = cupsGetOption("cups-raster-version",
			   num_options, options)) != NULL &&
      (!strcmp(t, "2") || !strcmp(t, "3")))
  {
    snprintf(tmpstr, sizeof(tmpstr), "-dcupsRasterVersion=%s", t);
    cupsArrayAdd(gs_args, strdup(tmpstr));
  }

  // Back side orientation for duplex printing: Normal, ManualTumble,
  // Rotated, Flipped
  // When printing duplex, margins on the back side meeds to get swapped?
  // Requires Ghostscript 10.00.0 or later
  if (h.Duplex)
  {
    int backside;
    // analyze options relevant to Duplex
    // APDuplexRequiresFlippedMargin
    enum {
      FM_NO,
      FM_FALSE,
      FM_TRUE
    } flippedMargin;

    backside = cfGetBackSideOrientation(data);

    t = NULL;
    flippedMargin = FM_NO;

    if (backside >= 0)
    {
      flippedMargin = (backside & 16 ? FM_TRUE :
		       (backside & 8 ? FM_FALSE :
			FM_NO));
      backside &= 7;

      if (backside == CF_BACKSIDE_MANUAL_TUMBLE)
	t = "ManualTumble";
      else if (backside == CF_BACKSIDE_ROTATED)
	t = "Rotated";
      else if (backside == CF_BACKSIDE_FLIPPED)
	t = "Flipped";
      else
	t = "Normal";
    }

    if (t != NULL)
    {
      snprintf(tmpstr, sizeof(tmpstr), "-scupsBackSideOrientation=%s", t);
      cupsArrayAdd(gs_args, strdup(tmpstr));
    }

    if (flippedMargin == FM_TRUE)
      cupsArrayAdd(gs_args, strdup("-dcupsBackSideFlipMargins"));
  }

  // Manual Copies needed (no device copies functionality available)
  // Requires Ghostscript 10.00.0 or later
  if (manual_copies)
    cupsArrayAdd(gs_args, strdup("-dcupsManualCopies"));

  // CUPS font path
  if ((t = cupsGetOption("cups-fontpath",
			 num_options, options)) != NULL &&
      t[0] != '\0')
  {
    snprintf(tmpstr, sizeof(tmpstr), "-I%s", t);
    cupsArrayAdd(gs_args, strdup(tmpstr));
  }

  // Set the device output ICC profile
  if (icc_profile != NULL && icc_profile[0] != '\0')
  {
    snprintf(tmpstr, sizeof(tmpstr), "-sOutputICCProfile=%s", icc_profile);
    cupsArrayAdd(gs_args, strdup(tmpstr));
  }
  else if (!cm_disabled &&
	   (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER ||
	    outformat == CF_FILTER_OUT_FORMAT_PWG_RASTER ||
	    outformat == CF_FILTER_OUT_FORMAT_APPLE_RASTER))
  {
    // Set standard output ICC profile sGray/sRGB/AdobeRGB
    if (h.cupsColorSpace == CUPS_CSPACE_SW)
      cupsArrayAdd(gs_args, strdup("-sOutputICCProfile=sgray.icc"));
    else if (h.cupsColorSpace == CUPS_CSPACE_SRGB)
      cupsArrayAdd(gs_args, strdup("-sOutputICCProfile=srgb.icc"));
    else if (h.cupsColorSpace == CUPS_CSPACE_ADOBERGB)
      cupsArrayAdd(gs_args, strdup("-sOutputICCProfile=a98.icc"));
  }
  else if (!cm_disabled &&
	   outformat == CF_FILTER_OUT_FORMAT_PCLM)
  {
    // Set standard output ICC profile sGray/sRGB
    if (h.cupsColorSpace == CUPS_CSPACE_SW)
      cupsArrayAdd(gs_args, strdup("-sOutputICCProfile=sgray.icc"));
    else if (h.cupsColorSpace == CUPS_CSPACE_SRGB)
      cupsArrayAdd(gs_args, strdup("-sOutputICCProfile=srgb.icc"));
  }
  else if (!cm_disabled &&
	   outformat == CF_FILTER_OUT_FORMAT_PXL)
  {
    // Set standard output ICC profile sGray/sRGB
    if (pxlcolor == 0)
      cupsArrayAdd(gs_args, strdup("-sOutputICCProfile=sgray.icc"));
    else if (pxlcolor == 1)
      cupsArrayAdd(gs_args, strdup("-sOutputICCProfile=srgb.icc"));
  }
  else if (!cm_disabled &&
	   (outformat == CF_FILTER_OUT_FORMAT_PDF_IMAGE ||
	    outformat == CF_FILTER_OUT_FORMAT_PDF_OCR))
  {
    // Raster-only PDF (with or without OCR text layer): The 8-bit
    // devices are gray, an RGB profile makes Ghostscript fail with
    // "undefined in .putdeviceprops"
    if (raster_pdf_gray)
      cupsArrayAdd(gs_args, strdup("-sOutputICCProfile=sgray.icc"));
    else
      cupsArrayAdd(gs_args, strdup("-sOutputICCProfile=srgb.icc"));
  }
  else if (!cm_disabled)
    cupsArrayAdd(gs_args, strdup("-sOutputICCProfile=srgb.icc"));

  if ((t = cupsGetOption("cupsHalftoneType", num_options, options)) != NULL ||
      (t = cupsGetOption("halftone-type", num_options, options)) != NULL)
  {
    if (!strcasecmp(t, "true") || !strcasecmp(t, "on") ||
	!strcasecmp(t, "yes") || !strcasecmp(t, "stochastic"))
      halftonetype = HALFTONE_STOCHASTIC;
    else if (!strcasecmp(t, "foo2zjs"))
      halftonetype = HALFTONE_FOO2ZJS;
    else if (!strcasecmp(t, "bi-level"))
      halftonetype = HALFTONE_BI_LEVEL;
    else if (!strcasecmp(t, "dithering"))
      halftonetype = HALFTONE_DITHERING;
    else if (!strncasecmp(t, "genordered", 10) &&
	    (t[10] == '-' || t[10] == '\0'))
    {
      halftonetype = HALFTONE_GENORDERED;
      if (t[10] == '-')
      {
	const char *p = t + 11;
	char *endp;
	long v;
	v = strtol(p, &endp, 10);
	if (endp != p) { ht_frequency = (int)v; p = endp; }
	if (*p == '-')
	{
	  p++;
	  v = strtol(p, &endp, 10);
	  if (endp != p) { ht_angle = (int)v; p = endp; }
	  if (*p == '-')
	  {
	    p++;
	    v = strtol(p, &endp, 10);
	    if (endp != p) { ht_dotshape = (int)v; p = endp; }
	    if (*p == '-')
	    {
	      p++;
	      v = strtol(p, &endp, 10);
	      if (endp != p) ht_gamma = (int)v;
	    }
	  }
	}
      }
    }
    else if (!strncasecmp(t, "spot", 4) &&
	    (t[4] == '-' || t[4] == '\0'))
    {
      halftonetype = HALFTONE_SPOT;
      if (t[4] == '-')
      {
	const char *p = t + 5;
	char *endp;
	long v;
	v = strtol(p, &endp, 10);
	if (endp != p) { ht_frequency = (int)v; p = endp; }
	if (*p == '-')
	{
	  p++;
	  v = strtol(p, &endp, 10);
	  if (endp != p) { ht_angle = (int)v; p = endp; }
	  if (*p == '-')
	  {
	    p++;
	    v = strtol(p, &endp, 10);
	    if (endp != p) { ht_dotshape = (int)v; p = endp; }
	    if (*p == '-')
	    {
	      p++;
	      v = strtol(p, &endp, 10);
	      if (endp != p) ht_gamma = (int)v;
	    }
	  }
	}
      }
    }
  }

  //
  // For bi-level type, also check print-color-mode, the way it is
  // handled by Poppler pwgtoraster/pdftoraster/pclmtoraster utilities.
  //
  if ((t = cupsGetOption("print-color-mode", num_options, options)) != NULL &&
      !strcasecmp(t, "bi-level"))
    halftonetype = HALFTONE_BI_LEVEL;

  //
  // Use Stochastic Halftone dithering found in GhostScript stocht.ps library file.
  // It is activated automatically.
  //
  if (halftonetype == HALFTONE_STOCHASTIC)
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: Ghostscript using Stochastic Halftone dithering.");
    cupsArrayAdd(gs_args, strdup("stocht.ps"));
  }

  // Switch to taking PostScript commands on the Ghostscript command line
  cupsArrayAdd(gs_args, strdup("-c"));

  //
  // Set margins if we have a bounding box defined and output format
  // is not PDF, as PDF output we have only in the PostScript-to-PDF
  // filtering case which happens for converting PostScript input
  // files before pdftopdf so margins will be handled later, whereas
  // the other output formats for PDF-to-something filtering after
  // cfFilterPDFToPDF, to format the pages for the printer, so margins are
  // important.
  //

  // Scans (OCR output) are kept as they are, without printer margins
  if (h.cupsImagingBBox[3] > 0.0 && outformat != CF_FILTER_OUT_FORMAT_PDF &&
      !scan_mode)
  {
    snprintf(tmpstr, sizeof(tmpstr),
	     "<</.HWMargins[%f %f %f %f] /Margins[0 0]>>setpagedevice",
	     h.cupsImagingBBox[0], h.cupsImagingBBox[1],
	     h.cupsPageSize[0] - h.cupsImagingBBox[2],
	     h.cupsPageSize[1] - h.cupsImagingBBox[3]);
    cupsArrayAdd(gs_args, strdup(tmpstr));
  }

  if (!cm_disabled &&
      (t = cupsGetOption("profile", num_options, options)) != NULL)
  {
    snprintf(tmpstr, sizeof(tmpstr), "<</cupsProfile(%s)>>setpagedevice", t);
    cupsArrayAdd(gs_args, strdup(tmpstr));
  }

  //
  // Do we have a "center-of-pixel" or "CenterOfPixel" command line
  // option set to "true"? In this case let Ghostscript use the
  // center-of-pixel rule instead of the PostScript-standard
  // any-part-of-pixel rule when filling a path. This improves the
  // accuracy of graphics (like bar codes for example) on
  // low-resolution printers (like label printers with typically 203
  // dpi). See
  // https://bugs.linuxfoundation.org/show_bug.cgi?id=1373
  //

  if (((t = cupsGetOption("CenterOfPixel", num_options, options)) != NULL ||
       (t = cupsGetOption("center-of-pixel", num_options, options)) != NULL) &&
      (!strcasecmp(t, "true") || !strcasecmp(t, "on") ||
       !strcasecmp(t, "yes")))
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: Ghostscript using Center-of-Pixel method to "
		 "fill paths.");
    cupsArrayAdd(gs_args, strdup("0 0 .setfilladjust2"));
  }
  else
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: Ghostscript using Any-Part-of-Pixel method to "
		 "fill paths.");

  //
  // Use halftone dithering algorithm found in foo2zjs-pstops file
  //
  if (halftonetype == HALFTONE_FOO2ZJS)
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: Ghostscript using foo2zjs Halftone dithering.");
    cupsArrayAdd(gs_args, strdup("/SpotDot { 180 mul cos exch 180 mul cos add 2 div } def\
<<\
    /HalftoneType 5\
    /Cyan <<\
        /HalftoneType 1\
        /AccurateScreens true\
        /Frequency 150\
        /Angle 105\
        /SpotFunction /SpotDot load\
    >>\
    /Magenta <<\
        /HalftoneType 1\
        /AccurateScreens true\
        /Frequency 150\
        /Angle 165\
        /SpotFunction /SpotDot load\
    >>\
    /Yellow <<\
        /HalftoneType 1\
        /AccurateScreens true\
        /Frequency 150\
        /Angle 30\
        /SpotFunction /SpotDot load\
    >>\
    /Black <<\
        /HalftoneType 1\
        /AccurateScreens true\
        /Frequency 150\
        /Angle 45\
        /SpotFunction /SpotDot load\
    >>\
    /Default <<\
        /HalftoneType 1\
        /AccurateScreens true\
        /Frequency 150\
        /Angle 37\
        /SpotFunction /SpotDot load\
    >>\
>> /Default exch /Halftone defineresource sethalftone"));
  }

  //
  // Use simple threshold (bi-level) halftone algorithm
  //
  if (halftonetype == HALFTONE_BI_LEVEL)
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: Ghostscript using Bi-Level Halftone dithering.");
    cupsArrayAdd(gs_args, strdup("{ .5 gt { 1 } { 0 } ifelse} settransfer"));
  }

  //
  // Use 8x8 ordered dithering.
  //
  // This uses .setloresscreen Ghostscript setup function which is a part
  // of dithering vs halftoning automatic selection code and is used only
  // if DPI of the output device is low (< 150).
  // To correctly force it, we need to call it in Install function of
  // Page Device.
  // DPI is auto-detected and passed for screen frequency calculation.
  //
  // Particularly useful for printing images on label printers (203 DPI).
  //
  if (halftonetype == HALFTONE_DITHERING)
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: Ghostscript using 8x8 ordered dithering.");
    cupsArrayAdd(gs_args, strdup("<< /Install { 72 72 matrix defaultmatrix dtransform abs exch abs .min .setloresscreen } >> setpagedevice"));
  }

  //
  // Ghostscript .genordered advanced ordered dithering
  // PostScript HalftoneType 3 (threshold array based).
  //
  // This uses the .genordered operator to generate an ordered dither
  // halftone screen with configurable frequency, angle and dot shape.
  //
  // Dot shapes:
  // 0=CIRCLE, 1=REDBOOK, 2=INVERTED, 3=RHOMBOID, 4=LINE_X, 5=LINE_Y,
  // 6=DIAMOND1, 7=DIAMOND2, 8=ROUNDSPOT */
  //
  if (halftonetype == HALFTONE_GENORDERED)
  {
    char ht_transfer[16] = {0};
    if (ht_gamma >= 1 && ht_gamma <= 99)
      snprintf(ht_transfer, sizeof(ht_transfer), "0.%02d exp", ht_gamma);
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: Ghostscript using .genordered halftone (frequency=%d angle=%d dotshape=%d gamma=%s).",
		 ht_frequency, ht_angle, ht_dotshape,
		 ht_transfer[0] ? ht_transfer : "default");
    snprintf(tmpstr, sizeof(tmpstr),
	     "<< /Frequency %d /Angle %d /DotShape %d >> .genordered /Default exch /Halftone defineresource sethalftone { %s } settransfer 0.003 setsmoothness",
	     ht_frequency, ht_angle, ht_dotshape, ht_transfer);
    cupsArrayAdd(gs_args, strdup(tmpstr));
  }

  //
  // PostScript HalftoneType 1 spot-function halftone algorithm.
  //
  // Spot functions are from PDF specification, see ht_spot_functions array.
  //
  if (halftonetype == HALFTONE_SPOT)
  {
    int shape = ht_dotshape;
    char ht_transfer[16] = {0};
    if (shape < 0) shape = 0;
    if (shape >= HT_SPOT_FUNCTIONS_COUNT) shape = HT_SPOT_FUNCTIONS_COUNT - 1;
    if (ht_gamma >= 1 && ht_gamma <= 99)
      snprintf(ht_transfer, sizeof(ht_transfer), "0.%02d exp", ht_gamma);
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterGhostscript: Ghostscript using Spot halftone (frequency=%d angle=%d dotshape=%d gamma=%s).\n",
		 ht_frequency, ht_angle, shape,
		 ht_transfer[0] ? ht_transfer : "default");
    snprintf(tmpstr, sizeof(tmpstr),
	     "<< /HalftoneType 1 /Frequency %d /Angle %d /SpotFunction %s >> /Default exch /Halftone defineresource sethalftone { %s } settransfer 0.003 setsmoothness",
	     ht_frequency, ht_angle, ht_spot_functions[shape], ht_transfer);
    cupsArrayAdd(gs_args, strdup(tmpstr));
  }

  // Mark the end of PostScript commands supplied on the Ghostscript command
  // line (with the "-c" option), so that we can supply the input file name
  cupsArrayAdd(gs_args, strdup("-f"));

  // Let Ghostscript read from stdin
  cupsArrayAdd(gs_args, strdup("-_"));

  // Execute Ghostscript command line ...
  snprintf(tmpstr, sizeof(tmpstr), "%s", CUPS_GHOSTSCRIPT);

  // call Ghostscript
  rewind(fp);
  status = gs_spawn (tmpstr, gs_args, envp, fp, gs_outfd, log, ld,
		     iscanceled, icd);

  if (ocr_active && ocr.fallback)
  {
    // Copy the temporary OCR output to the output on success, otherwise
    // run again without OCR
    struct stat st;

    if (status == 0 &&
	(fstat(ocr_tempfd, &st) < 0 || st.st_size == 0))
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterGhostscript: OCR: Ghostscript produced no output");
      status = 1;
    }

    if (status == 0)
    {
      if (lseek(ocr_tempfd, 0, SEEK_SET) < 0 ||
	  copy_fd_to_fd(ocr_tempfd, outputfd) < 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterGhostscript: OCR: Unable to copy output: %s",
		     strerror(errno));
	status = 1;
      }
    }
    else if (!iscanceled || !iscanceled(icd))
    {
      if (log) log(ld, CF_LOGLEVEL_WARN,
		   "cfFilterGhostscript: OCR failed, falling back to "
		   "raster-only PDF without text layer");
      close(ocr_tempfd);
      ocr_tempfd = -1;
      unlink(ocr_tempfile);
      ocr_tempfile[0] = '\0';
      if (lseek(retry_fd, 0, SEEK_SET) < 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterGhostscript: Unable to rewind input for "
		     "fallback: %s", strerror(errno));
	status = 1;
      }
      else
      {
	// The nested call reads retry_fd and closes it and outputfd
	status = ghostscript_filter(retry_fd, outputfd, 1, data,
				    CF_FILTER_OUT_FORMAT_PDF_IMAGE, 1, 0);
	retry_fd = -1;
	outputfd_closed = 1;
      }
    }
  }

  if (status != 0)
    status = 1;
out:
  for (i = 0; envp[i]; i ++)
    free(envp[i]);
  if (fp)
    fclose(fp);
  else if (inputfd >= 0)
    close(inputfd);
  if (filename)
    // Remove name of temp file
    unlink(filename);
  if (gs_args)
  {
    while ((tmp = cupsArrayGetFirst(gs_args)) != NULL)
    {
      cupsArrayRemove(gs_args, tmp);
      free(tmp);
    }
    cupsArrayDelete(gs_args);
  }
  free(icc_profile);
  if (ocr_tempfd >= 0)
    close(ocr_tempfd);
  if (ocr_tempfile[0])
    unlink(ocr_tempfile);
  if (retry_fd >= 0)
    close(retry_fd);
  if (!outputfd_closed && outputfd >= 0)
    close(outputfd);
  return (status);
}


//
// 'cfFilterGhostscript()' - Filter function to use Ghostscript for print
//                           data conversions
//

int                                         // O - Error status
cfFilterGhostscript(int inputfd,            // I - File descriptor input stream
		    int outputfd,           // I - File descriptor output stream
		    int inputseekable,      // I - Is input stream seekable?
		    cf_filter_data_t *data, // I - Job and printer data
		    void *parameters)       // I - Filter-specific parameters
{
  cf_filter_out_format_t outformat;
  const char *t;


  if (parameters)
  {
    outformat = *(cf_filter_out_format_t *)parameters;
    if (outformat != CF_FILTER_OUT_FORMAT_PDF &&
	outformat != CF_FILTER_OUT_FORMAT_PDF_IMAGE &&
	outformat != CF_FILTER_OUT_FORMAT_PDF_OCR &&
	outformat != CF_FILTER_OUT_FORMAT_PCLM &&
	outformat != CF_FILTER_OUT_FORMAT_CUPS_RASTER &&
	outformat != CF_FILTER_OUT_FORMAT_PWG_RASTER &&
	outformat != CF_FILTER_OUT_FORMAT_APPLE_RASTER &&
	outformat != CF_FILTER_OUT_FORMAT_PXL)
      outformat = CF_FILTER_OUT_FORMAT_CUPS_RASTER;
  }
  else
  {
    t = data->final_content_type;
    if (t)
    {
      if (strcasestr(t, "pwg"))
	outformat = CF_FILTER_OUT_FORMAT_PWG_RASTER;
      else if (strcasestr(t, "urf"))
	outformat = CF_FILTER_OUT_FORMAT_APPLE_RASTER;
      else if (strcasestr(t, "pclm"))
	outformat = CF_FILTER_OUT_FORMAT_PCLM;
      else if (strcasestr(t, "pcl-xl"))
	outformat = CF_FILTER_OUT_FORMAT_PXL;
      else if (strcasestr(t, "ocr"))
	outformat = CF_FILTER_OUT_FORMAT_PDF_OCR;
      else if (strcasestr(t, "pdf"))
	outformat = CF_FILTER_OUT_FORMAT_PDF;
      else
	outformat = CF_FILTER_OUT_FORMAT_CUPS_RASTER;
    }
    else
      outformat = CF_FILTER_OUT_FORMAT_CUPS_RASTER;
  }

  // libppd asks for PWG Raster with media-class=PwgRaster when the PPD
  // has *PWGRaster: "Yes"
  if (outformat == CF_FILTER_OUT_FORMAT_CUPS_RASTER)
  {
    t = cupsGetOption("media-class", data->num_options, data->options);
    if (t == NULL)
      t = cupsGetOption("MediaClass", data->num_options, data->options);
    if (t != NULL && strcasestr(t, "pwg"))
      outformat = CF_FILTER_OUT_FORMAT_PWG_RASTER;
  }

  bool print_as_image_active =
      (outformat == CF_FILTER_OUT_FORMAT_PDF_IMAGE &&
       _cfFilterOptionsIsPrintAsImage((size_t)data->num_options,
				      data->options, data->job_attrs));

  return (ghostscript_filter(inputfd, outputfd, inputseekable, data,
			     outformat,
			     outformat == CF_FILTER_OUT_FORMAT_PDF_OCR ||
			     print_as_image_active,
			     !parameters &&
			     outformat == CF_FILTER_OUT_FORMAT_PDF_OCR));
}


//
// 'cfFilterGhostscriptOCRAvailable()' - Check whether searchable PDF
//                                       output is possible
//

int                                         // O - 1 if available, 0 if not
cfFilterGhostscriptOCRAvailable(
    cf_filter_data_t *data,                 // I - Job data (options, logging)
                                            //     or NULL
    char *tessdata_dir,                     // O - Directory of language data
                                            //     or NULL
    size_t tessdata_dir_size)               // I - Size of tessdata_dir buffer
{
  ocr_settings_t ocr;
  cf_logfunc_t log = data ? data->logfunc : NULL;
  void *ld = data ? data->logdata : NULL;


  ocr_resolve_settings(data, &ocr);
  if (!ocr_check_available(&ocr, log, ld))
    return (0);

  if (tessdata_dir && tessdata_dir_size > 0)
  {
    strncpy(tessdata_dir, ocr.tessdata_dir, tessdata_dir_size - 1);
    tessdata_dir[tessdata_dir_size - 1] = '\0';
  }

  return (1);
}
