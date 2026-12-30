//
// Image file to PDF filter function for libcupsfilters.
// Originally developped by BBR Inc. 2006-2007
//
// This is based on imagetops.c of CUPS
//
// imagetops.c copyright notice is follows
//
//   Copyright 1993-2006 by Easy Software Products.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

//
// Include necessary headers...
//

#include "config.h"
#include <cupsfilters/filter.h>
#include <cupsfilters/image.h>
#include <cupsfilters/ipp.h>
#include <cupsfilters/raster.h>
#include <cupsfilters/image-private.h>
#include <cupsfilters/libcups2-private.h>
#include <math.h>
#include <ctype.h>
#include <errno.h>

#define N_OBJECT_ALLOC 100
#define LINEBUFSIZE 1024


//
// Types...
//

struct pdfObject        // PDF object information @private@
{
    int offset;     // Offset of object in output file
};

typedef struct imagetopdf_doc_s         // Document information @private@
{
  int		Flip,			// Flip/mirror pages
		XPosition,		// Horizontal position on page
		YPosition,		// Vertical position on page
		Collate,		// Collate copies?
		Copies,			// Number of copies
		Reverse,		// Output order
		EvenDuplex;		// Duplex needs even number of pages?
  int   	Orientation,    	// 0 = portrait, 1 = landscape, etc.
        	Duplex,         	// Duplexed?
        	Color;    	 	// Print in color?
  float 	PageLeft,       	// Left margin
        	PageRight,      	// Right margin
        	PageBottom,     	// Bottom margin
        	PageTop,        	// Top margin
        	PageWidth,      	// Total page width
        	PageLength;     	// Total page length
  struct pdfObject *objects;  // PDF objects
  int		currentObjectNo;      // Current object number
  int		allocatedObjectNum;   // Allocated number of objects
  int		currentOffset;        // Current offset in output file
  int		xrefOffset;           // Offset of xref table
  int		*pageObjects;         // Page objects
  int		catalogObj;           // Catalog object
  int		pagesObj;       // Pages object
  const char	*title;
  int		xpages,			// # x pages
		ypages,			// # y pages
		xpage,			// Current x page
		ypage,			// Current y page
		page,			// Current page number
		total_pages;		// Total number of pages allocated
  int		xc0, yc0,		// Corners of the page in
		xc1, yc1;		// image coordinates
  float		left, top;		// Left and top of image
  float		xprint,			// Printable area
		yprint,
		xinches,		// Total size in inches
		yinches;
  float		xsize,			// Total size in points
		ysize,
		xsize2,
		ysize2;           // Total size in points for 2-up printing
  float		aspect;			// Aspect ratio
  cf_image_t	*img;			// Image to print
  int		colorspace;		// Output colorspace
  cf_ib_t	*row;			// Current row
  float		gammaval;		// Gamma correction value
  float		brightness;		// Gamma correction value
  char		linebuf[LINEBUFSIZE];   // Line buffer for output
  FILE		*outputfp;              // Output file pointer
} imagetopdf_doc_t;


//
// Local functions...
//

#ifdef OUT_AS_HEX
static void	out_hex(imagetopdf_doc_t *doc, cf_ib_t *, int, int);
#else
#ifdef OUT_AS_ASCII85
static void	out_ascii85(imagetopdf_doc_t *doc, cf_ib_t *, int, int);
#else
static void	out_bin(imagetopdf_doc_t *doc, cf_ib_t *, int, int);
#endif
#endif
static void	out_pdf(imagetopdf_doc_t *doc, const char *str);
static void	putc_pdf(imagetopdf_doc_t *doc, char c);
static int	new_obj(imagetopdf_doc_t *doc);
static void	free_all_obj(imagetopdf_doc_t *doc);
static void	out_xref(imagetopdf_doc_t *doc);
static void	out_trailer(imagetopdf_doc_t *doc);
static void	out_string(imagetopdf_doc_t *doc, const char *s);
static int	out_prologue(imagetopdf_doc_t *doc, int nPages);
static int	alloc_page_objects(imagetopdf_doc_t *doc, int noPages);
static void	set_offset(imagetopdf_doc_t *doc, int obj);
static int	out_page_object(imagetopdf_doc_t *doc, int pageObj,
			      int contentsObj, int imgObj);
static int	out_page_contents(imagetopdf_doc_t *doc, int contentsObj);
static int	out_image(imagetopdf_doc_t *doc, int imgObj);

static void
set_offset(imagetopdf_doc_t *doc,
	   int obj)
{
  doc->objects[obj].offset = doc->currentOffset;
}

static int
alloc_page_objects(imagetopdf_doc_t *doc,
		   int nPages)
{
  int i, n;

  if (nPages <= 0)
    return (-1);

  if ((doc->pageObjects = calloc(nPages, sizeof(int))) == NULL)
    return (-1);
  for (i = 0;i < nPages;i++)
  {
    if ((n = new_obj(doc)) >= 0)
      doc->pageObjects[i] = n;
    else
      return (-1);
  }
  return (0);
}

static int
new_obj(imagetopdf_doc_t *doc)
{
  if (doc->objects == NULL)
  {
    if ((doc->objects = malloc(sizeof(struct pdfObject) * N_OBJECT_ALLOC)) ==
	NULL)
      return(-1);
    doc->allocatedObjectNum = N_OBJECT_ALLOC;
  }
  if (doc->currentObjectNo >= doc->allocatedObjectNum)
  {
    if ((doc->objects = realloc(doc->objects,
				sizeof(struct pdfObject) *
				(doc->allocatedObjectNum + N_OBJECT_ALLOC))) ==
	NULL)
      return(-1);
    doc->allocatedObjectNum += N_OBJECT_ALLOC;
  }
  doc->objects[doc->currentObjectNo].offset = doc->currentOffset;
  return (doc->currentObjectNo++);
}

static void
free_all_obj(imagetopdf_doc_t *doc)
{
  if (doc->objects != NULL)
  {
    free(doc->objects);
    doc->objects = NULL;
  }
}

static void
putc_pdf(imagetopdf_doc_t *doc,
	 char c)
{
  fputc(c, doc->outputfp);
  doc->currentOffset++;
}

static void
out_pdf(imagetopdf_doc_t *doc,
	const char *str)
{
  unsigned long len = strlen(str);

  fputs(str, doc->outputfp);
  doc->currentOffset += len;
}

static void
out_xref(imagetopdf_doc_t *doc)
{
  char buf[21];
  int i;

  doc->xrefOffset = doc->currentOffset;
  out_pdf(doc, "xref\n");
  snprintf(buf, 21, "0 %d\n", doc->currentObjectNo);
  out_pdf(doc, buf);
  out_pdf(doc, "0000000000 65535 f \n");
  for (i = 1; i < doc->currentObjectNo; i ++)
  {
    snprintf(buf, 21, "%010d 00000 n \n", doc->objects[i].offset);
    out_pdf(doc, buf);
  }
}

static void
out_string(imagetopdf_doc_t *doc,
	   const char *s)
{
  char c;

  putc_pdf(doc, '(');
  for (; s && (c = *s) != '\0'; s ++)
  {
    if (c == '\\' || c == '(' || c == ')')
      putc_pdf(doc, '\\');
    putc_pdf(doc, c);
  }
  putc_pdf(doc, ')');
}

static void
out_trailer(imagetopdf_doc_t *doc)
{
  time_t	curtime;
  struct tm	*curtm;
  char		curdate[255];

  curtime = time(NULL);
  curtm = localtime(&curtime);
  strftime(curdate, sizeof(curdate), "D:%Y%m%d%H%M%S%z", curtm);

  out_pdf(doc, "trailer\n");
  snprintf(doc->linebuf, LINEBUFSIZE, "<</Size %d ", doc->currentObjectNo);
  out_pdf(doc, doc->linebuf);
  out_pdf(doc, "/Root 1 0 R\n");
  out_pdf(doc, "/Info << ");
  if (doc->title)
  {
    out_pdf(doc, "/Title ");
    out_string(doc, doc->title);
    putc_pdf(doc, ' ');
  }
  snprintf(doc->linebuf, LINEBUFSIZE, "/CreationDate (%s) ", curdate);
  out_pdf(doc, doc->linebuf);
  snprintf(doc->linebuf, LINEBUFSIZE, "/ModDate (%s) ", curdate);
  out_pdf(doc, doc->linebuf);
  out_pdf(doc, "/Producer (imagetopdf) ");
  out_pdf(doc, "/Trapped /False >>\n");
  out_pdf(doc, ">>\n");
  out_pdf(doc, "startxref\n");
  snprintf(doc->linebuf, LINEBUFSIZE, "%d\n", doc->xrefOffset);
  out_pdf(doc, doc->linebuf);
  out_pdf(doc, "%%EOF\n");
}

