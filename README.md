# OpenPrinting libcupsfilters v2.2.1 - 2026-08-11

Looking for compile instructions? Read the file "INSTALL"
instead...
 

## INTRODUCTION

CUPS is a standards-based, open-source printing system used by Apple's
Mac OS® and other UNIX®-like operating systems, especially also
Linux. CUPS uses the Internet Printing Protocol ("IPP") and provides
System V and Berkeley command-line interfaces, a web interface, and a
C API to manage printers and print jobs.

CUPS 1.0 was released in early 2000 and since then and until CUPS 2.x
(at least) conversion of the data format of incoming print jobs to the
format the printer needs was done by external filter executables, each
taking an input format on stdin and producing an output format on
stdout. Depending on conversion needs one or more of them were run in
a chain.

The filters for common formats were part of CUPS and later on, when
Apple was maintaining CUPS and using their own, proprietary filters
for Mac OS, transferred to OpenPrinting as the cups-filters package.

In the New Architecture for printing we switch to an all-IPP workflow
with PPD files and printer driver executables being abolished and
classic CUPS printer drivers replaced by Printer Applications
(software emulation of driverless IPP printers).

To conserve the functionality of the CUPS filters which got developed
over the last 20+ years into a PPD-less, IPP-driven world without
having to maintain and include the legacy PPD support in OS
distributions and other system environments, the original cups-filters
package got split into 5 separate packages: libcupsfilters, libppd,
cups-filters, braille-printer-app, and cups-browsed, with
libcupsfilters and braille-printer-app not containing PPD file support
code any more and cups-browsed being planned to drop explicit use of
PPD files.

This package provides the libcupsfilters library, which in its 2.x
version contains all the code of the filters of the former
cups-filters package as library functions, the so-called filter
functions.

The call scheme of the filter functions is similar to the one of the
CUPS filter executables (see `cupsfilters/filter.h`), but
generalized. In addition, it accepts printer and job IPP attributes
but not PPD files any more. The PPD file interfacing for retro-fitting
got moved to libppd.

The filter functions are principally intended to be used for the data
format conversion tasks needed in Printer Applications. They are
already in use (together with libppd and pappl-retrofit) by the
CUPS-driver retro-fitting Printer Applications from OpenPrinting.

In addition to the filter functions libcupsfilters also contains
several API functions useful for developing printer drivers/Printer
Applications, like image and raster graphics handling,
make/model/device ID matching, ...

For compiling and using this package see the INSTALL file.

Report bugs to

    https://github.com/OpenPrinting/libcupsfilters/issues

See the "COPYING", "LICENCE", and "NOTICE" files for legal
information. The license is the same as for CUPS, for a maximum of
compatibility.

---

## SANDBOX FOR THE FILTER FUNCTIONS

On Linux the filter functions which convert print data, like
`cfFilterPDFToPDF()` or `cfFilterGhostscript()`, give up access which they do
not need, when they get called through `cfFilterChain()` or `cfFilterPOpen()`.
These run each filter function in its own process. So a bug in a filter
function, or in a program which it calls, like Ghostscript, triggered by a
malicious print job, does not give access to everything that the calling
program, often a Printer Application running as root, can access.

In the sandbox a filter function can

- read its input, but no other files in `/var/spool`, and no files in `/home`
  and `/root`, except fonts, color profiles, and the directories which the
  caller has set. If it runs as root, it also cannot read `/etc/shadow` and the
  private keys in `/etc`. Everything else can be read as usual.
- only write into the directories for temporary files (`TMPDIR`, `/tmp`,
  `/var/tmp`, and `/dev/shm`), and not run programs from there.
- only open device files like `/dev/null`, which do not belong to hardware.
- not use TCP (from Linux 6.7 on) and UDP (Landlock ABI version 10).
- not attach to other processes as a debugger, or send signals to them (from
  Linux 6.12 on).

The kernel needs to support Landlock (from Linux 5.13 on), otherwise nothing
changes. This does not replace `cfFilterRunAsUser()`, both can be used
together.

`cfFilterExternal()`, `cfFilterTee()`, and filter functions which are not part
of this library are not affected, also not if they are in the same chain. The
log function and the is-canceled function of the caller get called in the
sandbox, too.

A library or program can have its own filter functions restricted, too, if they
only convert print data. For this it adds an array of them, with a NULL pointer
at the end, to the filter data, with its own name after
`CF_FILTER_SANDBOX_DATA_EXT`:

    static const cf_filter_function_t functions[] = { myFilterAToB, NULL };

    cfFilterDataAddExt(data, CF_FILTER_SANDBOX_DATA_EXT "myapp",
                       (void *)functions);

