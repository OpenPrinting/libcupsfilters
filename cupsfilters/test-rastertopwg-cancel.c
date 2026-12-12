//
// Regression test: cfFilterRasterToPWG() must stop when the job gets
// canceled, also when no log function is set, and must not fail on
// truncated input in any other way than by returning an error.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <config.h>
#include <cupsfilters/filter.h>
#include <cupsfilters/libcups2-private.h>
#include <cups/raster.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>


#define WIDTH	16			// Page width in pixels
#define HEIGHT	16			// Page height in pixels


//
// 'canceled()' - Report the job as canceled.
//

static int				// O - 1 = canceled
canceled(void *data)			// I - Unused
{
  (void)data;

  return (1);
}


//
// 'quiet()' - Log function which logs nothing.
//

static void
quiet(void             *data,		// I - Unused
      cf_loglevel_t    level,		// I - Unused
      const char       *message,	// I - Unused
      ...)
{
  (void)data;
  (void)level;
  (void)message;
}


//
// 'write_input()' - Write a CUPS Raster file with two pages, the last
//                   one containing only LINES of its HEIGHT lines.
//

static int				// O - 0 on success
write_input(const char *filename,	// I - File name
            unsigned   lines)		// I - Lines on the last page
{
  int			fd;		// File descriptor
  cups_raster_t		*ras;		// Raster stream
  cups_page_header_t	header;		// Page header
  unsigned char		line[WIDTH];	// One line of pixels
  unsigned		page,		// Current page
			y;		// Current line


  if ((fd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
    return (1);

  if ((ras = cupsRasterOpen(fd, CUPS_RASTER_WRITE)) == NULL)
  {
    close(fd);
    return (1);
  }

  memset(&header, 0, sizeof(header));
  header.HWResolution[0]     = 72;
  header.HWResolution[1]     = 72;
  header.PageSize[0]         = WIDTH;
  header.PageSize[1]         = HEIGHT;
  header.ImagingBoundingBox[2] = WIDTH;
  header.ImagingBoundingBox[3] = HEIGHT;
  header.cupsPageSize[0]     = WIDTH;
  header.cupsPageSize[1]     = HEIGHT;
  header.cupsImagingBBox[2]  = WIDTH;
  header.cupsImagingBBox[3]  = HEIGHT;
  header.cupsWidth           = WIDTH;
  header.cupsHeight          = HEIGHT;
  header.cupsBitsPerColor    = 8;
  header.cupsBitsPerPixel    = 8;
  header.cupsBytesPerLine    = WIDTH;
  header.cupsColorOrder      = CUPS_ORDER_CHUNKED;
  header.cupsColorSpace      = CUPS_CSPACE_SW;
  header.cupsNumColors       = 1;

  memset(line, 128, sizeof(line));

  for (page = 1; page <= 2; page ++)
  {
    cupsRasterWriteHeader(ras, &header);
    for (y = 0; y < (page == 2 ? lines : HEIGHT); y ++)
      cupsRasterWritePixels(ras, line, sizeof(line));
  }

  cupsRasterClose(ras);
  close(fd);

  return (0);
}


//
// 'run_filter()' - Run cfFilterRasterToPWG() on INPUT, return its exit
//                  status, and count the pages of its output.
//

static int				// O - Exit status of the filter
run_filter(const char *input,		// I - Input file
           const char *output,		// I - Output file
           int        cancel,		// I - Cancel the job?
           int        logging,		// I - Set a log function?
           int        *pages)		// O - Pages in the output
{
  cf_filter_data_t	data;		// Filter data
  int			infd,		// Input file
			outfd;		// Output file
  int			ret;		// Exit status
  cups_raster_t		*ras;		// Output raster stream
  cups_page_header_t	header;		// Output page header
  unsigned char		*line;		// Output line
  unsigned		y;		// Current line


  *pages = -1;

  memset(&data, 0, sizeof(data));
  data.content_type       = (char *)"application/vnd.cups-raster";
  data.final_content_type = (char *)"image/pwg-raster";
  data.logfunc            = logging ? quiet : NULL;
  data.iscanceledfunc     = cancel ? canceled : NULL;

  if ((infd = open(input, O_RDONLY)) < 0 ||
      (outfd = open(output, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
    return (-1);

  ret = cfFilterRasterToPWG(infd, outfd, 0, &data, NULL);

  if ((infd = open(output, O_RDONLY)) < 0)
    return (-1);

  ras    = cupsRasterOpen(infd, CUPS_RASTER_READ);
  *pages = 0;
  while (cupsRasterReadHeader(ras, &header))
  {
    (*pages) ++;
    if ((line = malloc(header.cupsBytesPerLine)) == NULL)
      break;
    for (y = 0; y < header.cupsHeight; y ++)
      if (cupsRasterReadPixels(ras, line, header.cupsBytesPerLine) == 0)
        break;
    free(line);
  }
  cupsRasterClose(ras);
  close(infd);

  return (ret);
}


//
// 'main()' - Run the tests.
//

int					// O - Exit status
main(void)
{
  char		dir[] = "/tmp/test-rastertopwg-XXXXXX",
		input[1024],		// Input file
		output[1024];		// Output file
  int		ret,			// Exit status of the filter
		pages,			// Pages in the output
		status,			// Exit status of the child
		failed = 0;		// Any test failed?
  pid_t		pid;			// Child process


  if (!mkdtemp(dir))
  {
    perror("mkdtemp");
    return (1);
  }

  snprintf(input, sizeof(input), "%s/in.ras", dir);
  snprintf(output, sizeof(output), "%s/out.ras", dir);

  //
  // Complete input, not canceled: both pages get converted...
  //

  if (write_input(input, HEIGHT))
  {
    puts("FAIL: unable to write test input");
    return (1);
  }

  ret = run_filter(input, output, 0, 1, &pages);
  if (ret != 0 || pages != 2)
  {
    printf("FAIL: plain job: returned %d with %d pages, expected 0 with 2\n",
	   ret, pages);
    failed = 1;
  }
  else
    puts("PASS: plain job");

  //
  // Canceled job: nothing gets converted...
  //

  ret = run_filter(input, output, 1, 1, &pages);
  if (pages != 0)
  {
    printf("FAIL: canceled job: %d pages converted, expected 0\n", pages);
    failed = 1;
  }
  else
    puts("PASS: canceled job");

  //
  // Canceled job without log function: must not crash...
  //

  if ((pid = fork()) == 0)
  {
    run_filter(input, output, 1, 0, &pages);
    _exit(0);
  }
  else if (pid < 0 || waitpid(pid, &status, 0) != pid)
  {
    perror("fork");
    failed = 1;
  }
  else if (!WIFEXITED(status) || WEXITSTATUS(status))
  {
    printf("FAIL: canceled job without log function: filter crashed "
	   "(status %d)\n", status);
    failed = 1;
  }
  else
    puts("PASS: canceled job without log function");

  //
  // Truncated input: error, only the complete first page converted...
  //

  if (write_input(input, HEIGHT / 2))
  {
    puts("FAIL: unable to write test input");
    return (1);
  }

  ret = run_filter(input, output, 0, 1, &pages);
  if (ret != 1)
  {
    printf("FAIL: truncated input: returned %d, expected 1\n", ret);
    failed = 1;
  }
  else
    puts("PASS: truncated input");

  unlink(input);
  unlink(output);
  rmdir(dir);

  return (failed);
}
