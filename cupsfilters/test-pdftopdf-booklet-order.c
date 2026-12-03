//
// Regression check: booklet page order must match libcupsfilters 2.1.x.
//
// "booklet=shuffle-only" puts each signature in the order last, first,
// second, second to last, ... and "booklet=on" puts those pages 2-up on
// each sheet.  "booklet-signature" is a number of pages, a multiple of 4.
//
// pdftopdf copies the content of each input page into the output page, so
// the "Page N" strings in an output page are its input pages in cell order.
//
// Usage:
//
//   test-pdftopdf-booklet-order order OUTPUT.pdf
//       Print the input pages on each output page, e.g. "8,1 2,7 6,3 4,5".
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pdfio.h>


//
// 'print_order()' - Print the input pages found on each output page.
//

static int				// O - Exit status
print_order(const char *filename)	// I - pdftopdf output
{
  pdfio_file_t	*pdf;			// Output file
  size_t	i, j,			// Looping vars
		num_pages;		// Number of pages


  if ((pdf = pdfioFileOpen(filename, NULL, NULL, NULL, NULL)) == NULL)
  {
    fprintf(stderr, "pdftopdf output could not be opened\n");
    return (1);
  }

  num_pages = pdfioFileGetNumPages(pdf);

  for (i = 0; i < num_pages; i ++)
  {
    pdfio_obj_t	*page = pdfioFileGetPage(pdf, i);
					// Output page
    size_t	num_streams = pdfioPageGetNumStreams(page);
					// Number of content streams
    const char	*sep = "";		// Separator between pages
    char	buffer[65536];		// Page content
    size_t	len = 0;		// Length of content
    ssize_t	bytes;			// Bytes read
    char	*ptr;			// Pointer into content

    for (j = 0; j < num_streams; j ++)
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

    printf("%s", i ? " " : "");
    for (ptr = buffer; (ptr = strstr(ptr, "(Page ")) != NULL; ptr += 6)
    {
      printf("%s%d", sep, atoi(ptr + 6));
      sep = ",";
    }
  }

  putchar('\n');
  pdfioFileClose(pdf);

  return (0);
}


//
// 'main()' - Print the page order of pdftopdf's output.
//

int					// O - Exit status
main(int  argc,				// I - Number of command-line args
     char *argv[])			// I - Command-line arguments
{
  if (argc == 3 && !strcmp(argv[1], "order"))
    return (print_order(argv[2]));

  fprintf(stderr, "Usage: %s order OUTPUT.pdf\n", argv[0]);
  return (1);
}