static int
out_prologue(imagetopdf_doc_t *doc,
	     int nPages)
{
  int i;

  // out header
  if (new_obj(doc) < 0) // dummy for no 0 object
    return (-1);
  out_pdf(doc, "%PDF-1.3\n");
  // out binary for transfer program
  doc->linebuf[0] = '%';
  doc->linebuf[1] = (char)129;
  doc->linebuf[2] = (char)130;
  doc->linebuf[3] = (char)131;
  doc->linebuf[4] = (char)132;
  doc->linebuf[5] = '\n';
  doc->linebuf[6] = (char)0;
  out_pdf(doc, doc->linebuf);
  out_pdf(doc, "% This file was generated by imagetopdf\n");

  if ((doc->catalogObj = new_obj(doc)) < 0)
    return (-1);
  if ((doc->pagesObj = new_obj(doc)) < 0)
    return (-1);
  if (alloc_page_objects(doc, nPages) < 0)
    return (-1);

  // out catalog
  snprintf(doc->linebuf, LINEBUFSIZE,
    "%d 0 obj <</Type/Catalog /Pages %d 0 R ", doc->catalogObj, doc->pagesObj);
  out_pdf(doc, doc->linebuf);
  out_pdf(doc, ">> endobj\n");

  // out Pages
  set_offset(doc, doc->pagesObj);
  snprintf(doc->linebuf, LINEBUFSIZE,
    "%d 0 obj <</Type/Pages /Kids [ ", doc->pagesObj);
  out_pdf(doc, doc->linebuf);
  if (doc->Reverse)
  {
    for (i = nPages - 1; i >= 0; i --)
    {
      snprintf(doc->linebuf, LINEBUFSIZE, "%d 0 R ", doc->pageObjects[i]);
      out_pdf(doc, doc->linebuf);
    }
  }
  else
    {
    for (i = 0; i < nPages; i ++)
    {
      snprintf(doc->linebuf, LINEBUFSIZE, "%d 0 R ", doc->pageObjects[i]);
      out_pdf(doc, doc->linebuf);
    }
  }
  out_pdf(doc, "] ");
  snprintf(doc->linebuf, LINEBUFSIZE, "/Count %d >> endobj\n", nPages);
  out_pdf(doc, doc->linebuf);
  return (0);
}

static int
out_page_object(imagetopdf_doc_t *doc,
		int pageObj,
		int contentsObj,
		int imgObj)
{
  int trfuncObj;
  int lengthObj;
  int startOffset;
  int length;
  int outTrfunc = (doc->gammaval != 1.0 || doc->brightness != 1.0);

  // out Page Object
  set_offset(doc, pageObj);
  snprintf(doc->linebuf, LINEBUFSIZE,
    "%d 0 obj <</Type/Page /Parent %d 0 R ",
    pageObj, doc->pagesObj);
  out_pdf(doc, doc->linebuf);
  snprintf(doc->linebuf, LINEBUFSIZE,
    "/MediaBox [ 0 0 %f %f ] ", doc->PageWidth, doc->PageLength);
  out_pdf(doc, doc->linebuf);
  snprintf(doc->linebuf, LINEBUFSIZE,
    "/TrimBox [ 0 0 %f %f ] ", doc->PageWidth, doc->PageLength);
  out_pdf(doc, doc->linebuf);
  snprintf(doc->linebuf, LINEBUFSIZE,
    "/CropBox [ 0 0 %f %f ] ", doc->PageWidth, doc->PageLength);
  out_pdf(doc, doc->linebuf);
  if (contentsObj >= 0)
  {
    snprintf(doc->linebuf, LINEBUFSIZE,
      "/Contents %d 0 R ", contentsObj);
    out_pdf(doc, doc->linebuf);
    snprintf(doc->linebuf, LINEBUFSIZE,
      "/Resources <</ProcSet [/PDF] "
      "/XObject << /Im %d 0 R >>\n", imgObj);
    out_pdf(doc, doc->linebuf);
  }
  else
  {
    // empty page
    snprintf(doc->linebuf, LINEBUFSIZE,
      "/Resources <</ProcSet [/PDF] \n");
    out_pdf(doc, doc->linebuf);
  }
  if (outTrfunc)
  {
    if ((trfuncObj = new_obj(doc)) < 0)
      return (-1);
    if ((lengthObj = new_obj(doc)) < 0)
      return (-1);
    snprintf(doc->linebuf, LINEBUFSIZE,
      "/ExtGState << /GS1 << /TR %d 0 R >> >>\n", trfuncObj);
    out_pdf(doc, doc->linebuf);
  }
  out_pdf(doc, "     >>\n>>\nendobj\n");

  if (outTrfunc)
  {
    // out translate function
    set_offset(doc, trfuncObj);
    snprintf(doc->linebuf, LINEBUFSIZE,
      "%d 0 obj <</FunctionType 4 /Domain [0 1.0]"
      " /Range [0 1.0] /Length %d 0 R >>\n",
      trfuncObj, lengthObj);
    out_pdf(doc, doc->linebuf);
    out_pdf(doc, "stream\n");
    startOffset = doc->currentOffset;
    snprintf(doc->linebuf, LINEBUFSIZE,
     "{ neg 1 add dup 0 lt { pop 1 } { %.3f exp neg 1 add } "
     "ifelse %.3f mul }\n", doc->gammaval, doc->brightness);
    out_pdf(doc, doc->linebuf);
    length = doc->currentOffset - startOffset;
    snprintf(doc->linebuf, LINEBUFSIZE,
     "endstream\nendobj\n");
    out_pdf(doc, doc->linebuf);

    // out length object
    set_offset(doc, lengthObj);
    snprintf(doc->linebuf, LINEBUFSIZE,
      "%d 0 obj %d endobj\n", lengthObj, length);
    out_pdf(doc, doc->linebuf);
  }
  return (0);
}

static int
out_page_contents(imagetopdf_doc_t *doc,
		  int contentsObj)
{
  int startOffset;
  int lengthObj;
  int length;

  set_offset(doc, contentsObj);
  if ((lengthObj = new_obj(doc)) < 0)
    return (-1);
  snprintf(doc->linebuf, LINEBUFSIZE,
    "%d 0 obj <</Length %d 0 R >> stream\n", contentsObj, lengthObj);
  out_pdf(doc, doc->linebuf);
  startOffset = doc->currentOffset;

  if (doc->gammaval != 1.0 || doc->brightness != 1.0)
    out_pdf(doc, "/GS1 gs\n");
  if (doc->Flip)
  {
    snprintf(doc->linebuf, LINEBUFSIZE,
      "-1 0 0 1 %.0f 0 cm\n", doc->PageWidth);
    out_pdf(doc, doc->linebuf);
  }

  switch (doc->Orientation)
  {
    case 1:
	snprintf(doc->linebuf, LINEBUFSIZE,
	  "0 1 -1 0 %.0f 0 cm\n", doc->PageWidth);
	out_pdf(doc, doc->linebuf);
	break;
    case 2:
	snprintf(doc->linebuf, LINEBUFSIZE,
	  "-1 0 0 -1 %.0f %.0f cm\n", doc->PageWidth, doc->PageLength);
	out_pdf(doc, doc->linebuf);
	break;
    case 3:
	snprintf(doc->linebuf, LINEBUFSIZE,
	  "0 -1 1 0 0 %.0f cm\n", doc->PageLength);
	out_pdf(doc, doc->linebuf);
	break;
  }

  doc->xc0 = cfImageGetWidth(doc->img) * doc->xpage / doc->xpages;
  doc->xc1 = cfImageGetWidth(doc->img) * (doc->xpage + 1) / doc->xpages - 1;
  doc->yc0 = cfImageGetHeight(doc->img) * doc->ypage / doc->ypages;
  doc->yc1 = cfImageGetHeight(doc->img) * (doc->ypage + 1) / doc->ypages - 1;

  snprintf(doc->linebuf, LINEBUFSIZE,
    "1 0 0 1 %.1f %.1f cm\n", doc->left, doc->top);
  out_pdf(doc, doc->linebuf);

  snprintf(doc->linebuf, LINEBUFSIZE,
    "%.3f 0 0 %.3f 0 0 cm\n",
     doc->xprint * 72.0, doc->yprint * 72.0);
  out_pdf(doc, doc->linebuf);
  out_pdf(doc, "/Im Do\n");
  length = doc->currentOffset - startOffset - 1;
  out_pdf(doc, "endstream\nendobj\n");

  // out length object
  set_offset(doc, lengthObj);
  snprintf(doc->linebuf, LINEBUFSIZE,
    "%d 0 obj %d endobj\n", lengthObj, length);
  out_pdf(doc, doc->linebuf);
  return (0);
}

