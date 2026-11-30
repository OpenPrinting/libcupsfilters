//
// Checker for test-pdftopdf-number-up.sh: read back the PDF that
// cfFilterPDFToPDF() produced and check its page count.  Every page is
// loaded to make sure the output is a usable PDF.  With a third argument
// the cell positions on the first page are checked, too.
//
// Copyright © 2026 by OpenPrinting
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <pdfio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


//
// 'rank()' - Count the distinct values in "v" that come before "v[i]".
//

static int				// O - Rank of v[i]
rank(const double *v,			// I - Values
     size_t       n,			// I - Number of values
     size_t       i,			// I - Value to rank
     double       dir)			// I - 1 for ascending, -1 for descending
{
  size_t	j, k;			// Looping vars
  int		r = 0;			// Rank


  for (j = 0; j < n; j ++)
  {
    if ((v[i] - v[j]) * dir < 1.0)
      continue;

    for (k = 0; k < j; k ++)
      if (v[k] > v[j] - 1.0 && v[k] < v[j] + 1.0)
        break;

    if (k == j)
      r ++;
  }

  return (r);
}


//
// 'check_layout()' - Check where the cells of the first page are.
//
// Each cell starts with "q" and its clip rectangle at the top level of the
// content stream.  The result lists "column,row" for each input page, with
// row 0 at the top.
//

static int				// O - 0 on success, 1 on failure
check_layout(pdfio_file_t *pdf,		// I - Output PDF
             const char   *expected)	// I - Expected cell positions
{
  pdfio_stream_t *st;			// Content stream
  char		tok[6][1024],		// Last tokens
		*cur,			// Current token
		got[256] = "";		// Cell positions found
  size_t	t,			// Token number
		n = 0,			// Number of cells
		i;			// Looping var
  int		depth = 0;		// Graphics state depth
  double	x[16] = { 0.0 },	// Cell positions
		y[16] = { 0.0 };


  if ((st = pdfioPageOpenStream(pdfioFileGetPage(pdf, 0), 0, true)) == NULL)
  {
    fputs("Unable to open the first page.\n", stderr);
    return (1);
  }

  for (t = 0; n < 16 && pdfioStreamGetToken(st, cur = tok[t % 6], sizeof(tok[0])); t ++)
  {
    if (!strcmp(cur, "q"))
    {
      depth ++;
    }
    else if (!strcmp(cur, "Q"))
    {
      depth --;
    }
    else if (!strcmp(cur, "re") && depth == 1 && t >= 5 && !strcmp(tok[(t - 5) % 6], "q"))
    {
      x[n] = atof(tok[(t - 4) % 6]);
      y[n] = atof(tok[(t - 3) % 6]);
      n ++;
    }
  }

  pdfioStreamClose(st);

  for (i = 0; i < n; i ++)
    snprintf(got + strlen(got), sizeof(got) - strlen(got), "%s%d,%d", i ? " " : "", rank(x, n, i, 1.0), rank(y, n, i, -1.0));

  if (strcmp(got, expected))
  {
    fprintf(stderr, "Expected cells \"%s\", got \"%s\".\n", expected, got);
    return (1);
  }

  return (0);
}

//
// 'main()' - Check the number of pages.
//

int					// O - 0 on success, 1 on failure
main(int  argc,				// I - Number of command-line arguments
     char *argv[])			// I - Command-line arguments
{
  pdfio_file_t	*pdf;			// Output PDF from pdftopdf
  pdfio_obj_t	*page;			// Current page
  pdfio_stream_t *st;			// Content stream
  size_t	i,			// Looping var
		expected;		// Expected number of pages


  if (argc != 3 && argc != 4)
  {
    fputs("Usage: test-pdftopdf-number-up OUTPUT.pdf PAGES [CELLS]\n", stderr);
    return (1);
  }

  expected = (size_t)strtoul(argv[2], NULL, 10);

  if ((pdf = pdfioFileOpen(argv[1], NULL, NULL, NULL, NULL)) == NULL)
  {
    fprintf(stderr, "Unable to open \"%s\".\n", argv[1]);
    return (1);
  }

  if (pdfioFileGetNumPages(pdf) != expected)
  {
    fprintf(stderr, "Expected %u output pages, got %u.\n", (unsigned)expected, (unsigned)pdfioFileGetNumPages(pdf));
    return (1);
  }

  for (i = 0; i < expected; i ++)
  {
    if ((page = pdfioFileGetPage(pdf, i)) == NULL || !pdfioObjGetDict(page) ||
        (st = pdfioPageOpenStream(page, 0, true)) == NULL)
    {
      fprintf(stderr, "Unable to load page %u.\n", (unsigned)i + 1);
      return (1);
    }

    pdfioStreamClose(st);
  }

  if (argc == 4 && check_layout(pdf, argv[3]))
    return (1);

  pdfioFileClose(pdf);

  return (0);
}
