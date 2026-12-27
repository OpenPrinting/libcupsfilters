//
// Copyright 2012 Canonical Ltd.
// Copyright 2013 ALT Linux, Andrew V. Stepanov <stanv@altlinux.com>
// Copyright 2018 Sahil Arora <sahilarora.535@gmail.com>
// Copyright 2024-2026 Uddhav Phatak <uddhavphatak@gmail.com>
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//


#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <cups/cups.h>
#include <cupsfilters/libcups2-private.h>

#include "pdf.h"
#include "pdf-private.h"

#include <pdfio.h>
#include <pdfio-content.h>

//
// Useful reference:
//
// http://www.gnupdf.org/Indirect_Object
// http://www.gnupdf.org/Introduction_to_PDF
// http://blog.idrsolutions.com/2011/05/understanding-the-pdf-file-format-%E2%80%93-pdf-xref-tables-explained
// http://labs.appligent.com/pdfblog/pdf-hello-world/
// https://github.com/OpenPrinting/cups-filters/pull/25
//

//
// 'make_real_box()' - Return a PDFio rect object of real values for a box.
//

static pdfio_rect_t         // O - PDFioObjectHandle for a rect
make_real_box(float values[4])  // I - Dimensions of the box in a float array
{
  pdfio_rect_t rect;

  rect.x1 = values[0];
  rect.y1 = values[1];
  rect.x2 = values[2];
  rect.y2 = values[3];

  return rect;
}

//
// '_cfPDFCreatePage()' - Create a page without changing the colors of the job.
//
// PDFio 1.6.0 and newer add calibrated default color spaces to every page.
// Keep the device color spaces, unless the input page has its own defaults.
//

pdfio_stream_t *			// O - Contents stream
_cfPDFCreatePage(pdfio_file_t *pdf,	// I - Output PDF file
		 pdfio_dict_t *dict)	// I - Page dictionary
{
  static const char * const names[][2] =	// Default and device color spaces
  {
    { "DefaultCMYK", "DeviceCMYK" },
    { "DefaultGray", "DeviceGray" },
    { "DefaultRGB",  "DeviceRGB" }
  };
  pdfio_dict_t	*res,			// Resources dictionary
		*cs;			// ColorSpace dictionary
  size_t	i;			// Looping var

  if ((res = pdfioDictGetDict(dict, "Resources")) == NULL)
  {
    res = pdfioDictCreate(pdf);
    pdfioDictSetDict(dict, "Resources", res);
  }

  if ((cs = pdfioDictGetDict(res, "ColorSpace")) == NULL)
  {
    cs = pdfioDictCreate(pdf);
    pdfioDictSetDict(res, "ColorSpace", cs);
  }

  for (i = 0; i < sizeof(names) / sizeof(names[0]); i ++)
  {
    if (pdfioDictGetType(cs, names[i][0]) == PDFIO_VALTYPE_NONE)
      pdfioDictSetName(cs, names[i][0], names[i][1]);
  }

  return (pdfioFileCreatePage(pdf, dict));
}

//
// 'cfPDFLoadTemplate()' - Load an existing PDF file using PDFio.
//

cf_pdf_t*					  // O - Pointer to cf_pdf_t struct
cfPDFLoadTemplate(const char *filename) 	// I - Filename of the PDF file
{
  if (!filename || !filename[0])
    return (NULL);

  // open pdf file from filename
  pdfio_file_t *pdf = pdfioFileOpen(filename, NULL, NULL, NULL, NULL);

  if (!pdf) 
    return NULL;

  // get number of pages, if it isn't 1; its invalid PDF file
  if (pdfioFileGetNumPages(pdf) != 1) 
  {
    pdfioFileClose(pdf);
    return NULL;
  }

  return (cf_pdf_t *)pdf;
}

//
// 'cf_pdf_write_cb()' - helper which writes the PDF file to a FILE*
//
// @private@
//

ssize_t                                 // O - Number of bytes written
cf_pdf_write_cb(void *context,          // I - Output FILE context
            const void *buffer,         // I - Data buffer
            size_t bytes)               // I - Number of bytes to write
{
  return (ssize_t)fwrite(buffer, 1, bytes, (FILE *)context);
}