static int
out_image(imagetopdf_doc_t *doc,
	  int imgObj)
{
  int		y;			// Current Y coordinate in image
#ifdef OUT_AS_ASCII85
  int		out_offset;		// Offset into output buffer
#endif
  int		out_length;		// Length of output buffer
  int startOffset;
  int lengthObj;
  int length;

  set_offset(doc, imgObj);
  if ((lengthObj = new_obj(doc)) < 0)
    return (-1);
  snprintf(doc->linebuf, LINEBUFSIZE,
    "%d 0 obj << /Length %d 0 R /Type /XObject "
    "/Subtype /Image /Name /Im"
#ifdef OUT_AS_HEX
    "/Filter /ASCIIHexDecode "
#else
#ifdef OUT_AS_ASCII85
    "/Filter /ASCII85Decode "
#endif
#endif
    , imgObj, lengthObj);
  out_pdf(doc, doc->linebuf);
  snprintf(doc->linebuf, LINEBUFSIZE,
    "/Width %d /Height %d /BitsPerComponent 8 ",
    doc->xc1 - doc->xc0 + 1, doc->yc1 - doc->yc0 + 1);
  out_pdf(doc, doc->linebuf);

  switch (doc->colorspace)
  {
    case CF_IMAGE_WHITE :
      out_pdf(doc, "/ColorSpace /DeviceGray ");
      out_pdf(doc, "/Decode[0 1] ");
      break;
    case CF_IMAGE_RGB :
      out_pdf(doc, "/ColorSpace /DeviceRGB ");
      out_pdf(doc, "/Decode[0 1 0 1 0 1] ");
      break;
    case CF_IMAGE_CMYK :
      out_pdf(doc, "/ColorSpace /DeviceCMYK ");
      out_pdf(doc, "/Decode[0 1 0 1 0 1 0 1] ");
      break;
  }
  if (((doc->xc1 - doc->xc0 + 1) / doc->xprint) < 100.0)
    out_pdf(doc, "/Interpolate true ");

  out_pdf(doc, ">>\n");
  out_pdf(doc, "stream\n");
  startOffset = doc->currentOffset;

#ifdef OUT_AS_ASCII85
  // out ascii85 needs multiple of 4bytes
  for (y = doc->yc0, out_offset = 0; y <= doc->yc1; y ++)
  {
    cfImageGetRow(doc->img, doc->xc0, y, doc->xc1 - doc->xc0 + 1,
		    doc->row + out_offset);

    out_length = (doc->xc1 - doc->xc0 + 1) * abs(doc->colorspace) + out_offset;
    out_offset = out_length & 3;

    out_ascii85(doc, doc->row, out_length, y == doc->yc1);

    if (out_offset > 0)
      memcpy(doc->row, doc->row + out_length - out_offset, out_offset);
  }
#else
  for (y = doc->yc0; y <= doc->yc1; y ++)
  {
    cfImageGetRow(doc->img, doc->xc0, y, doc->xc1 - doc->xc0 + 1, doc->row);

    out_length = (doc->xc1 - doc->xc0 + 1) * abs(doc->colorspace);

#ifdef OUT_AS_HEX
    out_hex(doc, doc->row, out_length, y == doc->yc1);
#else
    out_bin(doc, doc->row, out_length, y == doc->yc1);
#endif
  }
#endif
  length = doc->currentOffset - startOffset;
  out_pdf(doc, "\nendstream\nendobj\n");

  // out length object
  set_offset(doc, lengthObj);
  snprintf(doc->linebuf, LINEBUFSIZE,
    "%d 0 obj %d endobj\n", lengthObj, length);
  out_pdf(doc, doc->linebuf);
  return (0);
}


//
// 'cfFilterImageToPDF()' - Filter function to convert many common image file
//                          formats into PDF
//