To turn off the sandbox, set the environment variable `CUPS_FILTERS_SANDBOX` to
`off`. To build without sandbox support, use the `--disable-sandbox` option of
`./configure`.


## SEARCHABLE PDF OUTPUT FOR SCANS (OCR)

Scans delivered as PDF by IPP Scan or a Scanner Application are
raster images in a PDF container, nothing in them can be searched or
selected. `cfFilterGhostscript()` with the output format
`CF_FILTER_OUT_FORMAT_PDF_OCR` turns such a PDF (or PostScript, or
anything the other filter functions convert to PDF) into a searchable
PDF: the pages stay as they are and an invisible text layer with the
recognized text is added. The work is done by the `pdfocr8`/`pdfocr24`
output devices of Ghostscript, which run the Tesseract OCR engine.

### Requirements

- Ghostscript built with Tesseract (`gs -h` lists the `pdfocr8`
  device). The Ghostscript packages of the usual distributions have it.
- The Tesseract language data for the languages to recognize (for
  example the `tesseract-ocr-eng`, `tesseract-ocr-deu` packages). The
  filter function searches the data in the directory given by the job
  option, in `TESSDATA_PREFIX`, and in the usual directories of the
  distributions, and passes the location to Ghostscript. This is
  needed as Ghostscript's compiled-in default is often not where the
  packages install the data.

### Using the filter function

    #include <cupsfilters/filter.h>

    cf_filter_out_format_t outformat = CF_FILTER_OUT_FORMAT_PDF_OCR;

    data.num_options = cupsAddOption("ocr-language", "deu",
                                     data.num_options, &data.options);
    ret = cfFilterGhostscript(inputfd, outputfd, 1, &data, &outformat);

`data` is the usual `cf_filter_data_t` with the job options, logging
function, and (optionally) the job and printer IPP attributes. Instead
of the parameter, a `final_content_type` containing "ocr" (the MIME
type `application/vnd.cups-pdf-ocr`) also selects this output. All
settings are job options:

| Job option         | Default                                   |
|--------------------|-------------------------------------------|
| `ocr-language`     | `eng`, Tesseract codes, `eng+deu` combines |
| `ocr-engine`       | Ghostscript's default (LSTM); 0, 1, 2     |
| `ocr-fallback`     | `true`: raster-only PDF if OCR fails       |
| `ocr-resolution`   | 300 dpi (or `printer-resolution`)          |
| `ocr-tessdata-dir` | auto-detected                              |

So a Scanner Application which maps its IPP scan attributes to job
options only has to ask for this output format. With the output type
`application/vnd.cups-pdf-ocr`, `cfFilterUniversal()` does the same for
any input format, including JPEG, PNG, TIFF, PWG/Apple Raster, and
PostScript.

### Checking in advance whether OCR is possible

    char tessdata[1024];

    if (cfFilterGhostscriptOCRAvailable(&data, tessdata, sizeof(tessdata)))
      // offer searchable PDF, language data is in tessdata
    else
      // Ghostscript without Tesseract or language data missing

The check uses the language from the job options in `data` (default
`eng`), so it can be called per language. `data` can be `NULL`.

### Fallback and errors

If OCR is not possible (no `pdfocr8` device, language data missing)
or Ghostscript fails or produces no output, the function produces a
raster-only PDF without text layer and logs a warning, so that no
scan is lost. With `ocr-fallback=false` it logs an error and returns 1
instead. Ghostscript writes into a temporary file first, so a failed
OCR run never leaves partial output on the output file descriptor,
and non-seekable input is buffered so that it can be read a second
time.

### Languages

Tesseract language codes are three letters (`eng`, `deu`, `fra`,
`chi_sim`, ...), several can be combined with `+`. Combining languages
did not always give the expected result with Ghostscript 10.02 in our
tests, so prefer the main language of the document. Recognition is
done at the rendering resolution, 300 dpi is a good value for OCR.

## TEST PAGES

The test page that print dialogs and `lp -d PRINTER /usr/share/cups/data/testprint`
print is made by `cfFilterBannerToPDF()` ("bannertopdf") from two files in `data/`:

- a banner file, `data/testprint`, which says which template to use and which job and
  printer information to add:

      #PDF-BANNER
      Template default-testpage.pdf
      Show printer-name printer-make-and-model ... time-at-processing rulers

  (`Show` takes the names listed in `cupsfilters/bannertopdf.c`; `Header`, `Footer` and
  `Font` are also accepted);
- a template, `data/default-testpage.pdf`, a one-page PDF with the test patterns.
  bannertopdf scales it to the paper, writes the job and printer information into it and
  draws cm and inch rulers in real size along the imageable area.