//
// 'cfCopyPDFdoc()' - Copy the PDF file to another using PDFio, as PDFio doesn't 
// 		                explicitly support file modification. 
// 		                Thus we will copy contents into new streams and modify there.
//

cf_pdf_t*                             // O - Pointer to cf_pdf_t struct
cfCopyPDFdoc(cf_pdf_t *input_doc,     // I - Pointer to input PDF file
	     FILE *output_file,                 // I - Pointer to output PDF file
	     iterate_data_t *iterate_helper)      // I - PDF iteration helper data 
{
  cf_pdf_t *pdf = (cf_pdf_t*)pdfioFileCreateOutput(cf_pdf_write_cb, output_file,
		 			    pdfioFileGetVersion((pdfio_file_t *)input_doc), 					       NULL, NULL, NULL, NULL);
  iterate_helper->pdf = pdf;
  pdfio_dict_t *input_page_dict = pdfioObjGetDict(pdfioFileGetPage((pdfio_file_t*)input_doc, 0));
  iterate_helper->page_dict = pdfioDictCopy((pdfio_file_t *)iterate_helper->pdf, input_page_dict);

  return pdf;
}

//
// 'cfPDFFree()' - Free pointer used by PDF object
//

void
cfPDFFree(cf_pdf_t *pdf) 	// I - pointer to the cf_pdf_t struct to free
{
  if (pdf) 
  {
    pdfioFileClose((pdfio_file_t *)pdf);
  }
}

//
// 'cfPDFPages()' - Count number of pages in file using PDFio.
//

int 					  // O - Number of pages or -1 on error
cfPDFPages(const char *filename) 	// I - Filename of PDF
{
  pdfio_file_t *pdf = pdfioFileOpen(filename, NULL, NULL, NULL, NULL);

  if (!pdf) 
  {
    return -1;
  }

  int pages = pdfioFileGetNumPages(pdf);
  pdfioFileClose(pdf);
  return pages;
}

//
// 'cfPDFPagesFP()' - Count number of pages in file using PDFio.
//

int 				  // O - Number of pages or -1 on error
cfPDFPagesFP(FILE *file) 	// I - File pointer of PDF
{
  // Convert the FILE to a temporary file, as PDFio doesn't open PDF without path
  char temp_filename[1024];
  int temp_fd = cupsCreateTempFd(NULL, NULL, temp_filename,
				 sizeof(temp_filename));

  if (temp_fd == -1) 
  {
    fprintf(stderr, "cfPDFPagesFP: Could not create temporary file: %s\n",
	    strerror(errno));
    return (-1);
  }

  FILE *temp_fp = fdopen(temp_fd, "wb+");
  if (!temp_fp) 
  {
    fprintf(stderr, "fdopen: Could not open temporary file stream\n");
    close(temp_fd);
    unlink(temp_filename); 
    return 1;
  }

  // Copy contents from input stream to temporary file
  char buffer[8192];
  size_t bytes_read;
  while ((bytes_read = fread(buffer, 1, sizeof(buffer), file)) > 0) 
  {
    if (fwrite(buffer, 1, bytes_read, temp_fp) != bytes_read)
    {
      fprintf(stderr, "fwrite: Could not write temporary file\n");
      fclose(temp_fp);
      unlink(temp_filename);
      return (-1);
    }
  }

  // call fflush(temp_fp) to flush the stdio buffer;
  // otherwise pdfioFileOpen() may not see the complete contents of temp_filename because
  // some data may still be buffered and not yet written to the file.
  if (fflush(temp_fp) != 0)
  {
    fprintf(stderr, "fflush: Could not write temporary file\n");
    fclose(temp_fp);
    unlink(temp_filename);
    return (-1);
  }

  // Open the temp file with pdfio
  pdfio_file_t *pdf = pdfioFileOpen(temp_filename, NULL, NULL, NULL, NULL);

  if (!pdf)
  {
    fclose(temp_fp);
    unlink(temp_filename);
    return -1;
  }

  int pages = pdfioFileGetNumPages(pdf);

  // Cleanup
  fclose(temp_fp);
  unlink(temp_filename);
  pdfioFileClose(pdf);
  return pages;
}