int                                     // O - Error status
cfFilterImageToPDF(int inputfd,         // I - File descriptor input stream
		   int outputfd,        // I - File descriptor output stream
		   int inputseekable,   // I - Is input stream seekable? (unused)
		   cf_filter_data_t *data, // I - Job and printer data
		   void *parameters)    // I - Filter-specific parameters (unused)
{
  imagetopdf_doc_t	doc;		// Document information
  cups_page_header_t h;                // CUPS Raster page header, to
                                        // accommodate results of command
                                        // line and IPP parsing
  int		num_options = 0;	// Number of print options
  cups_option_t	*options = NULL;	// Print options
  const char	*val;			// Option value
  float		zoom;			// Zoom facter
  int		xppi, yppi;		// Pixels-per-inch
  int		hue, sat;		// Hue and saturation adjustment
  int           pdf_printer = 0;
  char		tempfile[1024];		// Name of file to print
  FILE          *fp;			// Input file
  int           fd;			// File descriptor for temp file
  char          buf[BUFSIZ];
  int           bytes;
  int		deviceCopies = 1;
  int		deviceCollate = 0;
  int		deviceReverse = 0;
  int		pl, pr;
  int		normal_landscape = 0;	// Preferred landscape rotation
					// direction of the printer
  int		fillprint = 0;		// print-scaling = fill
  int		cropfit = 0;		// -o crop-to-fit = true
  cf_logfunc_t  log = data->logfunc;
  void          *ld = data->logdata;
  cf_filter_iscanceledfunc_t iscanceled = data->iscanceledfunc;
  void          *icd = data->iscanceleddata;
  ipp_t         *printer_attrs = data->printer_attrs;
  ipp_t         *job_attrs = data->job_attrs;
  ipp_attribute_t *ipp;
  cups_cspace_t cspace = (cups_cspace_t)(-1);
  int 		min_length = __INT32_MAX__,
      		min_width = __INT32_MAX__,
      		max_length = 0,
      		max_width = 0;
  float 	customLeft = 0.0,
        	customBottom = 0.0,
        	customRight = 0.0,
		customTop = 0.0;
  char 		defSize[64];


  //
  // Make sure status messages are not buffered...
  //

  setbuf(stderr, NULL);

  //
  // Initialize data structure
  //

  doc.Flip = 0;
  doc.XPosition = 0;
  doc.YPosition = 0;
  doc.Collate = 0;
  doc.Copies = 1;
  doc.Reverse = 0;
  doc.EvenDuplex = 0;
  doc.objects = NULL;
  doc.currentObjectNo = 0;
  doc.allocatedObjectNum = 0;
  doc.currentOffset = 0;
  doc.pageObjects = NULL;
  doc.gammaval = 1.0;
  doc.brightness = 1.0;
  doc.row = NULL;

  //
  // Open the input data stream specified by the inputfd ...
  //

  if (inputfd >= 0 && inputfd == outputfd)
  {
    int dupfd = dup(outputfd);
    if (dupfd < 0)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterImageToPDF: Unable to duplicate output descriptor.");
      close(inputfd);
      return (1);
    }
    outputfd = dupfd;
  }

  if ((fp = fdopen(inputfd, "r")) == NULL)
  {
    if (!iscanceled || !iscanceled(icd))
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterImageToPDF: Unable to open input data stream.");
    }

    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0)
      close(outputfd);
    return (1);
  }

  //
  // Copy input into temporary file if needed ...
  //

  if (!inputseekable)
  {
    if ((fd = cupsCreateTempFd(NULL, NULL, tempfile, sizeof(tempfile))) < 0)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterImageToPDF: Unable to copy input: %s",
		   strerror(errno));
      fclose(fp);
      if (outputfd >= 0)
        close(outputfd);
      return (1);
    }

    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterImageToPDF: Copying input to temp file \"%s\"",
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
		       "cfFilterImageToPDF: Unable to copy input: %s",
		       strerror(errno));
	  fclose(fp);
	  close(fd);
	  unlink(tempfile);
	  if (outputfd >= 0)
	    close(outputfd);
	  return (1);
	}
	if (written == 0)
	{
	  if (log) log(ld, CF_LOGLEVEL_ERROR,
		       "cfFilterImageToPDF: Short write copying input");
	  fclose(fp);
	  close(fd);
	  unlink(tempfile);
	  if (outputfd >= 0)
	    close(outputfd);
	  return (1);
	}
	ptr += written;
	bytes -= (size_t)written;
      }
    }

    fclose(fp);
    close(fd);

    //
    // Open the temporary file to read it instead of the original input ...
    //

    if ((fp = fopen(tempfile, "r")) == NULL)
    {
      if (!iscanceled || !iscanceled(icd))
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterImageToPDF: Unable to open temporary file.");
      }

      unlink(tempfile);
      if (outputfd >= 0)
        close(outputfd);
      return (1);
    }
  }

  //
  // Open the output data stream specified by the outputfd...
  //

  if (outputfd < 0 || (doc.outputfp = fdopen(outputfd, "w")) == NULL)
  {
    if (!iscanceled || !iscanceled(icd))
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterImageToPDF: Unable to open output data stream.");
    }

    fclose(fp);
    if (outputfd >= 0)
      close(outputfd);
    if (!inputseekable)
      unlink(tempfile);

    return (1);
  }

  //
  // Process options and write the prolog...
  //

  zoom = 1.0;
  xppi = 0;
  yppi = 0;
  hue  = 0;
  sat  = 100;

  doc.title = data->job_title;
  doc.Copies = data->copies;

  //
  // Option list...
  // Also add job-attrs in options list itself.
  //

  num_options = cfJoinJobOptionsAndAttrs(data, num_options, &options);

  //
  // Compute custom margins and min_width and min_length of the page...
  //

  if (printer_attrs != NULL)
  {
    int left, bottom, right, top;
    cfGenerateSizes(printer_attrs, CF_GEN_SIZES_DEFAULT, NULL, &ipp,
		    NULL, NULL, NULL, NULL, NULL, NULL,
		    &min_width, &min_length, &max_width, &max_length,
		    &left, &bottom, &right, &top, defSize, NULL);
    customLeft = left * 72.0 / 2540.0;
    customBottom = bottom * 72.0 / 2540.0;
    customRight = right * 72.0 / 2540.0;
    customTop = top * 72.0 / 2540.0;
    min_width = min_width * 72 / 2540;
    min_length = min_length * 72 / 2540;
  }

  //
  // Process job options...
  //

  // To find the correct output color space, resolution page size, ...
  // and to parse all releveant command line options we run
  // cfRasterPrepareHeader() here and afterwards we simply take the
  // needed parameters from the header.
  cfRasterPrepareHeader(&h, data, CF_FILTER_OUT_FORMAT_CUPS_RASTER,
			CF_FILTER_OUT_FORMAT_CUPS_RASTER, 0, &cspace);
  doc.Color = h.cupsNumColors <= 1 ? 0 : 1;
  doc.Orientation = h.Orientation;
  doc.Duplex = h.Duplex;
  doc.PageWidth = h.cupsPageSize[0] != 0.0 ? h.cupsPageSize[0] :
    (float)h.PageSize[0];
  doc.PageLength = h.cupsPageSize[1] != 0.0 ? h.cupsPageSize[1] :
    (float)h.PageSize[1];
  doc.PageLeft = h.cupsImagingBBox[0] != 0.0 ? h.cupsImagingBBox[0] :
    (float)h.ImagingBoundingBox[0];
  doc.PageBottom = h.cupsImagingBBox[1] != 0.0 ? h.cupsImagingBBox[1] :
    (float)h.ImagingBoundingBox[1];
  doc.PageRight = h.cupsImagingBBox[2] != 0.0 ? h.cupsImagingBBox[2] :
    (float)h.ImagingBoundingBox[2];
  doc.PageTop = h.cupsImagingBBox[3] != 0.0 ? h.cupsImagingBBox[3] :
    (float)h.ImagingBoundingBox[3];
  doc.Flip = h.MirrorPrint ? 1 : 0;
  doc.Collate = h.Collate ? 1 : 0;
  doc.Copies = data->copies;

  if (doc.Copies == 0)
    doc.Copies = 1;

  // Do we need to print the pages in reverse order?
  if ((val = cupsGetOption("OutputOrder", num_options, options)) != NULL ||
      (val = cupsGetOption("output-order", num_options, options)) != NULL ||
      (val = cupsGetOption("page-delivery", num_options, options)) != NULL)
    doc.Reverse = (strcasecmp(val, "Reverse") == 0 ||
		   strncasecmp(val, "reverse-order", 13) == 0);
  else
    doc.Reverse = cfIPPReverseOutput(printer_attrs, job_attrs);

  // adjust to even page when duplex
  if ((val = cupsGetOption("even-duplex", num_options, options)) != 0 &&
      (!strcasecmp(val, "true") || !strcasecmp(val, "on") ||
       !strcasecmp(val, "yes")))
    doc.EvenDuplex = 1;

  // Collate
  if ((val = cupsGetOption("Collate", num_options, options)) != NULL &&
      (!strcasecmp(val, "true") || !strcasecmp(val, "on") ||
       !strcasecmp(val, "yes")))
    doc.Collate = 1;
  else if ((val = cupsGetOption("sheet-collate", num_options, options)) != NULL)
    doc.Collate = (strcasecmp(val, "uncollated") != 0);
  else if (((val = cupsGetOption("multiple-document-handling",
				 num_options, options)) != NULL &&
	    (strcasecmp(val, "separate-documents-collated-copies") == 0 ||
	     strcasecmp(val, "separate-documents-uncollated-copies") == 0 ||
	     strcasecmp(val, "single-document") == 0 ||
	     strcasecmp(val, "single-document-new-sheet") == 0)) ||
	   (val = cfIPPAttrEnumValForPrinter(printer_attrs, job_attrs,
					     "multiple-document-handling")) !=
	   NULL)
    //
    // This IPP attribute is unnecessarily complicated:
    //
    //   single-document, separate-documents-collated-copies,
    //   single-document-new-sheet:
    //      -> collate (true)
    //
    //   separate-documents-uncollated-copies:
    //      -> can be uncollated (false)
    //
    doc.Collate =
      (strcasecmp(val, "separate-documents-uncollated-copies") != 0);

  if ((val = cupsGetOption("gamma", num_options, options)) != NULL)
    doc.gammaval = atoi(val) * 0.001f;

  if ((val = cupsGetOption("brightness", num_options, options)) != NULL)
    doc.brightness = atoi(val) * 0.01f;

  if ((val = cupsGetOption("position", num_options, options)) != NULL)
  {
    if (strcasecmp(val, "center") == 0)
    {
      doc.XPosition = 0;
      doc.YPosition = 0;
    }
    else if (strcasecmp(val, "top") == 0)
    {
      doc.XPosition = 0;
      doc.YPosition = 1;
    }
    else if (strcasecmp(val, "left") == 0)
    {
      doc.XPosition = -1;
      doc.YPosition = 0;
    }
    else if (strcasecmp(val, "right") == 0)
    {
      doc.XPosition = 1;
      doc.YPosition = 0;
    }
    else if (strcasecmp(val, "top-left") == 0)
    {
      doc.XPosition = -1;
      doc.YPosition = 1;
    }
    else if (strcasecmp(val, "top-right") == 0)
    {
      doc.XPosition = 1;
      doc.YPosition = 1;
    }
    else if (strcasecmp(val, "bottom") == 0)
    {
      doc.XPosition = 0;
      doc.YPosition = -1;
    }
    else if (strcasecmp(val, "bottom-left") == 0)
    {
      doc.XPosition = -1;
      doc.YPosition = -1;
    }
    else if (strcasecmp(val, "bottom-right") == 0)
    {
      doc.XPosition = 1;
      doc.YPosition = -1;
    }
  }

  if ((val = cupsGetOption("saturation", num_options, options)) != NULL)
    sat = atoi(val);

  if ((val = cupsGetOption("hue", num_options, options)) != NULL)
    hue = atoi(val);

  if ((val = cupsGetOption("mirror", num_options, options)) != NULL &&
      strcasecmp(val, "True") == 0)
    doc.Flip = 1;

  //
  // Open the input image to print...
  //

  doc.colorspace = doc.Color ? CF_IMAGE_RGB_CMYK : CF_IMAGE_WHITE;

  doc.img = cfImageOpenFP(fp, doc.colorspace, CF_IMAGE_WHITE, sat, hue,
			  NULL);
  if (doc.img != NULL)
  {
    int margin_defined = 0;
    int fidelity = 0;
    int document_large = 0;

    if (doc.PageBottom >= 1.0 || abs(doc.PageTop - doc.PageLength) >= 2.0 ||
	doc.PageLeft >= 1.0 || abs(doc.PageRight - doc.PageWidth) >= 2.0)
      margin_defined = 1;

    if ((val = cupsGetOption("ipp-attribute-fidelity",num_options,options)) !=
	NULL)
    {
      if(!strcasecmp(val, "true") || !strcasecmp(val, "yes") ||
	 !strcasecmp(val, "on"))
	fidelity = 1;
    }

    float w = (float)cfImageGetWidth(doc.img);
    float h = (float)cfImageGetHeight(doc.img);
    float pw = doc.PageRight - doc.PageLeft;
    float ph = doc.PageTop - doc.PageBottom;
    int tempOrientation = (doc.Orientation == 0 ? 0 :    // Default: Auto-rotate
			   (doc.Orientation == 1 ? 4 :   // +90
			    (doc.Orientation == 2 ? 6 :  // -90 or + 270
			     (doc.Orientation == 3 ? 5 : // +-180
			      0))));                     // Invalid: Auto-rotate
    ipp_attribute_t *attr;
    // Direction the printer rotates landscape
    // (landscape-orientation-requested-preferred: 4: 90 or 5: -90)
    if (printer_attrs != NULL &&
	(attr = ippFindAttribute(printer_attrs,
				 "landscape-orientation-requested-preferred",
				 IPP_TAG_ZERO)) != NULL &&
	ippGetInteger(attr, 0) == 5)
      normal_landscape = 5;
    else
      normal_landscape = 4;
    if ((val = cupsGetOption("orientation-requested",
			     num_options, options)) != NULL)
    {
      tempOrientation = atoi(val);
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterImageToPDF: orientation-requested=%d received",
		   tempOrientation);
    }
    else if ((val = cupsGetOption("landscape", num_options, options)) != NULL)
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterImageToPDF: landscape=%s received", val);
      if (!strcasecmp(val, "true") || !strcasecmp(val, "yes") ||
	  !strcasecmp(val, "on") || !strcasecmp(val, "1"))
	tempOrientation = normal_landscape;
      else if (!strcasecmp(val, "false") || !strcasecmp(val, "no") ||
	       !strcasecmp(val, "off") || !strcasecmp(val, "0"))
	tempOrientation = 3;
    }
    else
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterImageToPDF: No orientation or landscape option provided");
    }
    if (tempOrientation == 0)
    {
      if (((pw > ph) && (w < h)) || ((pw < ph) && (w > h)))
	tempOrientation = normal_landscape;
      else
	tempOrientation = 3;
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterImageToPDF: Auto-detected tempOrientation=%d",
		   tempOrientation);
    }
    if (tempOrientation == 4 || tempOrientation == 5)
    {
      int tmp = pw;
      pw = ph;
      ph = tmp;
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterImageToPDF: Landscape requested, swapping page dimensions");
    }
    doc.Orientation = (tempOrientation == 5 ? 3 :
		       (tempOrientation == 6 ? 2 :
			tempOrientation - 3));
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterImageToPDF: Final doc.Orientation=%d (0=portrait, 1=90deg, 2=180deg, 3=270deg)",
		 doc.Orientation);

    if (w * 72.0 / doc.img->xppi > pw || h * 72.0 / doc.img->yppi > ph)
      document_large = 1;

    if ((val = cupsGetOption("print-scaling", num_options, options)) != NULL)
    {
      if (!strcasecmp(val, "auto-fit"))
      {
	if (fidelity || document_large)
	  zoom = 1.0;         // fit method
	else
	  cropfit = 1;        // none method
      }
      else if (!strcasecmp(val, "fill"))
	fillprint = 1;        // fill method
      else if (!strcasecmp(val, "fit"))
	zoom = 1.0;           // fitplot = 1 or fit method
      else if (!strcasecmp(val, "none"))
	cropfit = 1;          // none or crop-to-fit
      else
      {
	if (fidelity || document_large)
	{
	  if (margin_defined)
	    zoom = 1.0;       // fit method
	  else
	    fillprint = 1;    // fill method
	}
	else
	  cropfit = 1;        // none method
      }
    }
    else       // print-scaling is not defined, look for alternate options.
    {
      if ((val = cupsGetOption("ppi", num_options, options)) != NULL)
      {
	sscanf(val, "%d", &xppi);
	yppi = xppi;
	zoom = 0.0;
      }
      else if ((val = cupsGetOption("scaling", num_options, options)) != NULL)
      {
	int scaling = atoi(val);
	if (scaling <= 0 || scaling > 1000)
	{
	  if (log) log(ld, CF_LOGLEVEL_WARN,
		       "cfFilterImageToPDF: Invalid scaling value %d (must be 1-1000), ignoring option",
		       scaling);
	}
	else
	  zoom = scaling * 0.01;
      }
      else if (((val =
		 cupsGetOption("fit-to-page", num_options, options)) != NULL) ||
	       ((val = cupsGetOption("fitplot", num_options, options)) != NULL))
      {
	if (!strcasecmp(val, "yes") || !strcasecmp(val, "on") ||
	    !strcasecmp(val, "true"))
	  zoom = 1.0;
	else
	  zoom = 0.0;
      }
      else if ((val = cupsGetOption("natural-scaling", num_options, options)) !=
	       NULL &&
	       atoi(val) != 0)
      {
	int nat_scale = atoi(val);
	if (nat_scale <= 0 || nat_scale > 1000)
	{
	  if (log) log(ld, CF_LOGLEVEL_WARN,
		       "cfFilterImageToPDF: Invalid natural-scaling value %d (must be 1-1000), ignoring option",
		       nat_scale);
	}
	else
	  zoom = 0.0;
      }
      else if ((val = cupsGetOption("fill", num_options, options)) != NULL)
      {
	if (!strcasecmp(val, "true") || !strcasecmp(val, "yes"))
	  fillprint = 1;
      }
      else if ((val = cupsGetOption("crop-to-fit", num_options, options)) !=
	       NULL)
      {
	if (!strcasecmp(val, "true") || !strcasecmp(val, "yes"))
	  cropfit = 1;
      }
      else
      {
	// No scaling-related settimgs -> Default to print-scaling=auto
	if (fidelity || document_large)
	{
	  if (margin_defined)
	    zoom = 1.0;       // fit method
	  else
	    fillprint = 1;    // fill method
	}
	else
	  cropfit = 1;        // none method
      }
    }

    if (fillprint)
    {
      // Final width and height of cropped image.
      float final_w, final_h;
      if (w * ph / pw <= h)
      {
	final_w = w;
	final_h = w * ph / pw;
      }
      else
      {
	final_w = h * pw / ph;
	final_h = h;
      }
      // posw and posh are position of the cropped image along width and
      // height.
      float posw = (w - final_w) / 2, posh = (h - final_h) / 2;
      posw = (1 + doc.XPosition) * posw;
      posh = (1 - doc.YPosition) * posh;
      cf_image_t *img2 = cfImageCrop(doc.img, posw, posh, final_w, final_h);
      if (!img2)
      {
        if (!inputseekable)
          unlink(tempfile);
        goto out_of_memory;
      }
      cfImageClose(doc.img);
      doc.img = img2;
    }
    else if (cropfit)
    {
      // For cropfit do the math without the unprintable margins to get correct
      // centering
      if (doc.Orientation & 1)
      {
	pw = doc.PageLength;
	ph = doc.PageWidth;
      }
      else
      {
	pw = doc.PageWidth;
	ph = doc.PageLength;
      }
      float final_w = w, final_h = h;
      if (w > pw * doc.img->xppi / 72.0)
	final_w = pw * doc.img->xppi / 72.0;
      if (h > ph * doc.img->yppi / 72.0)
	final_h = ph * doc.img->yppi / 72.0;
      float posw = (w - final_w) / 2, posh = (h - final_h) / 2;
      posw = (1 + doc.XPosition) * posw;
      posh = (1 - doc.YPosition) * posh;
      cf_image_t *img2 = cfImageCrop(doc.img, posw, posh, final_w, final_h);
      if (!img2)
      {
        if (!inputseekable)
          unlink(tempfile);
        goto out_of_memory;
      }
      cfImageClose(doc.img);
      doc.img = img2;
      int pdir = (doc.Orientation >= 2) ? -1 : 1;
      if (doc.Orientation & 1)
      {
	doc.PageBottom = (1 + pdir * doc.XPosition) *
			 (doc.PageLength -
			  final_w * 72.0 / doc.img->xppi) / 2;
	doc.PageTop = doc.PageBottom + final_w * 72.0 / doc.img->xppi;
	doc.PageLeft = (1 + pdir * doc.YPosition) *
		       (doc.PageWidth - final_h * 72.0 / doc.img->yppi) / 2;
	doc.PageRight = doc.PageLeft + final_h * 72.0 / doc.img->yppi;
      }
      else
      {
	doc.PageBottom = (1 + pdir * doc.YPosition) *
			 (doc.PageLength -
			  final_h * 72.0 / doc.img->yppi) / 2;
	doc.PageTop = doc.PageBottom + final_h * 72.0 / doc.img->yppi;
	doc.PageLeft = (1 + pdir * doc.XPosition) *
		       (doc.PageWidth - final_w * 72.0 / doc.img->xppi) / 2;
	doc.PageRight = doc.PageLeft + final_w * 72.0 / doc.img->xppi;
      }
      if (doc.PageBottom < 0) doc.PageBottom = 0;
      if (doc.PageLeft < 0) doc.PageLeft = 0;
    }
  }

  if (!inputseekable)
    unlink(tempfile);

  if (doc.img == NULL)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterImageToPDF: Unable to open image file for printing!");
    fclose(doc.outputfp);
    cupsFreeOptions(num_options, options);
    return (1);
  }

  doc.colorspace = cfImageGetColorSpace(doc.img);

  //
  // Scale as necessary...
  //

  if (zoom == 0.0 && xppi == 0)
  {
    xppi = cfImageGetXPPI(doc.img);
    yppi = cfImageGetYPPI(doc.img);
  }

  if (yppi == 0)
    yppi = xppi;

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterImageToPDF: Before scaling: xppi=%d, yppi=%d, zoom=%.2f",
	       xppi, yppi, zoom);

  if (xppi > 0)
  {
    //
    // Scale the image as neccesary to match the desired pixels-per-inch.
    //

    if (doc.Orientation & 1)
    {
      doc.xprint = (doc.PageTop - doc.PageBottom) / 72.0;
      doc.yprint = (doc.PageRight - doc.PageLeft) / 72.0;
    }
    else
    {
      doc.xprint = (doc.PageRight - doc.PageLeft) / 72.0;
      doc.yprint = (doc.PageTop - doc.PageBottom) / 72.0;
    }

    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterImageToPDF: Before scaling: xprint=%.1f, yprint=%.1f",
		 doc.xprint, doc.yprint);

    doc.xinches = (float)cfImageGetWidth(doc.img) / (float)xppi;
    doc.yinches = (float)cfImageGetHeight(doc.img) / (float)yppi;

    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterImageToPDF: Image size is %.1f x %.1f inches...",
		 doc.xinches, doc.yinches);

    if ((val = cupsGetOption("natural-scaling", num_options, options)) != NULL &&
	atoi(val) != 0)
    {
      int nat_scale = atoi(val);
      if (nat_scale > 0 && nat_scale <= 1000)
      {
	doc.xinches = doc.xinches * nat_scale / 100;
	doc.yinches = doc.yinches * nat_scale / 100;
      }
    }

    if (!fillprint && !cropfit &&
	(((val = cupsGetOption("orientation-requested", num_options, options)) ==
	  NULL) ||
	 atoi(val) == 0) &&
        cupsGetOption("landscape", num_options, options) == NULL)
    {
      //
      // Rotate the image if it will fit landscape but not portrait...
      //

      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterImageToPDF: Auto orientation...");

      if ((doc.xinches > doc.xprint || doc.yinches > doc.yprint) &&
          doc.xinches <= doc.yprint && doc.yinches <= doc.xprint)
      {
	//
	// Rotate the image as needed...
	//

	if (log) log(ld, CF_LOGLEVEL_DEBUG,
		     "cfFilterImageToPDF: Using landscape orientation...");

	doc.Orientation =
	  (doc.Orientation + (normal_landscape == 4 ? 1 : -1)) & 3;
	doc.xsize       = doc.yprint;
	doc.yprint      = doc.xprint;
	doc.xprint      = doc.xsize;
      }
    }
  }
  else
  {
    //
    // Scale percentage of page size...
    //

    doc.xprint = (doc.PageRight - doc.PageLeft) / 72.0;
    doc.yprint = (doc.PageTop - doc.PageBottom) / 72.0;
    doc.aspect = (float)cfImageGetYPPI(doc.img) /
      (float)cfImageGetXPPI(doc.img);

    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterImageToPDF: Before scaling: xprint=%.1f, yprint=%.1f",
		 doc.xprint, doc.yprint);

    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterImageToPDF: cfImageGetXPPI(img) = %d, "
		 "cfImageGetYPPI(img) = %d, aspect = %f",
		 cfImageGetXPPI(doc.img), cfImageGetYPPI(doc.img),
		 doc.aspect);

    doc.xsize = doc.xprint * zoom;
    doc.ysize = doc.xsize * cfImageGetHeight(doc.img) /
      cfImageGetWidth(doc.img) / doc.aspect;

    if (doc.ysize > (doc.yprint * zoom))
    {
      doc.ysize = doc.yprint * zoom;
      doc.xsize = doc.ysize * cfImageGetWidth(doc.img) *
	doc.aspect / cfImageGetHeight(doc.img);
    }

    doc.xsize2 = doc.yprint * zoom;
    doc.ysize2 = doc.xsize2 * cfImageGetHeight(doc.img) /
      cfImageGetWidth(doc.img) / doc.aspect;

    if (doc.ysize2 > (doc.xprint * zoom))
    {
      doc.ysize2 = doc.xprint * zoom;
      doc.xsize2 = doc.ysize2 * cfImageGetWidth(doc.img) *
	doc.aspect / cfImageGetHeight(doc.img);
    }

    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterImageToPDF: Portrait size is %.2f x %.2f inches",
		 doc.xsize, doc.ysize);
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterImageToPDF: Landscape size is %.2f x %.2f inches",
		 doc.xsize2, doc.ysize2);

    if (!fillprint && !cropfit &&
	(((val = cupsGetOption("orientation-requested", num_options, options)) ==
	  NULL) ||
	 atoi(val) == 0) &&
        cupsGetOption("landscape", num_options, options) == NULL)
    {
      //
      // Choose the rotation with the largest area, but prefer
      // portrait if they are equal...
      //

      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterImageToPDF: Auto orientation...");

      if ((doc.xsize * doc.ysize) < (doc.xsize2 * doc.ysize2))
      {
	//
	// Do landscape orientation...
	//

	if (log) log(ld, CF_LOGLEVEL_DEBUG,
		     "cfFilterImageToPDF: Using landscape orientation...");

	doc.Orientation = (normal_landscape == 4 ? 1 : 3);
	doc.xinches     = doc.xsize2;
	doc.yinches     = doc.ysize2;
	doc.xprint      = (doc.PageTop - doc.PageBottom) / 72.0;
	doc.yprint      = (doc.PageRight - doc.PageLeft) / 72.0;
      }
      else
      {
	//
	// Do portrait orientation...
	//

	if (log) log(ld, CF_LOGLEVEL_DEBUG,
		     "cfFilterImageToPDF: Using portrait orientation...");

	doc.Orientation = 0;
	doc.xinches     = doc.xsize;
	doc.yinches     = doc.ysize;
      }
    }
    else if (doc.Orientation & 1)
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterImageToPDF: Using landscape orientation...");

      doc.xinches     = doc.xsize2;
      doc.yinches     = doc.ysize2;
      doc.xprint      = (doc.PageTop - doc.PageBottom) / 72.0;
      doc.yprint      = (doc.PageRight - doc.PageLeft) / 72.0;
    }
    else
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterImageToPDF: Using portrait orientation...");

      doc.xinches     = doc.xsize;
      doc.yinches     = doc.ysize;
      doc.xprint      = (doc.PageRight - doc.PageLeft) / 72.0;
      doc.yprint      = (doc.PageTop - doc.PageBottom) / 72.0;
    }
  }

  //
  // Compute the number of pages to print and the size of the image on each
  // page...
  //

  if (zoom == 1.0)
  {
    // If fitplot is specified, make xpages, ypages 1 forcedly.
    // Because calculation error may be caused and
    // result of ceil function may be larger than 1.
    doc.xpages = doc.ypages = 1;
  }
  else
  {
    if (doc.xprint <= 0.0 || doc.yprint <= 0.0 ||
	doc.xinches <= 0.0 || doc.yinches <= 0.0)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterImageToPDF: Invalid image or print dimensions "
		   "(xinches=%.2f, yinches=%.2f, xprint=%.2f, yprint=%.2f)!",
		   doc.xinches, doc.yinches, doc.xprint, doc.yprint);
      fclose(doc.outputfp);
      cupsFreeOptions(num_options, options);
      return (1);
    }

    double xp = ceil(doc.xinches / doc.xprint);
    double yp = ceil(doc.yinches / doc.yprint);

    if (xp <= 0.0 || yp <= 0.0 || xp > 1000.0 || yp > 1000.0 ||
	isnan(xp) || isnan(yp) || isinf(xp) || isinf(yp))
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterImageToPDF: Page grid dimensions exceed limits (%.0fx%.0f)!",
		   xp, yp);
      fclose(doc.outputfp);
      cupsFreeOptions(num_options, options);
      return (1);
    }

    doc.xpages = (int)xp;
    doc.ypages = (int)yp;
  }

  doc.xprint = doc.xinches / doc.xpages;
  doc.yprint = doc.yinches / doc.ypages;

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterImageToPDF: xpages = %dx%.2fin, ypages = %dx%.2fin",
	       doc.xpages, doc.xprint, doc.ypages, doc.yprint);

  //
  // Update the page size for custom sizes...
  //

  strcpy(defSize, h.cupsPageSizeName);

  if ((strncasecmp(defSize, "Custom", 6)) == 0 ||
      strcasestr(defSize, "_custom_"))
  {
    float	width,		// New width in points
		length;		// New length in points


    //
    // Use the correct width and length for the current orientation...
    //

    if (doc.Orientation & 1)
    {
      width  = doc.yprint * 72.0;
      length = doc.xprint * 72.0;
    }
    else
    {
      width  = doc.xprint * 72.0;
      length = doc.yprint * 72.0;
    }

    //
    // Add margins to page size...
    //

    width += customLeft + customRight;
    length += customTop + customBottom;

    //
    // Enforce minimums...
    //

    if (width < min_width)
      width = min_width;
    if (length < min_length)
      length = min_length;

    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterImageToPDF: Updated custom page size to %.2f x %.2f "
		 "inches...",
		 width / 72.0, length / 72.0);

    //
    // Set the new custom size...
    //

    strcpy(h.cupsPageSizeName, "Custom");

    h.cupsPageSize[0] = width + 0.5;
    h.cupsPageSize[1] = length + 0.5;
    h.PageSize[0]     = width + 0.5;
    h.PageSize[1]     = length + 0.5;

    //
    // Update page variables...
    //

    doc.PageWidth  = width;
    doc.PageLength = length;
    doc.PageLeft = customLeft;
    doc.PageRight = width - customRight;
    doc.PageBottom = customBottom;
    doc.PageTop = length - customTop;
  }

  if (doc.Copies == 1)
  {
    // collate is not needed
    doc.Collate = 0;
  }

  if (!doc.Duplex)
  {
    // evenDuplex is not needed
    doc.EvenDuplex = 0;
  }

  // Check options for caller's instructions about hardware copies/collate
  if ((val = cupsGetOption("hardware-copies",
			   num_options, options)) != NULL)
  {
    if (!strcasecmp(val, "true") || !strcasecmp(val, "on") ||
	!strcasecmp(val, "yes"))
    {
      // Use hardware copies according to the caller's instructions
      deviceCopies = doc.Copies;
      doc.Copies = 1;
    }
  }
  else if (data->final_content_type &&
	   (strcasestr(data->final_content_type, "/pdf") ||
	    strcasestr(data->final_content_type, "/vnd.cups-pdf")))
  {
    // Caller did not tell us whether the printer does Hardware copies
    // or not, so we assume hardware copies on PDF printers, and software
    // copies on other (usually raster) printers or if we do not know the
    // final output format.
    deviceCopies = doc.Copies;
    doc.Copies = 1;
  }

  if (deviceCopies > 1 && doc.Collate)
  {
    if ((val = cupsGetOption("hardware-collate",
			     num_options, options)) != NULL)
    {
      // Use hardware collate according to the caller's instructions
      if (!strcasecmp(val, "true") || !strcasecmp(val, "on") ||
	  !strcasecmp(val, "yes"))
	deviceCollate = 1;
    }
    else
      // Check output format MIME type whether it is
      // of a driverless IPP printer (PDF, Apple Raster, PWG Raster, PCLm).
      // These printers do always hardware collate if they do hardware copies.
      // https://github.com/apple/cups/issues/5433
      deviceCollate = (data->final_content_type &&
		       (strcasestr(data->final_content_type, "/pdf") ||
			strcasestr(data->final_content_type, "/vnd.cups-pdf") ||
			strcasestr(data->final_content_type, "/pwg-raster") ||
			strcasestr(data->final_content_type, "/urf") ||
			strcasestr(data->final_content_type, "/PCLm")));
  }

  cupsFreeOptions(num_options, options);

  if (deviceCopies > 1 && doc.Collate && !deviceCollate)
  {
    // Copying by device , software collate is impossible
    // Enable software copying
    doc.Copies = deviceCopies;
    deviceCopies = 1;
  }
  else if (doc.Collate && deviceCopies == 1 &&
	   (!data->final_content_type ||
	    (!strcasestr(data->final_content_type, "pdf") &&
	     !strcasestr(data->final_content_type, "raster") &&
	     !strcasestr(data->final_content_type, "/urf") &&
	     !strcasestr(data->final_content_type, "/PCLm"))))
  {
    // libppd's pdftops may come next, it makes the collated copies itself
    doc.Copies = 1;
  }

  if (doc.Copies > 1 && deviceCopies == 1 && doc.Duplex)
  {
    // Enable software collate, or same pages are printed in both sides
    doc.Collate = 1;
    if (deviceCollate)
      deviceCollate = 0;
  }

  if (doc.Duplex && doc.Collate && !deviceCollate)
    // Enable evenDuplex or the first page of the second copy may be
    // printed on the back side of the end of the first copy
    doc.EvenDuplex = 1;

  if (doc.Duplex && doc.Reverse && !deviceReverse)
    // Enable evenDuplex or the first page may be empty.
    doc.EvenDuplex = 1;

  // change feature for software
  if (deviceCollate)
    doc.Collate = 0;

  if (deviceReverse)
    doc.Reverse = 0;

  //
  // See if we need to collate, and if so how we need to do it...
  //

  if (doc.xpages == 1 && doc.ypages == 1 &&
      (doc.Collate || deviceCollate) && !doc.EvenDuplex)
  {
    // collate is not needed, disable it
    deviceCollate = 0;
    doc.Collate = 0;
  }

  if (doc.Copies <= 0)
    doc.Copies = 1;

  unsigned long long grid_pages = (unsigned long long)doc.xpages * (unsigned long long)doc.ypages;
  if ((grid_pages % 2) == 0)
  {
    // even pages, disable EvenDuplex
    doc.EvenDuplex = 0;
  }
  else if (doc.EvenDuplex)
  {
    // every copy gets a blank page
    grid_pages ++;
  }

  if (grid_pages > 65535 || (unsigned long long)doc.Copies > 65535 / grid_pages)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterImageToPDF: Total page count (%llu) exceeds limit (65535)!",
		 grid_pages * (unsigned long long)doc.Copies);
    cfImageClose(doc.img);
    fclose(doc.outputfp);
    return (1);
  }

  doc.total_pages = (int)(grid_pages * doc.Copies);

  //
  // Start sending the document with any commands needed...
  //

  if (out_prologue(&doc, doc.total_pages) < 0)
    goto out_of_memory;

  //
  // Output the pages...
  //

  doc.row = malloc(cfImageGetWidth(doc.img) * abs(doc.colorspace) + 3);
  if (!doc.row)
    goto out_of_memory;

  if (log)
  {
    log(ld, CF_LOGLEVEL_DEBUG,
	"cfFilterImageToPDF: XPosition=%d, YPosition=%d, Orientation=%d",
	doc.XPosition, doc.YPosition, doc.Orientation);
    log(ld, CF_LOGLEVEL_DEBUG,
	"cfFilterImageToPDF: xprint=%.2f, yprint=%.2f", doc.xprint, doc.yprint);
    log(ld, CF_LOGLEVEL_DEBUG,
	"cfFilterImageToPDF: PageLeft=%.0f, PageRight=%.0f, PageWidth=%.0f",
	doc.PageLeft, doc.PageRight, doc.PageWidth);
    log(ld, CF_LOGLEVEL_DEBUG,
	"cfFilterImageToPDF: PageBottom=%.0f, PageTop=%.0f, PageLength=%.0f",
	doc.PageBottom, doc.PageTop, doc.PageLength);
  }

  if (doc.Flip)
  {
    pr = doc.PageWidth - doc.PageLeft;
    pl = doc.PageWidth - doc.PageRight;
  }
  else
  {
    pr = doc.PageRight;
    pl = doc.PageLeft;
  }

  switch (doc.Orientation)
  {
    default :
	switch (doc.XPosition)
	{
	  case -1 :
	      doc.left = pl;
	      break;
	  default :
              doc.left = (pr + pl - doc.xprint * 72) / 2;
	      break;
	  case 1 :
	      doc.left = pr - doc.xprint * 72;
	      break;
	}

	switch (doc.YPosition)
	{
	  case -1 :
	      doc.top = doc.PageBottom;
	      break;
	  default :
	      doc.top = (doc.PageTop + doc.PageBottom - doc.yprint * 72) / 2;
	      break;
	  case 1 :
	      doc.top = doc.PageTop - doc.yprint * 72;;
	      break;
	}
	break;

    case 1 :
	switch (doc.XPosition)
	{
	  case -1 :
              doc.left = doc.PageBottom;
	      break;
	  default :
              doc.left = (doc.PageTop + doc.PageBottom - doc.xprint * 72) / 2;
	      break;
	  case 1 :
              doc.left = doc.PageTop - doc.xprint * 72;
	      break;
	}

	switch (doc.YPosition)
	{
	  case -1 :
	      doc.top = pl;
	      break;
	  default :
	      doc.top = (pr + pl - doc.yprint * 72) / 2;
	      break;
	  case 1 :
	      doc.top = pr - doc.yprint * 72;;
	      break;
	}
	break;

    case 2 :
	switch (doc.XPosition)
	{
	  case -1 :
              doc.left = pr - doc.xprint * 72;
	      break;
	  default :
              doc.left = (pr + pl - doc.xprint * 72) / 2;
	      break;
	  case 1 :
              doc.left = pl;
	      break;
	}

	switch (doc.YPosition)
	{
	  case -1 :
	      doc.top = doc.PageTop - doc.yprint * 72;
	      break;
	  default :
	      doc.top = (doc.PageTop + doc.PageBottom - doc.yprint * 72) / 2;
	      break;
	  case 1 :
	      doc.top = doc.PageBottom;
	      break;
	}
	break;

    case 3 :
	switch (doc.XPosition)
	{
	  case -1 :
              doc.left = doc.PageTop - doc.xprint * 72;
	      break;
	  default :
              doc.left = (doc.PageTop + doc.PageBottom - doc.xprint * 72) / 2;
	      break;
	  case 1 :
              doc.left = doc.PageBottom;
	      break;
	}

	switch (doc.YPosition)
	{
	  case -1 :
	      doc.top = pr - doc.yprint * 72;;
	      break;
	  default :
	      doc.top = (pr + pl - doc.yprint * 72) / 2;
	      break;
	  case 1 :
	      doc.top = pl;
	      break;
	}
	break;
  }

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterImageToPDF: left=%.2f, top=%.2f", doc.left, doc.top);

  if (doc.Collate)
  {
    int *contentsObjs;
    int *imgObjs;

    if ((contentsObjs = malloc(sizeof(int) * doc.xpages * doc.ypages)) == NULL)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterImageToPDF: Can't allocate contentsObjs");
      goto out_of_memory;
    }
    if ((imgObjs = malloc(sizeof(int) * doc.xpages * doc.ypages)) == NULL)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterImageToPDF: Can't allocate imgObjs");
      goto out_of_memory;
    }
    for (doc.xpage = 0; doc.xpage < doc.xpages; doc.xpage ++)
      for (doc.ypage = 0; doc.ypage < doc.ypages; doc.ypage ++)
      {
	int imgObj;
	int contentsObj;

	if (iscanceled && iscanceled(icd))
	{
	  if (log) log(ld, CF_LOGLEVEL_DEBUG,
		       "cfFilterImageToPDF: Job canceled");
	  goto canceled;
	}

	if ((contentsObj = contentsObjs[doc.ypages * doc.xpage + doc.ypage] =
	     new_obj(&doc)) < 0)
	  goto out_of_memory;
	if ((imgObj = imgObjs[doc.ypages * doc.xpage + doc.ypage] =
	     new_obj(&doc)) < 0)
	  goto out_of_memory;

	// out contents object
	if (out_page_contents(&doc, contentsObj) < 0)
	  goto out_of_memory;

	// out image object
	if (out_image(&doc, imgObj) < 0)
	  goto out_of_memory;
      }
    for (doc.page = 0; doc.Copies > 0; doc.Copies --)
    {
      for (doc.xpage = 0; doc.xpage < doc.xpages; doc.xpage ++)
	for (doc.ypage = 0; doc.ypage < doc.ypages; doc.ypage ++, doc.page ++)
	{
	  if (iscanceled && iscanceled(icd))
	  {
	    if (log) log(ld, CF_LOGLEVEL_DEBUG,
			 "cfFilterImageToPDF: Job canceled");
	    goto canceled;
	  }

	  if (doc.page >= doc.total_pages)
	    goto out_of_memory;

	  // out Page Object
	  if (out_page_object(&doc, doc.pageObjects[doc.page],
			      contentsObjs[doc.ypages * doc.xpage + doc.ypage],
			      imgObjs[doc.ypages * doc.xpage + doc.ypage]) < 0)
	    goto out_of_memory;
	  if (pdf_printer && log)
	    log(ld, CF_LOGLEVEL_CONTROL,
		"PAGE: %d %d\n", doc.page + 1, 1);
	}
      if (doc.EvenDuplex)
      {
	if (doc.page >= doc.total_pages)
	  goto out_of_memory;

	// out empty page
	if (out_page_object(&doc, doc.pageObjects[doc.page], -1, -1) < 0)
	  goto out_of_memory;
	if (pdf_printer && log)
	  log(ld, CF_LOGLEVEL_CONTROL,
	      "PAGE: %d %d\n", doc.page + 1, 1);
	doc.page ++;
      }
    }
    free(contentsObjs);
    free(imgObjs);
  }
  else
  {
    for (doc.page = 0, doc.xpage = 0; doc.xpage < doc.xpages; doc.xpage ++)
      for (doc.ypage = 0; doc.ypage < doc.ypages; doc.ypage ++)
      {
	int imgObj;
	int contentsObj;
	int p;

	if (iscanceled && iscanceled(icd))
	{
	  if (log) log(ld, CF_LOGLEVEL_DEBUG,
		       "cfFilterImageToPDF: Job canceled");
	  goto canceled;
	}

	if ((imgObj = new_obj(&doc)) < 0)
	  goto out_of_memory;
	if ((contentsObj = new_obj(&doc)) < 0)
	  goto out_of_memory;

	// out contents object
	if (out_page_contents(&doc, contentsObj) < 0)
	  goto out_of_memory;

	// out image object
	if (out_image(&doc, imgObj) < 0)
	  goto out_of_memory;

	for (p = 0; p < doc.Copies; p ++, doc.page ++)
	{
	  if (iscanceled && iscanceled(icd))
	  {
	    if (log) log(ld, CF_LOGLEVEL_DEBUG,
			 "cfFilterImageToPDF: Job canceled");
	    goto canceled;
	  }

	  if (doc.page >= doc.total_pages)
	    goto out_of_memory;

	  // out Page Object
	  if (out_page_object(&doc, doc.pageObjects[doc.page], contentsObj,
			      imgObj) < 0)
	    goto out_of_memory;
	  if (pdf_printer && log)
	    log(ld, CF_LOGLEVEL_CONTROL,
		"PAGE: %d %d\n", doc.page + 1, 1);
	}
      }
    if (doc.EvenDuplex)
    {
      // out empty pages
      int p;

      for (p = 0; p < doc.Copies; p++, doc.page++)
      {
	if (iscanceled && iscanceled(icd))
	{
	  if (log) log(ld, CF_LOGLEVEL_DEBUG,
		       "cfFilterImageToPDF: Job canceled");
	  goto canceled;
	}

	if (doc.page >= doc.total_pages)
	  goto out_of_memory;

	if (out_page_object(&doc, doc.pageObjects[doc.page], -1, -1) < 0)
	  goto out_of_memory;
	if (pdf_printer && log)
	  log(ld, CF_LOGLEVEL_CONTROL,
	      "PAGE: %d %d\n", doc.page + 1, 1);
      }
    }
  }

 canceled:
  out_xref(&doc);
  out_trailer(&doc);
  free_all_obj(&doc);

  //
  // Close files...
  //

  cfImageClose(doc.img);
  free(doc.row);
  free(doc.pageObjects);
  fclose(doc.outputfp);
  return (0);

 out_of_memory:

  if (log) log(ld, CF_LOGLEVEL_ERROR,
	       "cfFilterImageToPDF: Cannot allocate any more memory.");
  free_all_obj(&doc);
  cfImageClose(doc.img);
  free(doc.row);
  free(doc.pageObjects);
  fclose(doc.outputfp);
  return (2);
}


