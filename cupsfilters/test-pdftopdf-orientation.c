//
// Regression check: "orientation-requested" and "landscape" must turn the
// output pages with /Rotate, like libcupsfilters 2.1.x did:
// orientation-requested 4, 5, 6 and landscape give /Rotate 270, 90, 180
// and 270.
//
// Usage:
//
//   test-pdftopdf-orientation rotate OUTPUT.pdf
//       Print the /Rotate value of the first page of pdftopdf's OUTPUT.pdf
//       (0 when there is none).
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pdfio.h>


//
// 'main()' - Print the /Rotate value of the first output page.
//

int					// O - Exit status
main(int  argc,				// I - Number of command-line args
     char *argv[])			// I - Command-line arguments
{
  pdfio_file_t	*pdf;			// Output file
  pdfio_dict_t	*dict;			// Page dictionary


  if (argc != 3 || strcmp(argv[1], "rotate"))
  {
    fprintf(stderr, "Usage: %s rotate OUTPUT.pdf\n", argv[0]);
    return (1);
  }

  if ((pdf = pdfioFileOpen(argv[2], NULL, NULL, NULL, NULL)) == NULL)
  {
    fprintf(stderr, "pdftopdf output could not be opened\n");
    return (1);
  }

  dict = pdfioObjGetDict(pdfioFileGetPage(pdf, 0));
  printf("%d\n", (int)pdfioDictGetNumber(dict, "Rotate"));

  pdfioFileClose(pdf);

  return (0);
}