//
// 'cfPDFPrependStream()' - Prepend a stream to the contents of a specified
//                          page in PDF file.
//

int 						  // O - 0 on success, 1 on error
cfPDFPrependStream(cf_pdf_t *pdf,		// I - Pointer to PDF file
	       	   unsigned page_num, 		// I - page number to prepend to
		   const char *buf, 		// I - Buffer containing stream data
		   size_t len) 			// I - Length of Buffer
{
  // This is used to place content "underneath" existing page content, typically
  // for adding backgrounds or forms
	
  if(pdfioFileGetNumPages((pdfio_file_t *)pdf)==0)
    return 1;

  // Get the target page object
  pdfio_obj_t *page = pdfioFileGetPage((pdfio_file_t *)pdf, page_num - 1);
  pdfio_dict_t *pageDict = pdfioObjGetDict(page);

  // Open the existing content stream of the page
  pdfio_stream_t *existing_stream = pdfioPageOpenStream(page, 0, true);
  if (!existing_stream) 
    return 1;

  // Create a new stream object to hold the content we want to prepend
  pdfio_obj_t *new_stream_obj = pdfioFileCreateObj((pdfio_file_t *)pdf, pageDict);
  if (!new_stream_obj) 
  {
    pdfioStreamClose(existing_stream);
    return 1;
  }

  // Write the new buffer (buf) into the new stream
  pdfio_stream_t *new_stream = pdfioObjCreateStream(new_stream_obj, PDFIO_FILTER_FLATE);
  if (!new_stream) 
  {
    pdfioStreamClose(existing_stream);
    return 1;
  }

  pdfioStreamWrite(new_stream, buf, len);
  pdfioStreamClose(new_stream);

  // Create a combined stream on the page to merge new + existing
  // NOTE :  This logic does overwriting/appending to the page content stream,
  // 	     be cautious while making changes
  pdfio_stream_t *combined_stream = pdfioObjCreateStream(page, PDFIO_FILTER_FLATE);
  if (!combined_stream) 
  {
    pdfioStreamClose(existing_stream);
    return 1;
  }

  // Copy existing stream content to the combined stream
  char buffer[1024];
  size_t read_len;
  while ((read_len = pdfioStreamRead(existing_stream, buffer, sizeof(buffer))) > 0) 
    pdfioStreamWrite(combined_stream, buffer, read_len);

  pdfioStreamClose(existing_stream);
  pdfioStreamClose(combined_stream);

  return 0; 
}

//
// 'cfPDFPrependStream1()' - Replacement API for the original above.
// 			                     Prepend a stream to the contents of a specified
//                           page in PDF file.
//

int 						  // O - 0 on success, 1 on error
cfPDFPrependStream1(cf_pdf_t *pdf,		// I - Pointer to PDF file
		    iterate_data_t *iterate_helper,   // I - PDF iteration helper data
		    unsigned page_num, 		// I - page number to prepend to
		    const char *buf, 		// I - Buffer containing stream data
		    size_t len) 		// I - Length of Buffer
{
  pdfio_stream_t *st;
  ssize_t bytes;
  char          buffer[65536];
  // This is used to place content "underneath" existing page content, typically
  // for adding backgrounds or forms
	
  if(pdfioFileGetNumPages((pdfio_file_t *)pdf)==0)
    return 1;

  // Get the existing page object
  pdfio_obj_t *page = pdfioFileGetPage((pdfio_file_t *)pdf, page_num - 1);

  // Create the new pdf page stream
  pdfio_stream_t *new_stream = _cfPDFCreatePage((pdfio_file_t*)iterate_helper->pdf, iterate_helper->page_dict);

  pdfioStreamWrite(new_stream, buf, len);

  for (size_t i = 0, count = pdfioPageGetNumStreams(page); i < count; i ++)
  {
    fprintf(stderr, "DEBUG: Opening content stream %u/%u...\n", (unsigned)i + 1, (unsigned)count);

    if ((st = pdfioPageOpenStream(page, i, true)) != NULL)
    {
      fprintf(stderr, "DEBUG: Opened stream %u\n", (unsigned)i + 1);

      // Separate this stream from the previous content so tokens at the
      // boundary don't merge (e.g. "Q" + "Q" -> "QQ", Issue #293)...
      pdfioStreamPuts(new_stream, "\n");

      while ((bytes = pdfioStreamRead(st, buffer, sizeof(buffer))) > 0)
      {
        pdfioStreamWrite(new_stream, buffer, (size_t)bytes);
      }

      pdfioStreamClose(st);
    }
  }

  pdfioStreamClose(new_stream);

  return 0; 
}
//
// 'cfPDFAddType1Font()' - Add the specified type1 font face to the specified
//                         page in a PDF document.
//