#ifdef OUT_AS_HEX
//
// 'out_hex()' - Print binary data as a series of hexadecimal numbers.
//

static void
out_hex(imagetopdf_doc_t *doc,
	cf_ib_t   *data,		// I - Data to print
	int       length,		// I - Number of bytes to print
	int       last_line)		// I - Last line of raster data?
{
  static int	col = 0;		// Current column
  static char	*hex = "0123456789ABCDEF";
					// Hex digits


  while (length > 0)
  {
    //
    // Put the hex chars out to the file; note that we don't use printf()
    // for speed reasons...
    //

    putc_pdf(doc, hex[*data >> 4]);
    putc_pdf(doc, hex[*data & 15]);

    data ++;
    length --;

    col += 2;
    if (col > 78)
    {
      putc_pdf(doc, '\n');
      col = 0;
    }
  }

  if (last_line && col)
  {
    putc_pdf(doc, '\n');
    col = 0;
  }
}
#else


#ifdef OUT_AS_ASCII85
//
// 'out_ascii85()' - Print binary data as a series of base-85 numbers.
//

static void
out_ascii85(imagetopdf_doc_t *doc,
	    cf_ib_t   *data,		// I - Data to print
	    int       length,		// I - Number of bytes to print
	    int       last_line)	// I - Last line of raster data?
{
  unsigned	b;			// Binary data word
  unsigned char	c[6];			// ASCII85 encoded chars
  static int	col = 0;		// Current column


  c[5] = '\0'; // end mark
  while (length > 3)
  {
    b = (((((data[0] << 8) | data[1]) << 8) | data[2]) << 8) | data[3];

    if (b == 0)
    {
      putc_pdf(doc, 'z');
      col ++;
    }
    else
    {
      c[4] = (b % 85) + '!';
      b /= 85;
      c[3] = (b % 85) + '!';
      b /= 85;
      c[2] = (b % 85) + '!';
      b /= 85;
      c[1] = (b % 85) + '!';
      b /= 85;
      c[0] = b + '!';

      out_pdf(doc, c);
      col += 5;
    }

    data += 4;
    length -= 4;

    if (col >= 75)
    {
      putc_pdf(doc, '\n');
      col = 0;
    }
  }

  if (last_line)
  {
    if (length > 0)
    {
      memset(data + length, 0, 4 - length);
      b = (((((data[0] << 8) | data[1]) << 8) | data[2]) << 8) | data[3];

      c[4] = (b % 85) + '!';
      b /= 85;
      c[3] = (b % 85) + '!';
      b /= 85;
      c[2] = (b % 85) + '!';
      b /= 85;
      c[1] = (b % 85) + '!';
      b /= 85;
      c[0] = b + '!';

      c[length + 1] = '\0';
      out_pdf(doc, c);
    }

    out_pdf(doc, "~>");
    col = 0;
  }
}
#else


//
// 'out_bin()' - Print binary data as binary.
//

static void
out_bin(imagetopdf_doc_t *doc,
	cf_ib_t   *data,		// I - Data to print
	int       length,		// I - Number of bytes to print
	int       last_line)		// I - Last line of raster data?
{
  while (length > 0)
  {
    putc_pdf(doc, *data);
    data ++;
    length --;
  }

  if (last_line)
  {
    putc_pdf(doc, '\n');
  }
}
#endif
#endif
