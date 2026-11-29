//
// Checker for test-pdftopdf-requested-pagesize.sh: read back the PDF that
// cfFilterPDFToPDF() produced and check the size of its first page.
//
// Copyright © 2026 by OpenPrinting
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <pdfio.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>


//
// 'main()' - Check the page size.
//

int					// O - 0 on success, 1 on failure
main(int  argc,				// I - Number of command-line arguments
     char *argv[])			// I - Command-line arguments
{
  pdfio_file_t	*pdf;			// Output PDF from pdftopdf
  pdfio_obj_t	*page;			// First page
  pdfio_rect_t	box;			// Page MediaBox
  double	width,			// Expected width in points
		height;			// Expected height in points


  if (argc != 4)
  {
    fputs("Usage: test-pdftopdf-requested-pagesize OUTPUT.pdf WIDTH HEIGHT\n", stderr);
    return (1);
  }

  width  = strtod(argv[2], NULL);
  height = strtod(argv[3], NULL);

  if ((pdf = pdfioFileOpen(argv[1], NULL, NULL, NULL, NULL)) == NULL)
  {
    fprintf(stderr, "Unable to open \"%s\".\n", argv[1]);
    return (1);
  }

  if ((page = pdfioFileGetPage(pdf, 0)) == NULL ||
      !pdfioDictGetRect(pdfioObjGetDict(page), "MediaBox", &box))
  {
    fputs("Unable to read the MediaBox of page 1.\n", stderr);
    pdfioFileClose(pdf);
    return (1);
  }

  pdfioFileClose(pdf);

  if (fabs(box.x2 - box.x1 - width) > 1.0 || fabs(box.y2 - box.y1 - height) > 1.0)
  {
    fprintf(stderr, "Page is %gx%gpt, expected %gx%gpt.\n", box.x2 - box.x1, box.y2 - box.y1, width, height);
    return (1);
  }

  return (0);
}
