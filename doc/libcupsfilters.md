---
title: libcupsfilters Programming Manual
author: OpenPrinting
copyright: Copyright © 2020-2026 by OpenPrinting. All Rights Reserved.
version: 2.2.1
...

> Please [file issues on GitHub](https://github.com/openprinting/libcupsfilters/issues)
> to provide feedback on this document.


# Introduction

libcupsfilters provides the data format conversion functions used by
printing software such as CUPS, cups-filters, and Printer Applications.
Each conversion, for example from PDF to PWG Raster, is available as a
*filter function* which reads a print job from one file descriptor and
writes the converted data to another.  The library also provides
helpers for raster headers, images, color management, IPP printer
attributes, and IEEE-1284 device IDs.

Filter functions do not depend on the CUPS scheduler.  All information
about the job and the printer is passed in a single data structure, so
the same function can be called from a classic CUPS filter executable,
from a Printer Application, or from any other program.


## Guidelines

The libcupsfilters API is a C API.  Public functions use the `cf`
prefix, for example [`cfFilterPDFToPDF`](@@), and public types use the
`cf_` prefix, for example [`cf_filter_data_t`](@@).  Names starting with
an underscore (`_cf`) are private and must not be used by applications.

Filter functions return 0 on success and a non-zero value on error.
Errors and progress messages are reported through the logging function
supplied by the caller.  Some filter functions, such as
[`cfFilterPDFToPDF`](@@), also write a few messages directly to the
standard error output.


## Terms Used in This Document

A *Filter Function* is a function with the [`cf_filter_function_t`](@@)
signature that converts print data from one format to another.

A *Filter Chain* is a list of filter functions which are run one after
the other, the output of each one feeding the input of the next one.

*Job Attributes* are the IPP attributes and options of a print job, such
as "media", "sides", or "print-color-mode".

*Printer Attributes* are the IPP attributes describing the capabilities
of a printer, as returned by a Get-Printer-Attributes request.

*Raster* is page data in the form of pixels.  libcupsfilters supports
CUPS Raster, PWG Raster, Apple Raster, and PCLm.


## Compiling Programs That Use the libcupsfilters API

The libcupsfilters library can be used from any C or C++ program.  The
following simple program reads a PDF file from the standard input, runs
it through the [`cfFilterPDFToPDF`](@@) filter function, and writes the
result to the standard output.  Log messages go to the standard error
output through [`cfCUPSLogFunc`](@@):

```c
#include <string.h>
#include <cupsfilters/filter.h>

int main(void)
{
  cf_filter_data_t data;

  memset(&data, 0, sizeof(data));
  data.copies             = 1;
  data.content_type       = "application/pdf";
  data.final_content_type = "application/vnd.cups-pdf";
  data.logfunc            = cfCUPSLogFunc;

  return (cfFilterPDFToPDF(0, 1, 0, &data, NULL));
}
```


### Compiling with GCC

From the command-line, create a file called `simple.c` using your favorite
editor, copy the example to this file, and save.  Then run the following
command to compile it with GCC and run it:

    gcc -o simple `pkg-config --cflags libcupsfilters` simple.c `pkg-config --libs libcupsfilters`
    ./simple <input.pdf >output.pdf

The `pkg-config` command provides the compiler flags
(`pkg-config --cflags libcupsfilters`) and libraries
(`pkg-config --libs libcupsfilters`) needed for the local system.
Programs which also call CUPS API functions directly, like the later
examples in this guide, must link against libcups too:

    gcc -o program `pkg-config --cflags libcupsfilters cups` program.c `pkg-config --libs libcupsfilters cups`


# Filter Functions

A filter function converts print data from one format to another.  All
filter functions in libcupsfilters use the same [`cf_filter_function_t`](@@)
signature:

```c
typedef int (*cf_filter_function_t)(int inputfd, int outputfd,
                                    int inputseekable,
                                    cf_filter_data_t *data,
                                    void *parameters);
```

The `inputfd` argument is the file descriptor to read the job data from
and `outputfd` is the file descriptor to write the converted data to.
The `inputseekable` argument is 1 if the input can be read more than
once (for example a regular file) and 0 if it cannot (for example a
pipe).  The `data` argument points to the job and printer information
described below, and `parameters` points to optional settings which are
specific to each filter function, or `NULL` if there are none.

The filter function returns 0 on success and a non-zero value on error.
Most filter functions close `inputfd` and `outputfd` when they are
done, but not all of them do: [`cfFilterPDFToPDF`](@@), for example,
leaves both open on success.  A caller which owns the file descriptors
should close them itself after the filter function returns, or run the
filter function with [`cfFilterChain`](@@) or [`cfFilterPOpen`](@@).

The following filter functions are available:

| Function | Converts |
| --- | --- |
| [`cfFilterBannerToPDF`](@@) | Banner/test page templates to PDF |
| [`cfFilterGhostscript`](@@) | PDF or PostScript to PDF, PCLm, PostScript, PCL-XL, or raster |
| [`cfFilterImageToPDF`](@@) | Images to PDF |
| [`cfFilterImageToRaster`](@@) | Images to CUPS, PWG, or Apple Raster |
| [`cfFilterMuPDFToPWG`](@@) | PDF to raster using MuPDF |
| [`cfFilterPCLmToRaster`](@@) | PCLm to raster |
| [`cfFilterPDFToPDF`](@@) | PDF to PDF with page selection, N-up, scaling, and copies |
| [`cfFilterPDFToRaster`](@@) | PDF to raster |
| [`cfFilterPWGToPDF`](@@) | PWG or Apple Raster to PDF or PCLm |
| [`cfFilterPWGToRaster`](@@) | PWG, Apple, or CUPS Raster to another raster format |
| [`cfFilterRasterToPWG`](@@) | CUPS Raster to PWG or Apple Raster |
| [`cfFilterTextToPDF`](@@) | Plain text to PDF |
| [`cfFilterTextToText`](@@) | Plain text to plain text for text-only printers |

Some filter functions do not convert data themselves but run other
filter functions or programs: [`cfFilterChain`](@@),
[`cfFilterUniversal`](@@), [`cfFilterExternal`](@@), and
[`cfFilterTee`](@@).


## The Filter Data Structure

The [`cf_filter_data_t`](@@) structure holds everything a filter
function needs to know about the job and the printer.  The same
structure is passed to all filter functions of a job.  Clear it with
`memset` before use so that unused fields are 0 or `NULL`.  The most
important fields are:

- `content_type`: The MIME type of the input data, for example
  "application/pdf".
- `final_content_type`: The MIME type the printer needs, for example
  "image/pwg-raster".  Many filter functions use this field to select
  their output format.
- `job_attrs` and `options`/`num_options`: The job attributes, as IPP
  attributes or as name/value pairs.
- `printer_attrs`: The printer capabilities, in the form returned by a
  Get-Printer-Attributes request.
- `copies`: The number of copies, or 1 if the filters should not
  create copies.
- `logfunc`/`logdata`: The logging function and its data.
- `iscanceledfunc`/`iscanceleddata`: The cancellation function and its
  data.

The `printer` field is used to find the printer's ICC profile through
colord (see "Color Management" below), so set it when color management is
wanted.  The `job_id`, `job_user`, and `job_title` fields are used for
log messages and banner pages, and some filter functions write them
into the output document.


## Logging

Filter functions report their messages by calling the
`logfunc` function of the filter data with a log level from
[`cf_loglevel_t`](@@):

```c
typedef void (*cf_logfunc_t)(void *data, cf_loglevel_t level,
                             const char *message, ...);
```

The `data` argument is the `logdata` field of the filter data and
`message` is a `printf`-style format string.  Set `logfunc` to `NULL` to
suppress all messages.

The [`cfCUPSLogFunc`](@@) function writes the messages to the standard
error output with "DEBUG:", "INFO:", "WARN:", and "ERROR:" prefixes,
like a CUPS filter.  A Printer Application usually supplies its own
function, for example one that forwards the messages to its logging
system:

```c
static void
my_log(void          *data,
       cf_loglevel_t level,
       const char    *message,
       ...)
{
  va_list ap;

  if (level == CF_LOGLEVEL_DEBUG)
    return;

  va_start(ap, message);
  vfprintf(stderr, message, ap);
  va_end(ap);
  putc('\n', stderr);
}

...

data.logfunc = my_log;
data.logdata = NULL;
```


## Canceling a Job

Many filter functions check whether the job has been canceled, usually
between pages, by calling the `iscanceledfunc` function of the filter
data:

```c
typedef int (*cf_filter_iscanceledfunc_t)(void *data);
```

The function receives the `iscanceleddata` field and returns 1 when the
job is canceled.  The filter function then stops and returns.  Set
`iscanceledfunc` to `NULL` if the job cannot be canceled.  Not every
filter function checks it, [`cfFilterPDFToPDF`](@@) for example runs
until it is done.

The [`cfCUPSIsCanceledFunc`](@@) function expects a pointer to an `int`
variable which is set to a non-zero value to cancel the job, for example
from a signal handler:

```c
static int job_canceled = 0;

static void
cancel_job(int sig)
{
  (void)sig;

  job_canceled = 1;
}

...

struct sigaction action;

memset(&action, 0, sizeof(action));
sigemptyset(&action.sa_mask);
action.sa_handler = cancel_job;
sigaction(SIGTERM, &action, NULL);

data.iscanceledfunc = cfCUPSIsCanceledFunc;
data.iscanceleddata = &job_canceled;
```

Install the signal handler with `sigaction` and without the
`SA_RESTART` flag.  Some filter functions, such as
[`cfFilterGhostscript`](@@) while it waits for Ghostscript, only notice
the cancellation when a system call they are waiting in is interrupted
by the signal, and with `SA_RESTART`, which the `signal` function sets
on most systems, the system call is resumed instead.


## Running a Chain of Filter Functions

The [`cfFilterChain`](@@) filter function runs several filter functions
one after the other, each one reading the output of the previous one.
Its `parameters` argument is a CUPS array of
[`cf_filter_filter_in_chain_t`](@@) entries, each holding a filter
function, its parameters, and a name used in log messages.  The array
must not be sorted, the filter functions are run in the order in which
they were added.

The following example converts PDF to PWG Raster by running
[`cfFilterPDFToPDF`](@@) and then [`cfFilterGhostscript`](@@):

```c
cf_filter_filter_in_chain_t pdftopdf =
{
  cfFilterPDFToPDF, NULL, "pdftopdf"
};
cf_filter_filter_in_chain_t ghostscript =
{
  cfFilterGhostscript, NULL, "ghostscript"
};
cups_array_t *chain = cupsArrayNew(NULL, NULL);

cupsArrayAdd(chain, &pdftopdf);
cupsArrayAdd(chain, &ghostscript);

data.content_type       = "application/pdf";
data.final_content_type = "image/pwg-raster";

status = cfFilterChain(0, 1, 0, &data, chain);

cupsArrayDelete(chain);
```

All filter functions of the chain get the same filter data.  Each one
runs in its own process, connected to the next one by a pipe.

> **Note:**
>
> With libcups 3.x the `cupsArrayNew` function takes six arguments:
> `cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL)`.


## The Universal Filter Function

The [`cfFilterUniversal`](@@) filter function selects the needed filter
functions by itself.  It reads the input format from the `content_type`
field and the output format from the `final_content_type` field of the
filter data, and then runs a suitable chain of filter functions:

```c
data.content_type       = "application/pdf";
data.final_content_type = "image/pwg-raster";

status = cfFilterUniversal(0, 1, 0, &data, NULL);
```

When the output of `cfFilterUniversal` is not the final format, for
example because a printer driver converts it further, pass a
[`cf_filter_universal_parameter_t`](@@) structure and set its
`actual_output_type` field to the format `cfFilterUniversal` should
produce.


# Raster Output

Most printers which are not PDF or PostScript printers receive their
print data as raster.  libcupsfilters supports the CUPS Raster, PWG
Raster, and Apple Raster formats, which all start each page with a page
header of the type `cups_page_header_t`.  The header describes the page
size, resolution, color space, and bit depth of the page data.


## Preparing the Raster Header

The [`cfRasterPrepareHeader`](@@) function fills in a raster header
from the job options and printer attributes in the filter data:

```c
int cfRasterPrepareHeader(cups_page_header_t *h,
                          cf_filter_data_t *data,
                          cf_filter_out_format_t final_outformat,
                          cf_filter_out_format_t header_outformat,
                          int no_high_depth,
                          cups_cspace_t *cspace);
```

The `h` argument is the header to fill in and `data` is the filter data
of the job.  The `final_outformat` argument is the output format of the
job, which determines the color space and resolution, and
`header_outformat` is the output format of the current filter, which
determines the type of header.  Both are [`cf_filter_out_format_t`](@@)
values like `CF_FILTER_OUT_FORMAT_PWG_RASTER` or
`CF_FILTER_OUT_FORMAT_APPLE_RASTER`.  Set `no_high_depth` to 1 to not
use more than 8 bits per color.

The `cspace` argument points to the color space to use.  Set it to -1
to let the function choose the color space and color depth from the
"urf-supported" or "pwg-raster-document-type-supported" printer
attributes and the "print-color-mode" and "print-quality" job
attributes.  The function returns 0 on success and -1 on error.

The following example prepares a PWG Raster header for an A4 page:

```c
cf_filter_data_t   data;
cups_page_header_t header;
cups_cspace_t      cspace = (cups_cspace_t)-1;

memset(&data, 0, sizeof(data));
data.logfunc     = cfCUPSLogFunc;
data.num_options = cupsAddOption("media", "iso_a4_210x297mm",
                                 data.num_options, &data.options);

if (cfRasterPrepareHeader(&header, &data, CF_FILTER_OUT_FORMAT_PWG_RASTER,
                          CF_FILTER_OUT_FORMAT_PWG_RASTER, 0, &cspace) < 0)
  return (1);

printf("%ux%u pixels, %u dpi, %u bits per color, %s\n",
       header.cupsWidth, header.cupsHeight, header.HWResolution[0],
       header.cupsBitsPerColor,
       cfRasterColorSpaceString(header.cupsColorSpace));
```

Without printer attributes the defaults are used, so the program prints:

    2480x3508 pixels, 300 dpi, 8 bits per color, SW

The [`cfRasterColorSpaceString`](@@) function returns the short name of
a CUPS color space, for example "SW" for sGray or "SRGB" for sRGB.


## Selecting the Color Space

The [`cfRasterSetColorSpace`](@@) function changes the color space and
color depth of an existing raster header:

```c
int cfRasterSetColorSpace(cups_page_header_t *h,
                          const char *available,
                          const char *color_mode,
                          cups_cspace_t *cspace,
                          int *high_depth);
```

The `available` argument is the value of the "urf-supported" or
"pwg-raster-document-type-supported" printer attribute and `color_mode`
is the value of the "print-color-mode" job attribute.  If the requested
color space is not available, the function falls back to sRGB for color
or sGray for monochrome output.  On return, `cspace` and `high_depth`
contain the color space and depth actually used.


# Images and Color

The image functions read PNG, JPEG, TIFF, and JPEG XL files (depending
on the libraries libcupsfilters was built with) and give access to their
pixels in the color space a filter needs.  The color management
functions find the ICC profile to use for a printer.  The functions are
declared in the `<cupsfilters/image.h>` and
`<cupsfilters/colormanager.h>` header files.


## Reading Images

The [`cfImageOpen`](@@) function opens an image file and the
[`cfImageOpenFP`](@@) function reads an image from an open `FILE`
pointer.  `cfImageOpenFP` always closes the `FILE` pointer, also on
error, so the caller must not call `fclose` on it:

```c
cf_image_t *cfImageOpen(const char *filename,
                        cf_icspace_t primary,
                        cf_icspace_t secondary,
                        int saturation, int hue,
                        const cf_ib_t *lut);
```

The `primary` argument is the [`cf_icspace_t`](@@) color space the
pixels should be returned in, for example `CF_IMAGE_RGB`.  If the image
does not fit this color space, for example a grayscale image when RGB
is requested, the `secondary` color space is used instead.  The
`saturation` and `hue` arguments adjust the colors, use 100 and 0 to
keep them unchanged.  The `lut` argument is an optional lookup table
for gamma and brightness correction, or `NULL` for none.  The function
returns `NULL` if the file cannot be read.

The [`cfImageGetWidth`](@@), [`cfImageGetHeight`](@@),
[`cfImageGetColorSpace`](@@), and [`cfImageGetDepth`](@@) functions
return the size of the image in pixels, the color space used, and the
number of bytes per pixel.  The [`cfImageGetRow`](@@) and
[`cfImageGetCol`](@@) functions copy a row or column of pixels into a
buffer.  Close the image with [`cfImageClose`](@@) when you are done:

```c
cf_image_t *img;
cf_ib_t    *row;
unsigned   width, height, y;

img = cfImageOpen("photo.png", CF_IMAGE_RGB, CF_IMAGE_WHITE, 100, 0, NULL);
if (!img)
  return (1);

width  = cfImageGetWidth(img);
height = cfImageGetHeight(img);
row    = malloc(width * cfImageGetDepth(img));

for (y = 0; y < height; y ++)
{
  cfImageGetRow(img, 0, y, width, row);

  ... use the pixels of the row ...
}

free(row);
cfImageClose(img);
```

Images are stored in tiles which are swapped to a temporary file when
the image is large.  The [`cfImageSetMaxTiles`](@@) function sets how
many tiles are kept in memory.  The [`cfImageCrop`](@@) function returns
a new image with a part of an existing one.


## Converting Pixels

The `cfImage...To...()` functions convert a number of pixels from one
color space to another, for example [`cfImageRGBToWhite`](@@) to
convert RGB pixels to grayscale or [`cfImageRGBToCMYK`](@@) to convert
RGB pixels to CMYK:

```c
cf_ib_t *gray = malloc(width);

if (cfImageGetColorSpace(img) == CF_IMAGE_RGB)
  cfImageRGBToWhite(row, gray, width);
```

The `in` and `out` buffers must hold `count` pixels in their color
space.  The [`cfImageSetProfile`](@@) function sets the ink density,
gamma, and color matrix of the printer, which the conversion functions
then apply.  The [`cfImageSetRasterColorSpace`](@@) function sets the
raster color space of the output, so that the conversions to RGB can
produce CIE XYZ or CIE Lab values when the printer needs them.


## Color Management

When color management is enabled, the filter functions use an ICC
profile for the printer.  The [`cfCmIsPrinterCmDisabled`](@@) function
returns non-zero if color management is disabled in colord for the
printer named in the `printer` field of the filter data.  The
[`cfCmGetPrinterIccProfile`](@@) function looks up the ICC profile for
a color space, media type, and resolution:

```c
char *profile;

if (cfCmGetPrinterIccProfile(&data, "RGB", "stationery", 600, 600,
                             &profile) > 0)
{
  printf("ICC profile: %s\n", profile);
  free(profile);
}
```

The profile is requested from colord for the printer named in the
`printer` field of the filter data.  If colord has no profile for the
printer, the file name in the "cm-fallback-profile" job option is used.
The function returns 1 if a profile was found, 0 if not, and -1 if the
`printer` field is not set.

The [`cfCmGetCupsColorCalibrateMode`](@@) function returns
`CF_CM_CALIBRATION_ENABLED` if the "cm-calibration" job option is set.
This option is used when printing pages to calibrate the printer.


# Printer and Device Information

libcupsfilters provides functions to get the capabilities of a printer,
which are needed for the `printer_attrs` field of the filter data, and
to work with the IEEE-1284 device IDs reported by USB and parallel port
printers.  The functions are declared in the `<cupsfilters/ipp.h>` and
`<cupsfilters/ieee1284.h>` header files.


## Getting the Printer Attributes

The [`cfGetPrinterAttributes`](@@) function sends a
Get-Printer-Attributes request to an IPP printer and returns its
response:

```c
ipp_t *cfGetPrinterAttributes(const char* raw_uri,
                              const char* const pattrs[],
                              int pattrs_size,
                              const char* const req_attrs[],
                              int req_attrs_size,
                              int debug);
```

The `raw_uri` argument is the URI of the printer, which may also be a
DNS-SD service name URI as used by CUPS.  The `pattrs` argument lists the
attributes to request, or `NULL` to request the attributes needed for
driverless printing.  The `req_attrs` argument lists attributes which
must be in the response, or `NULL` for none.  When `pattrs` is `NULL`
and `req_attrs` is `NULL` too, a built-in list of attributes needed for
driverless printing is required instead.  The requests are logged
in the `cf_get_printer_attributes_log` buffer, and setting `debug`
to 1 also logs all received attributes.  The function returns `NULL` on
error.  Free the returned attributes with `ippDelete` when they are no
longer needed:

```c
ipp_t *printer_attrs;

printer_attrs = cfGetPrinterAttributes("ipp://printer.local/ipp/print",
                                       NULL, 0, NULL, 0, 0);

if (printer_attrs)
{
  data.printer_attrs = printer_attrs;

  ... run the filter functions ...

  ippDelete(printer_attrs);
}
```

The [`cfResolveURI`](@@) function converts a DNS-SD service name URI
into a host name based URI, and [`cfCheckDriverlessSupport`](@@) checks
whether a printer supports driverless printing.


## Working with IEEE-1284 Device IDs

USB and parallel port printers report an IEEE-1284 device ID, a string
of "key:value;" pairs such as:

    MFG:HP;MDL:HP LaserJet 1020;CMD:ZJS;CLS:PRINTER;

The [`cfIEEE1284GetValues`](@@) function splits a device ID into an
array of options, and [`cfIEEE1284GetMakeModel`](@@) gets the make and
model of the printer:

```c
const char    *device_id = "MFG:HP;MDL:HP LaserJet 1020;CMD:ZJS;CLS:PRINTER;";
char          make_model[256];
cups_option_t *values;
int           num_values;

cfIEEE1284GetMakeModel(device_id, make_model, sizeof(make_model));
puts(make_model);

num_values = cfIEEE1284GetValues(device_id, &values);
puts(cupsGetOption("CMD", num_values, values));
cupsFreeOptions(num_values, values);
```

This prints "HP LaserJet 1020" and "ZJS".

The [`cfIEEE1284NormalizeMakeModel`](@@) function cleans up a make and
model string, for example for comparing it with the models of a driver
or for using it as an IPP keyword.  The `mode` argument is a combination
of [`cf_ieee1284_normalize_modes_t`](@@) values:

```c
char buffer[256];

puts(cfIEEE1284NormalizeMakeModel(make_model, NULL,
                                  CF_IEEE1284_NORMALIZE_IPP,
                                  NULL, buffer, sizeof(buffer),
                                  NULL, NULL, NULL));
```

This prints "hp--laserjet-1020", with two dashes separating the make
from the model.

The [`cfIEEE1284GetDeviceID`](@@) function reads the device ID directly
from the file descriptor of a USB or parallel port printer device.