`data/testprint-mono` and `data/mono-testpage.pdf` are the same for a page drawn in
DeviceGray only, for advanced tests of the gray path. It is not selected
automatically; print it with `lp -d PRINTER /usr/share/cups/data/testprint-mono`.

### How the templates are made

Each PDF is generated from the PostScript program next to it
(`data/default-testpage.ps`, `data/mono-testpage.ps`). Everything on the page is drawn
by that program, as vector graphics with the standard 14 fonts and no images, so it
scales to any paper size and contains nothing copied from elsewhere. Make the PDF with
Ghostscript:

    cd data
    ps2pdf12 default-testpage.ps default-testpage.pdf
    ps2pdf12 mono-testpage.ps mono-testpage.pdf

Commit the `.ps` and the `.pdf` together. The PDF is not byte-identical from run to run
(it has a creation date and an ID), but it renders identically; to check that a
committed PDF matches its source:

    ps2pdf12 default-testpage.ps /tmp/check.pdf
    for f in default-testpage.pdf /tmp/check.pdf; do
        gs -q -o - -sDEVICE=png16m -r72 "$f" | sha256sum
    done

### Modifying them

The comment at the top of each `.ps` file describes the layout. Keep empty:

- y = 188 to 352 pt: bannertopdf writes the job and printer information there, in
  Courier 14 pt starting at x = 83.662, y = 335, 17 pt per line, at most 9 lines;
- x < 80 and y < 80 pt: the rulers.

For the monochrome page use only gray operators (`setgray`), never color ones;
`gs -q -o - -sDEVICE=inkcov mono-testpage.pdf` must report 0 for C, M and Y.

To see the whole page as it is printed, with the job information and the rulers, but
without printing, install the library (`make install`) and run the banner through CUPS
with any PPD:

    cupsfilter -p PRINTER.ppd -m application/pdf /usr/share/cups/data/testprint > testpage.pdf

A long "Make and Model" (some drivers have more than 80 characters) is a good case to
try, as it is the longest information line.

## TEST IMAGES

The PNG files in `cupsfilters/test_files/` used by `test-image-png-alpha.sh` and
`test-image-png-gray-transparency.sh` are tiny images that test how transparent
pixels are composited onto white:

- `png-rgba-semitransparent.png`, `png-rgba16-semitransparent.png`: 2x1 RGBA,
  8 and 16 bits, a black pixel at 50% alpha and a fully transparent one;
- `png-gray-alpha-transparent.png`, `png-gray16-alpha-transparent.png`: 8x2
  gray+alpha, 8 and 16 bits, opaque black pixels and fully transparent ones
  (the 8-bit one also has a black pixel at 50% alpha);
- `png-gray-trns-transparent.png`: 8x2 gray with a tRNS chunk that makes the
  pixels of value 0 transparent.

### How they are made

They are generated by `cupsfilters/test_files/gen-png-transparency.py`, which
writes every pixel from numbers and builds the PNG chunks itself with Python's
`struct` and `zlib` modules. Nothing is taken from another image, so the
script is the source of the images and they are under the same license as the
rest of libcupsfilters (Apache License 2.0). The script needs only the Python
standard library:

    python3 cupsfilters/test_files/gen-png-transparency.py cupsfilters/test_files

The output is byte-identical from run to run, so `git status` after running it
shows whether the committed files match their source.

### Modifying them

Change the pixel rows in the script, run it, and commit the script and the
`.png` files together. Each image is a few pixels wide, so the expected values
in the test scripts list every pixel; update them to match. To see what
libcupsfilters makes of an image, build the library and run

    ./testimage cupsfilters/test_files/png-gray-alpha-transparent.png out.pgm

## DEVELOPMENT AND CI/CD

### CodeQL Static Analysis Configuration

This repository uses a custom GitHub Actions workflow for CodeQL static analysis located at `.github/workflows/static-analysis.yml`. To ensure accurate analysis and avoid conflicts with GitHub's default settings, the following repository configurations are required:

1. **Enable Advanced Setup**:
   - Go to **Settings** -> **Code security and analysis**.
   - Under **Code scanning**, locate **CodeQL analysis**.
   - If "Default" is enabled, click the three dots (...) and select **Switch to advanced**.
2. **Disable Default Setup**: 
   - The "Default" setup must be disabled for the custom workflow to upload results successfully.
3. **Custom Workflow Dependencies**:
   - Our custom workflow is designed to install specific project dependencies and perform a manual build before the analysis. This ensures that CodeQL has a complete build graph for the C sources in this repository.