int 					  // O - 0 on success , 1 on error
cfPDFAddType1Font(cf_pdf_t *pdf, 	// I - Pointer to PDF object
		  unsigned page_num, 	// I - Page number to add font to
		  const char *name) 	// I - Name of the font
{
  pdfio_obj_t *page = pdfioFileGetPage((pdfio_file_t *)pdf, page_num-1);
  pdfio_dict_t *pageDict = pdfioObjGetDict(page);
  if (!page) 
    return 1; 

  // Locate or create the Resources dictionary
  pdfio_dict_t *resources = pdfioDictGetDict(pageDict, "Resources");
  if (!resources) 
  {
    resources = pdfioDictCreate((pdfio_file_t *)pdf);
    pdfioDictSetDict(pageDict, "Resources", resources);
  }

  // Locate or create the Font dictionary within Resources
  pdfio_dict_t *fonts = pdfioDictGetDict(resources, "Font");
  if (!fonts) 
  {
    fonts = pdfioDictCreate((pdfio_file_t *)pdf);
    pdfioDictSetDict(resources, "Font", fonts);
  }

  // Create the specific Font dictionary for this Type1 font
  pdfio_dict_t *font = pdfioDictCreate((pdfio_file_t *)pdf);
  if (!font) 
    return 1; 

  pdfioDictSetName(font, "Type", "Font");
  pdfioDictSetName(font, "Subtype", "Type1");
  char basefont[256];
  snprintf(basefont, sizeof(basefont), "/%s", name);
  pdfioDictSetName(font, "BaseFont", basefont);

  // Register the font under the name "bannertopdf-font"
  // Note: This fixed key name implies only one such font can be added per page via this function.
  pdfioDictSetDict(fonts, "bannertopdf-font", font);

  return 0;
}

//
// 'cfPDFAddType1Font1()' - Replacement to the API just above
// 			                    Add the specified type1 font face to the specified
//                          page in a PDF document.
//

int 					  // O - 0 on success , 1 on error
cfPDFAddType1Font1(cf_pdf_t *pdf, 	// I - Pointer to PDF object
		   iterate_data_t *iterate_helper,  // I/O - PDF iteration helper data
		   unsigned page_num, 	// I - Page number to add font to
		   const char *name) 	// I - Name of the font
{
  pdfio_dict_t *fonts;
  pdfio_dict_t *pageDict = iterate_helper->page_dict;
  pdfio_valtype_t resources_type;
  if (!pageDict) 
    return 1; 

  // Locate or create the Resources dictionary
  pdfio_dict_t *resources;
  resources_type = pdfioDictGetType(pageDict, "Resources");
  if (resources_type == PDFIO_VALTYPE_INDIRECT)
  {
    pdfio_obj_t *resources_obj = pdfioDictGetObj(pageDict, "Resources");

    if (!resources_obj ||
	(resources = pdfioDictCopy((pdfio_file_t *)iterate_helper->pdf,
				   pdfioObjGetDict(resources_obj))) == NULL ||
	!pdfioDictSetDict(pageDict, "Resources", resources))
      return 1;
  }
  else if (resources_type == PDFIO_VALTYPE_DICT)
    resources = pdfioDictGetDict(pageDict, "Resources");
  else
  {
    resources = pdfioDictCreate((pdfio_file_t *)iterate_helper->pdf);
    if (!resources || !pdfioDictSetDict(pageDict, "Resources", resources))
      return 1;
  }

  // Locate or create the Font dictionary within Resources
  pdfio_valtype_t fonts_type = pdfioDictGetType(resources, "Font");
  if (fonts_type == PDFIO_VALTYPE_INDIRECT) 
    fonts = pdfioDictCopy((pdfio_file_t*)iterate_helper->pdf, pdfioObjGetDict(pdfioDictGetObj(resources, "Font")));
  else if(fonts_type == PDFIO_VALTYPE_DICT) 
    fonts = pdfioDictCopy((pdfio_file_t*)iterate_helper->pdf, pdfioDictGetDict(resources, "Font"));
  else
    fonts = pdfioDictCreate((pdfio_file_t *)iterate_helper->pdf);

  // Create the specific Font dictionary for this Type1 font
  pdfio_dict_t *new_font = pdfioDictCreate((pdfio_file_t *)iterate_helper->pdf);
  if (!new_font) 
    return 1; 

  pdfioDictSetName(new_font, "Type", "Font");
  pdfioDictSetName(new_font, "Subtype", "Type1");
  pdfioDictSetName(new_font, "BaseFont", name);

  // Register the font under the name "bannertopdf-font"
  // Note: This fixed key name implies only one such font can be added per page via this function.
  if(pdfioDictSetDict(fonts, "bannertopdf-font", new_font))

  pdfioDictSetDict(resources, "Font", fonts);
  return 0;
}

