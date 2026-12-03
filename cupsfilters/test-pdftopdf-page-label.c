//
// Regression check: pdftopdf must print the "page-label" option, after the
// CUPS server's CLASSIFICATION, at the top and bottom of each input page,
// like libcupsfilters 2.1.x did.
//
// Usage:
//
//   test-pdftopdf-page-label check OUTPUT.pdf LABEL PAGES LABELS
//       Check that OUTPUT.pdf has PAGES pages, and that its page content
//       shows the string "(LABEL)" LABELS times in total.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pdfio.h>


//
// 'main()' - Check pdftopdf's output.
//

int					// O - Exit status
main(int  argc,				// I - Number of command-line args
     char *argv[])			// I - Command-line arguments
{
  pdfio_file_t	*pdf;			// Output file
  size_t	i, j,			// Looping vars
		num_pages;		// Number of pages
  int		labels = 0;		// Number of labels found
  char		needle[256];		// "(LABEL)"


  if (argc != 6 || strcmp(argv[1], "check"))
  {
    fprintf(stderr, "Usage: %s check OUTPUT.pdf LABEL PAGES LABELS\n", argv[0]);
    return (1);
  }

  snprintf(needle, sizeof(needle), "(%s)", argv[3]);

  if ((pdf = pdfioFileOpen(argv[2], NULL, NULL, NULL, NULL)) == NULL)
  {
    fprintf(stderr, "pdftopdf output could not be opened\n");
    return (1);
  }

  num_pages = pdfioFileGetNumPages(pdf);

  for (i = 0; i < num_pages; i ++)
  {
    pdfio_obj_t	*page = pdfioFileGetPage(pdf, i);
					// Output page
    char	buffer[65536];		// Page content
    size_t	len = 0;		// Length of content
    ssize_t	bytes;			// Bytes read
    char	*ptr;			// Pointer into content

    for (j = 0; j < pdfioPageGetNumStreams(page); j ++)
    {
      pdfio_stream_t *st = pdfioPageOpenStream(page, j, true);

      if (!st)
        continue;

      while (len < sizeof(buffer) - 1 &&
             (bytes = pdfioStreamRead(st, buffer + len, sizeof(buffer) - 1 - len)) > 0)
        len += (size_t)bytes;

      pdfioStreamClose(st);
    }

    buffer[len] = '\0';

    for (ptr = buffer; (ptr = strstr(ptr, needle)) != NULL; ptr += strlen(needle))
      labels ++;
  }

  pdfioFileClose(pdf);

  if (num_pages != (size_t)atoi(argv[4]) || labels != atoi(argv[5]))
  {
    fprintf(stderr, "pdftopdf output has %u pages and %d labels, expected %s and %s\n",
            (unsigned)num_pages, labels, argv[4], argv[5]);
    return (1);
  }

  return (0);
}