*Note: If the Default setup is active, GitHub may reject the results uploaded by the manual workflow, causing the CI job to fail.*

## LINKS

### cups-filters

* [Short history](https://openprinting.github.io/achievements/#cups-filters)
* [cups-filters 2.x development](https://openprinting.github.io/current/#cups-filters-2x)

### The New Architecture of Printing and Scanning

* [The New Architecture - What is it?](https://openprinting.github.io/current/#the-new-architecture-for-printing-and-scanning)
* [Ubuntu Desktop Team Indaba on YouTube](https://www.youtube.com/watch?v=P22DOu_ahBo)

### Printer Applications

* [All free drivers in a PPD-less world - OR - All free drivers in Snaps](https://openprinting.github.io/achievements/#all-free-drivers-in-a-ppd-less-world---or---all-free-drivers-in-snaps)
* [Current activity on Printer Applications](https://openprinting.github.io/current/#printer-applications)
* [PostScript Printer Application](https://github.com/OpenPrinting/ps-printer-app) ([Snap Store](https://snapcraft.io/ps-printer-app)): Printer Application Snap for PostScript printers which are supported by the manufacturer's PPD files. User can add PPD files if the needed one is not included or outdated.
* [Ghostscript Printer Application](https://github.com/OpenPrinting/ghostscript-printer-app) ([Snap Store](https://snapcraft.io/ghostscript-printer-app)): Printer Application with Ghostscript and many other drivers, for practically all Linux-supported printers which are not PostScript and not supported by HPLIP or Gutenprint.
* [HPLIP Printer Application](https://github.com/OpenPrinting/hplip-printer-app) ([Snap Store](https://snapcraft.io/hplip-printer-app)): HPLIP in a Printer Application Snap. Supports nearly every HP printer ever made. Installing HP's proprietary plugin (needed for a few printers) into the Snap is supported and easily done with the web interface.
* [Gutenprint Printer Application](https://github.com/OpenPrinting/gutenprint-printer-app) ([Snap Store](https://snapcraft.io/gutenprint-printer-app)): High quality output and a lot of knobs to adjust, especially for Epson and Canon inkjets but also for many other printers, in a Printer Application Snap.
* [Legacy Printer Application](https://github.com/OpenPrinting/pappl-retrofit#legacy-printer-application) (not available as Snap): It is a part of the [pappl-retrofit](https://github.com/OpenPrinting/pappl-retrofit) package and it makes drivers classically installed for the system's classically installed CUPS available in a Printer Application and this way for the CUPS Snap. It is especially helpful for drivers which are not (yet) available as Printer Application.
* [PAPPL](https://github.com/michaelrsweet/pappl/): Base infrastructure for all the Printer Applications linked above.
* [PAPPL CUPS driver retro-fit library](https://github.com/OpenPrinting/pappl-retrofit): Retro-fit layer to integrate CUPS drivers consisting of PPD files, CUPS filters, and CUPS backends into Printer Applications.
* [Printer Applications 2020 (PDF)](https://ftp.pwg.org/pub/pwg/liaison/openprinting/presentations/printer-applications-may-2020.pdf)
* [Printer Applications 2021 (PDF)](https://ftp.pwg.org/pub/pwg/liaison/openprinting/presentations/printer-applications-may-2021.pdf)
* [CUPS 2018 (PDF, pages 28-29)](https://ftp.pwg.org/pub/pwg/liaison/openprinting/presentations/cups-plenary-may-18.pdf)
* [CUPS 2019 (PDF, pages 30-35)](https://ftp.pwg.org/pub/pwg/liaison/openprinting/presentations/cups-plenary-april-19.pdf)
* [cups-filters 2018 (PDF, page 11)](https://ftp.pwg.org/pub/pwg/liaison/openprinting/presentations/cups-filters-ippusbxd-2018.pdf)
* [cups-filters 2019 (PDF, pages 16-17)](https://ftp.pwg.org/pub/pwg/liaison/openprinting/presentations/cups-filters-ippusbxd-2019.pdf)
* [cups-filters 2020 (PDF)](https://ftp.pwg.org/pub/pwg/liaison/openprinting/presentations/cups-filters-ippusbxd-2020.pdf)
* [cups-filters 2021 (PDF)](https://ftp.pwg.org/pub/pwg/liaison/openprinting/presentations/cups-filters-cups-snap-ipp-usb-and-more-2021.pdf)
* [cups-filters 2022 (PDF)](https://ftp.pwg.org/pub/pwg/liaison/openprinting/presentations/cups-filters-cups-snap-ipp-usb-and-more-2022.pdf)