//
// 'dict_lookup_rect()' - Lookup for an array of rectangle dimensions in a PDFio
//                        dictionary object. If it is found, store the values in
//                        an array and return true, else return false.
//

static bool				 // O - true if found, false otherwise
dict_lookup_rect(pdfio_obj_t *object,  // I - PDF dictionary object
                 const char *key,      // I - Key to lookup
                 float rect[4],        // O - Array to store values if key is found
                 bool inheritable)     // I - Whether to look for inheritable values
{

  if (!object)
    return false;

  pdfio_dict_t *dict = pdfioObjGetDict(object);
  if(!dict)
    return false;

  pdfio_array_t *array = pdfioDictGetArray(dict, key);
  if (!array || pdfioArrayGetSize(array) != 4)
    return false;

  for (int i = 0; i < 4; i++)
  {
    pdfio_valtype_t type = pdfioArrayGetType(array, i);
    if (type != PDFIO_VALTYPE_NUMBER) 
      return false;

    rect[i] = (float)pdfioArrayGetNumber(array, i);
  }

  return true;
}
	
static bool				 // O - true if found, false otherwise
dict_lookup_rect1(pdfio_dict_t *dict,  // I - PDF dictionary object
                 const char *key,      // I - Key to lookup
                 float rect[4],        // O - Array to store values if key is found
                 bool inheritable)     // I - Whether to look for inheritable values
{
  if(!dict)
    return false;

  pdfio_array_t *array = pdfioDictGetArray(dict, key);
  if (!array || pdfioArrayGetSize(array) != 4)
    return false;

  for (int i = 0; i < 4; i++)
  {
    pdfio_valtype_t type = pdfioArrayGetType(array, i);
    if (type != PDFIO_VALTYPE_NUMBER) 
      return false;

    rect[i] = (float)pdfioArrayGetNumber(array, i);
  }

  return true;
}

//
// 'fit_rect()' - Update the scale of the page using old media box dimensions
//                and new media box dimensions.
//

static void
fit_rect(float oldrect[4],  // I - Old media box
         float newrect[4],  // I - New media box
         float *scale)      // I - Pointer to scale which needs to be updated
{
  float oldwidth = oldrect[2] - oldrect[0];
  float oldheight = oldrect[3] - oldrect[1];
  float newwidth = newrect[2] - newrect[0];
  float newheight = newrect[3] - newrect[1];

  *scale = newwidth / oldwidth;
  if (oldheight * (*scale) > newheight)
    *scale = newheight / oldheight;
}

//
// 'cfPDFResizePage()' - Resize page in a PDF with the given dimensions.
//

int 					// O - 0 if success, 1 if error
cfPDFResizePage(cf_pdf_t *pdf,       // I - Pointer to PDFio file object
                unsigned page_num,   // I - Page number (1-based index)
                float width,         // I - New width of the page
                float length,        // I - New length of the page
                float *scale)        // O - Scale of the page to be updated
{
  pdfio_obj_t *page = pdfioFileGetPage((pdfio_file_t *)pdf, page_num - 1);
  if (!page)
  {
    return 1; 
  }

  float new_mediabox[4] = {0.0, 0.0, width, length};
  float old_mediabox[4];
  pdfio_rect_t media_box;

  // Get original dimensions to calculate scale
  if (!dict_lookup_rect(page, "MediaBox", old_mediabox, true))
    return (1);
  
  fit_rect(old_mediabox, new_mediabox, scale);
  media_box = make_real_box(new_mediabox);
  
  // Set the new boxes
  pdfio_dict_t *pageDict = pdfioObjGetDict(page);
  if (pageDict)
  {
    pdfioDictSetRect(pageDict, "MediaBox", &media_box);
    pdfioDictSetRect(pageDict, "CropBox", &media_box);
    pdfioDictSetRect(pageDict, "TrimBox", &media_box);
    pdfioDictSetRect(pageDict, "BleedBox", &media_box);
    pdfioDictSetRect(pageDict, "ArtBox", &media_box);
  }

  return 0; 
}

//
// 'cfPDFResizePage1()' -  Replacement to original API above 
// 			   Resize page in a PDF with the given dimensions.
//

int 					// O - 0 if success, 1 if error
cfPDFResizePage1(cf_pdf_t *pdf,       // I - Pointer to PDFio file object
		 iterate_data_t *iterate_helper,	 // I - pdf helper
                 unsigned page_num,   // I - Page number (1-based index)
                 float width,         // I - New width of the page
                 float length,        // I - New length of the page
                 float *scale)        // O - Scale of the page to be updated
{
  pdfio_dict_t *pageDict = iterate_helper->page_dict;
  if (!pageDict)
  {
    return 1; 
  }

  float new_mediabox[4] = {0.0, 0.0, width, length};
  float old_mediabox[4];
  pdfio_rect_t media_box;

  // Get original dimensions to calculate scale
  if (!dict_lookup_rect1(pageDict, "MediaBox", old_mediabox, true))
    return (1);
  
  fit_rect(old_mediabox, new_mediabox, scale);
  media_box = make_real_box(new_mediabox);
  
  // Set the new boxes
  if (pageDict)
  {
    pdfioDictSetRect(pageDict, "MediaBox", &media_box);
    pdfioDictSetRect(pageDict, "CropBox", &media_box);
    pdfioDictSetRect(pageDict, "TrimBox", &media_box);
    pdfioDictSetRect(pageDict, "BleedBox", &media_box);
    pdfioDictSetRect(pageDict, "ArtBox", &media_box);
  }

  return 0; 
}

//
// 'cfPDFDuplicatePage()' - Duplicate a specified pdf page in a PDF
//

int 					  // O - 0 if success, 1 if error
cfPDFDuplicatePage(cf_pdf_t *pdf, 	// I - pointer to PDF file
		   unsigned page_num,	// I - page number
		   unsigned count) 	// I - number of copies to make
{
  if (!pdf || page_num == 0)
    return (1);

  pdfio_obj_t *page = pdfioFileGetPage((pdfio_file_t *)pdf, page_num - 1);

  if (!page)
    return (1);

  for (unsigned i = 0; i < count; ++i)
  {
    if (!pdfioPageCopy((pdfio_file_t *)pdf, page))
      return (1);
  }

  return (0);
}

//
// 'cfPDFWrite()' - Write the contents of PDF object to an already open FILE*.
//

void 
cfPDFWrite(cf_pdf_t *pdf,   // I - Pointer to PDF object
	   FILE *file)            // I - Output FILE
{
  // PDFio doesn't work this way.
}

//
// 'cfPDFFillForm()' - Fill recognized fields with information
//

int                             // O - 0 on sucess, 1 on failure
cfPDFFillForm(cf_pdf_t *doc,    // I - PDF document 
  cf_opt_t *opt)                // I - PDF form options
{
  // TODO: PDFio does not directly support form filling.
  return 1;
}
