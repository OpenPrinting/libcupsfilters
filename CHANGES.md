# CHANGES - OpenPrinting libcupsfilters v2.2.1 - 2026-08-11
## CHANGES IN V2.3b1 (TBA)

- Searchable PDF output via OCR
  - `cfFilterGhostscript()`: New output format
    `CF_FILTER_OUT_FORMAT_PDF_OCR` (searchable PDF), also selected by a
    `final_content_type` containing "ocr", to turn scans (raster-only PDF
    or PostScript from IPP Scan/Scanner Applications) into searchable
    PDFs, using the `pdfocr8`/`pdfocr24` output devices of Ghostscript
    (Tesseract OCR).
  - Settings via the job options `ocr-language`, `ocr-engine`,
    `ocr-fallback`, `ocr-resolution`, `ocr-tessdata-dir`. The Tesseract
    language data is located automatically and passed to Ghostscript via
    `TESSDATA_PREFIX`; if OCR is not possible or fails, a raster-only PDF
    is produced instead (configurable).
  - `cfFilterGhostscriptOCRAvailable()` checks in advance whether OCR
    output is possible.
  - `cfFilterUniversal()`: New output type `application/vnd.cups-pdf-ocr`
    (searchable PDF) for all its input formats.
  - CI test `test-ghostscript-ocr.sh` for the above.
  - Thanks to Ishpreet Singh
  - Pull requests #282, #299, #307

- `cfFilterBannerToPDF()`: Support Unicode text with embedded fallback
  fonts, print cm and inch rulers on the test page, and make the banner
  labels translatable, with a German translation (Pull requests #256,
  #409, #463).

- `cfFilterPDFToPDF()`: Added shuffle-only mode and support for the
  `booklet-signature` option (Pull request #247).

- Sandbox for the filter functions which convert print data: On Linux
  `cfFilterChain()` and `cfFilterPOpen()` restrict their processes with
  Landlock, so that they can only read their input and what is installed
  in the system, and only write temporary files, but, for example, not
  access home and spool directories, change other files, or, depending on
  the kernel, use the network. `cfFilterExternal()` and `cfFilterTee()`
  are not restricted. Other libraries and programs can have their own
  conversion filter functions restricted, too, by listing them in the
  filter data, under a name starting with `CF_FILTER_SANDBOX_DATA_EXT`.
  The sandbox can be turned off with the environment variable
  `CUPS_FILTERS_SANDBOX` or with `./configure --disable-sandbox` (Pull
  requests #612, #630).

- New filter function `cfFilterRunAsUser()` to run a filter function as
  another user and group, refusing user ID 0 unless running as root is
  requested (Pull request #515).

- New `print-as-image` option: `cfFilterPDFToPDF()` rasterizes its output
  when the option is set, with a selectable resolution, and
  `cfFilterUniversal()` also runs it for PDF output then (Issue #279, Pull
  request #465).

- New test page: The default test page is now a vector PDF with color
  samples and patterns to check gamma, sharpness, registration and
  banding, and there is an additional monochrome test page. `README.md`
  describes how to change the test pages (Issue #72, Pull requests #460,
  #544).

- Visual analysis of the output as CI tests
  - Output quality checks by comparison with reference images (SSIM)
    for `cfFilterTextToPDF()` and `cfFilterImageToPDF()`, and a check
    for missing glyphs (.notdef) in the text output.
  - Regression test suite for `cfFilterPDFToPDF()`: all pages kept, no
    spurious rotation of landscape pages, number-up page count, no
    blank or black pages, margins not cut.
  - Run in the build matrix of all architectures and CUPS versions, and
    end-to-end tests through CUPS with go-mfp's mfp-test.
  - Checks of the print-scaling and centering of `cfFilterPDFToPDF()`,
    also with CUPS 2.5 and 3.x.
  - Thanks to Jyoti Sharma
  - Pull requests #383, #509, #615

- Fixed the regressions of the move from QPDF to PDFio in 2.2.0
  - `cfFilterPDFToPDF()`: `print-scaling=auto` is the default again,
    `auto`/`auto-fit` only scale pages which do not fit, as in 2.1.x, and
    pages with `print-scaling=none` are centered on the requested media
    (Issues #237, #261, #274, #304, #339, Pull requests #238, #381, #384).
  - `cfFilterPDFToPDF()`: The back sides of duplex sheets are not
    transformed any more, this is done by the rasterizing filters, and so
    they are not rotated by 180 degrees any more in long-edge duplex
    (Issue #263, Pull requests #265, #327).
  - `cfFilterPDFToPDF()`: The booklet page order matches 2.1.x again, and
    `number-up-layout`, `even-duplex`, `page-label` and the CLASSIFICATION
    marking are supported again, and `number-up` values without a grid of
    rows and columns, like 5 or 7, are printed 1-up again instead of
    losing pages (Pull requests #393, #400, #402, #415, #560).
  - `cfFilterPDFToPDF()`: `orientation-requested` and landscape are
    honored, also when turning and ordering the pages of `number-up`
    sheets and booklets, `page-ranges` is applied to the output pages and
    `input-page-ranges` is accepted again (Pull requests #403, #405, #406,
    #661).
  - `cfFilterPDFToPDF()`: `mirror` mirrors the whole sheet again and not
    each page in its `number-up` cell, where it got cut off, and an
    unknown `page-border` value does not print a border any more (Pull
    requests #647, #652).
  - `cfFilterPDFToPDF()`: Honor inherited MediaBox, CropBox, Rotate and
    Resources attributes, so that for example fonts defined on a parent
    /Pages node are not dropped any more, and the origin of the
    CropBox/MediaBox, as the QPDF-based code did, and center pages turned
    by 90 degrees in their cell (Issues #251, #462, Pull requests #252,
    #331, #337, #464, #571).
  - `cfFilterPDFToPDF()`: Generate the copies in software only if the
    printer does not make them itself (`hardware-copies`/
    `hardware-collate` options from libppd, otherwise decided by the
    output format), and mark the output with the `%%PDFTOPDFNumCopies` and
    `%%PDFTOPDFCollate` comments again, so that the copies are not made
    twice and the following filters know that the page options are already
    applied. CI test `test-pdftopdf-copies.sh` for this (Issues #231,
    #233, #271, Pull request #340).
  - `cfFilterPDFToPDF()`: Take the output order and the duplex mode from
    the printer's defaults again if the job does not ask for them: the
    output order from the default output bin (`cfIPPReverseOutput()`), so
    that printers with a face-up output bin print the pages in reverse
    order, and `sides` from `sides-default` (with a PPD,
    `*DefaultDuplex`), so that documents and copies on queues defaulting
    to duplex are padded to whole sheets. Also read the job IPP attributes
    together with the job's options again (`cfJoinJobOptionsAndAttrs()`).
    CI test `test-pdftopdf-printer-defaults` for this (Pull request #366).
  - `cfFilterPDFToPDF()`: Fixed the "Missing Root object" error of the
    PDFio output, recover from PDFio warnings, and fail instead of
    silently dropping pages which PDFio cannot copy (Issue #287, Pull
    requests #167, #254, #376).
  - `cfFilterPDFToPDF()`: Fixed missing annotations and form fields and
    stamps without their image on the printout. PDFio cannot load other
    objects of a file while a stream is open, so the appearance streams
    are only opened after copying their resources now (Pull request #635).
  - `cfFilterPDFToPDF()`: Log the output pages for the page accounting of
    CUPS again, as 2.1.x did, so that jobs on Foomatic queues and PDF
    printers are not counted with 0 pages any more (Pull request #579).
  - `cfFilterPDFToPDF()`, `cfFilterPWGToPDF()`, `cfFilterBannerToPDF()`:
    Keep the device color spaces of the job. PDFio adds calibrated default
    color spaces to new pages, so black was printed with all four inks and
    some CMYK drawings disappeared (Issue #573, Pull requests #586, #596).
  - Temporary files: Use `cupsCreateTempFd()` again instead of `/tmp`, so
    that `TMPDIR` is honored, and check temp file writes before PDFio
    reads them (Issues #260, #284, Pull requests #294, #380).

- `cfFilterPDFToRaster()`, `cfFilterPCLmToRaster()`,
  `cfFilterGhostscript()`: Set the page count in the PWG/Apple Raster
  header. It was left at 0 when a PPD is used, so some printers rejected
  the job. Now the number of pages of the input is used, with or without
  PPD (Issue #435, Pull requests #439, #442).

- `cfFilterPDFToPDF()`: Allocate the 3.6 MB of page preparation data on
  the heap instead of the stack. In a thread with a smaller stack, like
  the job threads of Printer Applications (2 MB with glibc when the stack
  size limit is "unlimited"), pdftopdf crashed with a segmentation fault
  on every job. CI test `test-pdftopdf-thread-stack` for this (Issue #496,
  Pull request #497).

- SECURITY: `cfIEEE1284NormalizeMakeModel()`: Prevent an infinite loop on
  empty MFG/MDL fields in device IDs (Issue #214, Pull request #223).

  (GHSA-hjq3-845q-qr4c)

- SECURITY: `cfIEEE1284NormalizeMakeModel()`: Keep the replacement of "+"
  by "plus" and the zero-padding of numbers within the buffer, and do not
  count digits twice, to prevent writes before the start and past the end
  of the buffer (Pull request #552).

  (GHSA-fvj5-x9qm-g297, GHSA-mj3g-fpp5-m22p)

- SECURITY: `cfFilterPWGToRaster()`: Reject overflowing expanded rows and
  output dimensions that overflow `cupsBytesPerLine` (Issues #192, #193,
  #194, Pull requests #210, #316).

  (GHSA-35x6-5h4f-793w, GHSA-c4q9-r5vx-6vvh, GHSA-ffhv-w972-w9f5)

- SECURITY: `cfRasterPrepareHeader()`: Check the log function before
  emitting the input-format debug messages, to prevent a NULL function
  pointer dereference (Pull request #306).

  (GHSA-7wvh-xwh2-vhgg)

- SECURITY: `cfGetURI()`, `cfCatalogLoad()`: Guard the HTTP(S) URI scheme,
  timeout and download size, and reject special files when loading message
  catalogs (Pull request #437).

  (GHSA-5jm9-vvr3-3qx3)

- SECURITY: `cfFilterTextToText()`: Guard the page buffer writes and flush
  the page on form feeds, to prevent a page buffer overflow caused by the
  form feed handling (Pull request #448).

  (GHSA-fw4g-9rq5-9v9v)

- SECURITY: Font embedding: Round the allocation of the glyph table of
  OpenType fonts to a 4-byte boundary (Pull request #476).

  (GHSA-fpvq-9782-jr96)

- SECURITY: Color management: Validate the argument types of colord's
  D-Bus replies before unpacking strings (Pull request #477).

  (GHSA-3fpw-82j5-x94q)

- SECURITY: Image filters: Bound the EXIF buffer read and validate
  `fseek()`/`ftell()` in `find_bytes()` (Pull request #478).

  (GHSA-c4pg-2cmc-r2r9)

- `cfFilterBannerToPDF()`: Restrict template paths to the trusted data
  directory, so that a job cannot make the filter read arbitrary files as
  banner template (Issue #181, Pull request #389).

- Image filters: Cap PNG dimensions to avoid memory exhaustion
  (OCU-01-016), prevent integer overflows of the page count and raster
  lines, check TIFF scanline reads, do not read an uninitialized byte
  after the EXIF data, check the maximum dimensions also for flipped
  images, prevent a stack buffer overflow with long page size names in
  `cfFilterImageToPDF()`, keep modified tiles in the image cache when the
  cache file I/O fails, do not lose a lone cached tile from the tile list,
  and fixed several unchecked allocations, leaks and the image cache
  limits (Issues #182, #183, #184, #215, Pull requests #216, #264, #305,
  #310, #311, #324, #326, #330, #404, #412, #416, #419, #492, #563, #607,
  #609, #632).

- `cfFilterImageToRaster()`, `cfFilterImageToPDF()`: Honor the `position`
  option with `print-scaling=none`, open JPEG files which have no APPn
  segment, apply the Exif orientation of JPEG images, read the resolution
  of JPEG, PNG and TIFF files correctly, also the Exif resolution of JPEG
  files larger than 5 MiB, ignore a zero EXIF resolution instead of
  printing an empty job, use a gamma of 2.0 by default for 1-bit output of
  `cfFilterImageToRaster()`, as it was much too dark, print black as black
  only, and blue and green without extra light ink dots, in planar 1-bit
  output of `cfFilterImageToRaster()`, do not swap collated and uncollated
  copies there when `multiple-document-handling` is set, do not print CMYK
  TIFF images as black pages, read every TIFF scanline and unpack 2- and
  4-bit RGB TIFF samples correctly, strip the alpha byte of JPEG-XL images
  before color conversion, ask libjxl for sRGB output so that lossy
  JPEG-XL images with other color profiles do not print too dark, deliver
  the whole printable area with CUPS Raster output, also for unscaled
  images, composite transparent pixels of PNG images on white for all
  color types and bit depths, compute every channel from the original
  pixel and keep neutral grays when applying the `saturation` and `hue`
  options, apply the density to the ink when converting CMYK to grayscale,
  move images lying completely in the unprintable margin to the edge of
  the printable area instead of losing them, cut partly hidden images on
  the correct side, start every copy of a two-sided job on a new sheet,
  print all collated copies and honor all `reverse-order` values of
  `page-delivery` in `cfFilterImageToPDF()` and let it choose landscape
  only if the image gets larger this way, and fixed vertical flipping and
  cropping at tile edges when zooming images (Issues #116, #172, #495,
  #510, #536, #575, #588, #650, #654, cups-filters issues #602, #666, Pull
  requests #280, #302, #318, #322, #325, #334, #388, #421, #434, #456,
  #466, #480, #511, #512, #538, #548, #556, #567, #576, #587, #589, #598,
  #610, #614, #634, #643, #651, #653, #656).

- `cfFilterTextToText()`: Guard the page size against overflow
  (OCU-01-029), fixed an out-of-bounds read during word wrapping, do not
  split words there before non-ASCII characters, check the page buffer
  allocation, write the buffered pages to the output with reverse output
  order or collated copies, print every copy of uncollated copies, do not
  lose the text after characters which the printer's encoding does not
  have, and restore the default tab width (Issues #179, #180, #468, Pull
  requests #248, #283, #320, #418, #469, #542, #592, #658).

- `cfFilterPDFToPDF()`: Fixed page size and rotation handling: honor the
  page's own /Rotate when copying its content and turn /Rotate pages the
  right way, keep the page size of pages flattened for annotations and
  honor `print-scaling=none` on them, rotate content whose orientation
  does not match the page, normalize page boxes given by any two opposite
  corners and skip empty ones, set the MediaBox when resizing pages, keep
  the page sizes of documents with mixed page sizes when no page size is
  requested, preferring the loaded paper, put the pages on the sheet in
  the orientation in which the printer lists its size, and do not cut off
  portrait pages printed with `landscape`, with tests (Issues #258, #574,
  Pull requests #269, #292, #331, #360, #390, #395, #428, #431, #459,
  #546, #591, #595).

- `cfFilterPDFToPDF()`: Fixed duplex and copies: start every copy of a
  two-sided job on a new sheet, mark the padding slot as blank, add the
  missing blank page to duplex jobs in reverse order and give blank pages
  the size of the other side of the sheet, honor `data->copies`, do not
  add a blank back side to one-page documents, and repeat the pages for
  uncollated copies (Issue #227, Pull requests #228, #332, #392, #452,
  #453, #597).

- `cfFilterPDFToPDF()`: Read `job-sheets` as "start,end" and use the CUPS
  job title on banners, so that queues with `JobSheets none none` do not
  get banner pages any more (Issue #262, Pull request #297).

- `cfFilterPDFToPDF()`: Annotation and form handling: Fixed the position
  of scaled and NoRotate annotations when flattening them, keep
  annotations without an appearance from aborting the job, exclude hidden
  annotations, preserve supplied widget appearance streams, copy the first
  page's resource dictionary entries individually, fix skipping of literal
  strings and inline image data when mapping resource names, escape form
  field values in appearance streams, print check boxes, radio buttons,
  buttons, and signatures of forms with the /NeedAppearances flag and form
  fields which inherit their properties from their parents, copy the fonts
  of form fields into the output PDF, free the annotation buffers,
  separate content streams when merging them, and fixed the resource
  merging of form widgets (Issues #246, #293, #481, Pull requests #255,
  #333, #378, #386, #387, #482, #521, #522, #545, #551, #561, #644).

- `cfFilterPDFToPDF()`: Robustness: Fail on unreadable page content
  streams, clean up on error paths, report `pdfioPageCopy()` failures of
  `cfPDFDuplicatePage()`, fixed several out-of-bounds accesses and
  unchecked allocations, and moved the option parsing into `ipp-options.c`
  (Issues #175, #176, #189, Pull requests #278, #335, #354, #361, #362,
  #379, #429, #445, #449, #493).

- Job options: Accept `fit-to-page`, `crop-to-fit` and `mirror-print` (as
  alias of `mirror`) again, accept page ranges like "-3" and "6-" and do
  not limit the number of page ranges, map the PPD duplex choices
  `DuplexNoTumble`/`DuplexTumble` to `sides`, honor the
  `page-left`/`-right`/`-top`/`-bottom` margin options and the
  `media-*-margin` options also outside `media-col`, and fixed parsing of
  "overrides" when built against CUPS 2.4 and of the output order and
  booklet options (Issues #239, #308, Pull requests #240, #314, #328,
  #397, #398, #399, #401, #408, #420).

- `cfFilterPDFToRaster()`: Fixed color spaces, blank rows, 1-bit output
  polarity, rows narrower than the page, banded output, and 1-channel and
  16-bit color, render the CropBox of the pages, only render the printable
  area for CUPS Raster output, read the pdftopdf comments from the
  temporary file, so that hardware copies get printed, set the log
  function in the document data, return an error when pdftoppm or writing
  a page fails, wait for the killed pdftoppm process when the job is
  canceled, free the document data, and reject output dimensions which
  overflow `cupsBytesPerLine` (Pull requests #315, #391, #444, #566, #593,
  #613, #627, #646, #664).

- `cfFilterGhostscript()`: Enable anti-aliasing for raster output, use
  `sgray.icc` for the 8-bit gray raster-only PDF device, serialize raster
  integer parameters as signed, write PWG Raster when `media-class` asks
  for it, use the closest resolution the printer supports for PCLm output,
  close the pipes on errors and wait for the killed processes when the job
  is canceled, and handle failures to start the processes, all also in
  `cfFilterMuPDFToPWG()`, prevent integer overflows when comparing printer
  resolutions, also in `cfCompareResolutions()`, use `execve()` instead of
  `execvpe()`, count the pages of PostScript input at 300 dpi, as at the
  default 4000 dpi this could take minutes, fall back to another page
  count method if the 1x1 bounding box one fails, do not override
  /Interpolate of images in the document, and do not shrink the first page
  of Adobe Reader PostScript (Issues #111, #218, #222, cups-filters issues
  #621, #848, Pull requests #225, #281, #396, #413, #430, #436, #446,
  #494, #565, #568, #577, #583, #660).

- Raster output: Give `FastGray` 1-bit output and let `ColorModel` take
  priority over the printer default, use black (DeviceK) for printers
  which only support `black_N` raster types, keep grayscale when a PWG
  Raster printer also supports 1-bit output, turn the back sides in PWG
  Raster output as the printer asks for with
  `pwg-raster-document-sheet-back`, fixed the pixel order in
  `cfPackHorizontal2()`, fixed wrong single pixels in white and solid
  areas when dithering to 1 bit and the random variation of the error
  diffusion in `cfDitherLine()`, default to automatic color mode when none
  is given in `cfRasterSetColorSpace()`, reject output dimensions which
  overflow `cupsBytesPerLine` in `cfRasterPrepareHeader()` and
  `cfRasterSetColorSpace()`, honor the default print quality of the
  printer when choosing the color depth, match the requested rendering
  intent correctly with the ones the printer supports, reject more
  channels than supported in `cfCMYKNew()`, ignore `cfCMYKSetCurve()`
  points outside 0.0 to 1.0, which were written outside the lookup tables,
  fixed the blue weight in the color interpolation of `cfRGBDoRGB()`, use
  all samples of RGB profiles with any cube size, let
  `cfJoinResolutionArrays()` reset the pointers to the first array and
  default resolution when taking them over, so that the caller cannot free
  them twice, and removed unnecessary NULL checks (Issues #298, #350,
  #523, #534, #655, Pull requests #286, #342, #344, #351, #498, #508,
  #526, #564, #572, #608, #611, #617, #620, #621, #622, #628, #657).

- `cfFilterPWGToPDF()`, `cfFilterPWGToRaster()`, `cfFilterPCLmToRaster()`,
  `cfFilterRasterToPWG()`: Fixed PCLm image processing and MediaBox
  reading, read the color space of PCLm images from the image instead of
  the page, reject PCLm pages with short image streams or unsupported
  /Rotate values, reject invalid resolutions and strip heights, validate
  `cupsBytesPerLine` and the 16-bit byte swap, initialize the PCLm filter
  data before use, fixed the PCLm page generation and strip handling of
  `cfFilterPWGToPDF()`, really encode the PCLm strips when RLE or JPEG
  compression is used, do not crash in `cfFilterPWGToRaster()` without log
  function and use the correct line size there for banded color output,
  place the image strips as the page content tells and support strips with
  different color spaces in `cfFilterPCLmToRaster()`, prevent integer
  overflows there with large pages and invalid placement values, draw PCLm
  pages at the resolution of the raster instead of the printer's default,
  free the raster data of each page after writing it, with a color profile
  do not invert sGray rasters and do not apply the 8-bit conversions to
  other color depths, write a valid ICC color space on every page, embed
  each ICC profile only once per document and fix its lifecycle, apply the
  `CrossFeedTransform` and `FeedTransform` of the PWG Raster header in PDF
  output, write the PDF output directly as PDF 1.7, report failures while
  copying the generated PDF, read partial lines in `cfFilterPWGToRaster()`
  as required by CUPS 2.4.11 and fail on oversized page sizes and when the
  input data ends early, fail when `cfFilterPCLmToRaster()` cannot open
  the PDF, stop `cfFilterRasterToPWG()` on canceled jobs, fixed the Q
  operator typo, and check allocations (Issues #165, #166, #173, #177,
  #185, #186, #191, #474, #487, #516, #524, #525, Pull requests #208,
  #211, #266, #276, #277, #288, #289, #295, #317, #349, #365, #372, #373,
  #414, #425, #432, #443, #447, #455, #475, #485, #489, #513, #517, #527,
  #528, #562, #582, #599, #604, #618, #623, #626, #633, #636, #639, #648,
  #649, #663).

- `cfFilterTextToPDF()`: Skip fonts with no glyphs for the charset range
  and fonts which cannot be embedded, fixed a crash in the CID font /W
  array, the table checksum and byte shifts in font embedding, the merging
  of the table indices of OpenType fonts, the bounds checks of cmap
  subtable headers and the post table, the subset tags in font names,
  prevent an integer overflow with invalid table lengths, reject zero
  unitsPerEm and numberOfHMetrics values, check the pretty-print header
  text allocation, highlight braces and comments in the correct column of
  multi-column pretty-print output, keep the text after a four-byte UTF-8
  character instead of dropping it, keep the line break after a truncated
  UTF-8 sequence, and fixed out-of-bounds reads with invalid UTF-8 titles
  and in keyword highlighting (Issues #178, #195, #196, #197, #224, Pull
  requests #267, #268, #273, #303, #306, #356, #358, #359, #417, #441,
  #483, #504, #505, #506, #507, #530, #557, #602, #603, #606).

- `cfFilterBannerToPDF()`: Preserve indirect page resources, close the
  output stream so that the PDF is not truncated, squeeze info lines which
  are wider than the page, leave the copies of the job to the filters
  after it, fix the `localtime()` check, and fixed log calls and memory
  leaks (Issue #212, Pull requests #249, #256, #345, #433, #543, #601,
  #637).

- `cfIEEE1284NormalizeMakeModel()` and device ID parsing: Prevent a
  pointer underflow with a blank manufacturer or model, keep the last
  field without trailing semicolon, clamp a byte count, and fixed makes
  with a space in their name (Pull requests #312, #313, #323, #329).

- `cfResolveURI2()`: Do not modify the service type while reading the
  results of `ippfind`, do not read past the end of a result line without
  a host name, and close the pipe and wait for the sub-process on errors
  (Pull requests #594, #619).

- `cfCatalogLoad()`, `cfCatalogLookUpOption()`: Do not lose the
  translation after an untranslated entry, and use the general catalog if
  the printer's catalog has no text for the option itself (Pull request
  #640).

- `cfFilterPDFToPDF()`, `cfFilterPWGToPDF()`, `cfFilterMuPDFToPWG()`,
  `cfFilterPCLmToRaster()`: Close the input and output file descriptors
  when done, like all the other filter functions, so that a caller passing
  a pipe gets the end of the data, fixed file descriptor leaks and double
  closes on errors in all filter functions and the case of input and
  output being the same descriptor, send all messages of
  `cfFilterPDFToPDF()` and `cfFilterPWGToPDF()` to the log function of the
  caller instead of the standard error output, and let
  `cfFilterPDFToPDF()` check before each output page whether the job got
  canceled and stop then, with CI tests `test-filter-core` and
  `test-pdftopdf-cancel` (Pull requests #471, #472, #473, #569, #600).

- `cfFilterExternal()` and filter chains: Use the "WARNING:" prefix for
  warnings in `cfCUPSLogFunc()`, so that CUPS logs them as warnings, and
  write each log line with one call, so that lines of different processes
  do not get mixed, handle partial writes when staging non-seekable input,
  pass on the exit status of the backend, so that a job canceled at the
  printer is not reported as failed, check for cancellation in the
  `cfFilterChain()` wait loop and fail the chain when the job is canceled,
  stop and reap the remaining filter processes on cancel or timeout, stop
  the external program when `cfFilterExternal()` is canceled, as it
  continued to send the canceled job to the printer, flush stdio before
  forking in `cfFilterChain()` and `cfFilterPOpen()`, close the pipe when
  forking fails and treat file descriptor 0 as valid in `cfFilterPOpen()`,
  handle a NULL `cfCUPSIsCanceledFunc`, reject invalid MIME types in
  `cfFilterUniversal()` and let it generate raster, PCLm, and
  `application/vnd.cups-pdf` output also without Ghostscript, wait only on
  spawned child PIDs, also in `cfFilterGhostscript()`,
  `cfFilterMuPDFToPWG()` and `cfResolveURI2()`, free joined job options
  after use, don't crash on NULL fields of `cf_filter_data_t`, and fixed
  several unterminated strings and unchecked allocations, also in the
  color management, `cfFilterMuPDFToPWG()` and the reading of JPEG-XL
  files (Issues #144, #486, #533, #584, Pull requests #321, #336, #343,
  #347, #348, #352, #353, #363, #369, #411, #422, #427, #440, #454, #457,
  #479, #488, #532, #540, #578, #581, #585, #605, #629, #638, #645, #662).

- Media: Preserve the per-size margins when generating media choices, keep
  several non-standard page sizes of a printer apart in
  `cfGenerateSizes()`, so that they do not get lost or get the margins of
  each other, and keep the minimum custom size in the search modes of
  `cfGenerateSizes()` (Issue #89, Pull requests #364, #539, #659).

- CI: Added an ASan+UBSan build and test workflow, a job matrix regression
  test for `pdftopdf`, least-privilege permissions for the workflows, test
  fixes for CUPS 3, consolidated the regression tests for the filter core
  (filter chains, file descriptors, running as another user), font
  embedding, CMYK, `cfFilterPWGToPDF()`, and `cfFilterPCLmToRaster()`, and
  made the OCR test run reliably (install the Tesseract language data,
  find libcups3, skip if Ghostscript cannot produce the input) (Pull
  requests #211, #367, #424, #426, #450, #451, #518, #631, #641, #642).

- Build system: PDFio 1.6.7 now required, minimum version kept in one
  place, pdfio added as public `Requires` and all private link
  dependencies listed in `libcupsfilters.pc`, and `test_text_lorem.txt`
  only generated for `make check` (Issue #213, Pull requests #219, #346,
  #385, #394, #535).

- Documentation: Added `make apihelp` target to generate the API docs with
  codedoc, fixed the doc comments, hid internal symbols, and added the
  script which generates the PNG test images, with a description in
  `README.md` (Pull requests #243, #410, #580).


## CHANGES IN V2.2.1 (11th August 2026)

- Build system: Do not require C++ compiler any more, we use only regular
  C now
- Build system: Remove poppler-cpp checks, we have replaced libpoppler use by
  PDFio
- Build system: Get `CUPS_DATADIR` from the `.pc` `cups_datadir` variable,
  not from `$prefix/share/cups` (wrong under an arch-specific CUPS prefix);
  fallback kept (Issue #201, Pull request #204).
- Build system: Ensure gen-lorem-text test supports out of tree builds, creating needed directory (Pull  request #205).
- CI test `test-pdftoraster-copy-height`: Include the C source file in the `make dist` release tarballs, make it testing the actual library code, use ASan (Issue #200, Pull request #204, #206)
- CI test `test-pclm-overflow.sh`: Skip (exit 77) when AddressSanitizer is unavailable (Issue #200, Pull request #204).


## CHANGES IN V2.2.0 (6th August 2026)

- Eliminated the use of C++ in libcupsfilters, to get all regular C
  - Replaced QPDF by PDFio as PDF manipulation library in libcupsfilters.
    Modified the filter functions `cfFilterPDFToPDF()`,
    `cfFilterPCLmToRaster()`, `cfFilterPWGToPDF()`, `cfFilterBannerToPDF()`.
    Also turned the code from C++ into C.
  - In `cfFilterPDFToRaster()` replaced use of libpoppler by using PDFio and
    also the external executable `pdftoppm` of poppler-utils, Also here turned
    C++ code into C.
  - Made sure that the API/ABI of libcupsfilters did not change
  - Also added extra CI tests via `cupsfilters/test-filter-cases.txt`.
  - PDFio 1.6.4 now required for building libcupsfilters.
    Older versions have bugs.
  - GSoC 2024 project of Uddhav Phatak:
    https://medium.com/@uddhavphatak/gsoc-2024-final-report-the-refactor-report-a46756e9d6ce
  - Thanks, Uddhav, for your excellent work!
  - Pull requests #71, #101, #103, #105, #115, #124, #146, #154, #171

- Non-Latin language input support for `cfFilterTextToPDF()`
  - Removed `FC_MONO` constraint to allow proportional fonts. Some languages
    have non-monospaced scripts and now they can correctly load their intended
    fonts.
  - Default to UTF-8 when charset metadata is missing. `cfFilterTextToPDF()`
    expects UTF-8 input by default now.
  - Add Devanagari Unicode range to utf-8 charsets
  - Thanks to Shreyansh Tiwari
  - Pull requests #120, #140, #141

- Added JPEG‑XL Support to libcupsfilters.
  Now jobs in the high-quality JPEG-XL image format can be sent directly to
  CUPS and cfFilterImageTo...() filter functions read and convert these files.
  Winter of Code 4.0 project by Titiksha Bansal. Thanks a lot.
  (Pull request #82)

- Print quality improvements
  - In `cfFilterGhostscript()` introduced `cupsHalftoneType` dithering
    algorithms.
    Controlled with `halftone-type` job option or `cupsHalftoneType` PPD
    option. Added stochastic halftoning, bi-level threshold, and an algorithm
    from foo2zjs, 8x8, genordered, and spot from PDF (Pull request #92, #160)
  - Added user-settable gamma parameter and remove
    Ghostscript's default one.
  - Fixed 1-bit mono dithering of 100% black pixel.
    Prevents white holes in the text
  - Thanks to ValdikSS

- CI: Implemented complete GitHub Actions pipeline (Build, Unit tests, CodeQL,
  Cppcheck)
  - GitHub workflow for CI added
  - Static analysis (CodeQL, Cppcheck)
  - Build and unit tests multiple architecture (x86 64-bit, ARM 64- and 32-bit,
    and RISC-V 64-bit) and for different CUPS versions (2.4.x, 2.5.x, 3.x).
    Tests on 12 combos
  - Emulations used for ARM 32-bit and RISC-V
  - Use `make check` and also Debian's autopkgtests as unit tests
  - Workflows optimized with caching and
    parallel jobs
  - Fixed several issues disovered with the added static analysis
  - Part of Rohit Kumar's GSoC 2026 project. Thanks a lot.
  - Pull requests #132, #133, #134, #135, #137, #157, #158, #159

- CI: Improvements of unit tests
  - Add malformed PDF testcase for `pdftopdf` validation
    (Pull request #131)
  - Added UTF-8 non-Latin regression coverage for Cyrillic, Greek, Arabic
    (Pull request #129)
  - Let `testfilters` just go through all lines of test cases instead of using
    line count as a parameter (Pull request #128)
  - Add optional manual `FilterChain()` support to `testfilters`.
    Manually providing a filter chain is optional, if not supplied, it is set
    automatically as before (Pull request #122)
  - Added a deterministic build-time multipage UTF-8 lorem generator
    (Pull request #119)
  - Thanks to Shreyansh Tiwari

- Fixed (crasher) bugs found in security audit by 7ASecurity
  - Crash from wrong tag `*-supported`/`*-default` attributes, in the
    `cfIPPAttrEnumValForPrinter()` function. Check IPP tags (data types) to
    avoid NULL derefences
    (OCU-01-001, Issue #149, pull request #162)
  - Crash from wrong-tag driverless IPP attributes.
    `cfGetBackSideOrientation()` and `cfGetPrintRenderIntent()` look up
    several IPP attributes. Also here check tags/data types to avoid NULL
    derefences
    (OCU-01-003, Issue #163, pull request #164)
  - Thanks to Aayush Kumar

- SECURITY: Out-of-bounds write in `cfFilterPDFToRaster()` if PDF has too
  large page dimensions.
  Crop dimensions to maximum allowed by standard, 14400x14400pt, 200x200in,
  5x5m, if needed.

  (CVE-2025-64503)

- SECURITY: Vulnerabilities by image input with wrong color
  space/depth/bits-per-pixel combo.
  - Fix heap-buffer overflow write in `cfImageLut`
  - Reject color images with 1 bit per sample
  - Reject images where the number of samples does not correspond with the
    color space
  - Reject images with planar color configuration
  - Reject images with vertical scanlines

  (CVE-2025-57812)

- SECURITY: `cfFilterImageTo...()`: Added error handling for libpng and
  libjpeg function calls to avoid the process being aborted.
  (Pull request #168, #169)

  (CVE-2026-64612)

- SECURITY: Fix possible infinite loop when parsing device IDs, also avoid
  empty device IDs
  (Pull request #170)

  (CVE-2026-64611)

- Fixed heap buffer overflow in bilinear zoom of images
  (Issue #142, pull request #143)

- Out-of-bounds read in `NormalizeMakeModel` when manufacturer name too long
  (Issue #136, pull request #139)

- Use ColorModel or output-mode if there's no print-color-mode
  (Issue #126, pull request #127)

- Fix cache thrashing for large images when cropping them
  (Pull request #106)

- Fix for potential heap-buffer-overflow when reading TIFF images with more
  than one sample per pixel
  (Issue #107, pull request #108)

- Unified return value of TIFF related functions to -1

- When zooming images check whether X and Y size dimensions are not zero
  (Pull request #86)

- `pdftoraster`, `gsto...`, `mupdftopwg`: Fix NULL-pointer dereference when
  parsing `%%PDFTOPDF...` comments
  (Pull request #94)

- `pdftoraster`: Check result of `render_page()` as it may return NULL if the
  page is not properly constructed
  (Pull request #95)

- `imagetopdf`: convert custom media size `min_width` and `min_height` to
  points
  (Issue #87, pull request #93)

- `cfFilterChain()`: Initialize return value to 0.
  In some cases the function exits with non-zero status when all filters
  exit with no errors (zero status).

- Fixed Deadlock in filter chain When one filter fails
  (Issue #32, pull request #85)

- cfFilterTextToPDF(): Let all Arabic characters be rendered right-to-left
  (Issue #84)

- Fix build with libcups3
  - Add additional changed function `cupsParseOptions()`
  - Only define struct `cups_media_s` if running a version older then
    CUPS 2.5.x
  - Update `testfilters.c` to use CUPS 3.0 API with compatibility shim for
    CUPS 2.x and older. Given that this is an end-user program, we don't want
    to include `libcups2-private.h`. Also tweaked Makefile to link against
    proper CUPS library.
  - Removed unused reference to `cups/backend.h`.
  - Pull request #153

- Allow building without fontconfig.
  Controllable by `./configure` option. When building without fontconfig,
  `cfFilterTextToPDF()` gets no-op (to keep API)
  (Pull request #83)

- Build-time option for alternative CJK font name.
  `./configure` option `-with-cjk-fonts` sets alternative name
  (Pull request #96)

- Fix missing `sys/stat.h` include for Solaris (Issue #97, pull request #130)

- Use `/bin/sh` for `testfilters.sh` to avoid dependency on bash
  (Pull request #67)

- `cfFilterImageToPDF()`: Added extra debug log messages concerning page
  orientation
  (Pull request #102)

## CHANGES IN V2.1.1 (18th February 2025)

- Correct adding blank page when printing even/odd pages for manual duplex
  The "page-set" option with choices "even" and "odd" is designed for
  doing manual duplex, by printing the odd pages first, turning the
  printed pages over and put them back into the input tray and then
  print the even pages. If the total number of pages is odd, a blank
  page needs to get added. This chnage does corrections to make this
  work correctly (cups-filters issue #541).

- Do not default to input page size Letter when job format defines page sizes
  For input formats which define the absolute size dimensions for each
  page (PostScript, PDF, CUPS/PWG/Apple Raster) we do not default to
  US Letter if no input page size is given (Issue #68, pull request
  #69).

- Fix transferring error exit status from children in filter functions
  The Ghostcript and MuPDF filter functions did not transfer error
  exit codes from the called command line utilities and returned the
  successful exit code from another called utility instead (Issue #76,
  pull request #77).

- bannertopdf.c: Fix segfault when printing banners/test page
  (Pull request #80)

- Fix issues reported by OpenScanHub
  Open source static analyzer OpenScanHub found several issues
  regarding resource leaks, security, buffer overflows etc. which are
  fixed now. libcupsfilters passes sanity testing with the changes
  (Pull request #79).

- Update testfilters.c to resolve issues with different build directories
  (Issue #66, pull request #74)


## CHANGES IN V2.1.0 (17th October 2024)

- `cfGetPrinterAttributes5()`: Validate response attributes before return
  The IPP print destination which we are querying can be corrupted or
  forged, so validate the response to strenghten security. Fixes
  CVE-2024-47076.

- Include `cupsfilters/testfilters.sh` in release tarball
  `check_SCRIPTS` is not automatically included, has to be added to
  EXTRA_DIST.


## CHANGES IN V2.1b1 (14th August 2024)

- Added support for libcups3 (libcups of CUPS 3.x)
  With these changes libcupsfilters can be built either with libcups2
  (libcups of CUPS 2.x) or libcups3 (libcups of CUPS 3.x).

- Fix obsolete constant name so that build with libcups of CUPS 2.5.x works
  Replaced `HTTP_URI_OK` by `HTTP_URI_STATUS_OK` (Issue #36)

- Always use sRGB/sGray if driver is PWG/URF and RGB/Gray is requested
  PWG Raster and Apple Raster (URF) are for driverless printing abd
  require the sRGB and sGRay standard color profiles (Pull request
  #51).

- `raster_base_header()`: Several fixes on color space selection
  Internal (static) function to create a CUPS or PWG Raster header
  from scratch, without using data of a PPD file, only IPP attributes
  and command line options. Fixes are done to make sure a monochrome
  color space is used for monochrome printers, the actual color space
  seletions (if supported) is used for PWG Raster, not always sRGB
  8-bit, and DeviceN can be selected also without specifying the depth
  (Issue #38).

- Fix content data stream concatenation mangling output in `cfFilterPDFToPDF()`
  In `cfFilterPDFToPDF()` add newline after each content stream in
  `::provideStreamData`. When concatenating the data streams for the
  page's contents, add a new line at the end of each data stream to
  avoid cases where the concatenation might result in a corruption
  (Pull request #56).

- `cfCatalogLoad()`: Fix incorrect `strncpy()` limit calculation
  Preserve the new allocated size in a variable and use it instead of
  `sizeof()` (Pull request #49).

- Remove redundant data type definition in `libcups2-private.h`
  (Pull request #44)

- `pdf-cm.cxx`: Fix possible integer overflow
  (Issue #42, Pull request #43)

- `cfImageCMYKToCMY()`: Fixed copy-and-paste error
  (Issue #41)

- Fix compilation with clang and libc++
  Define `_GLIBCXX_THROW` to empty for C++ 11 and newer.
  (Issue #35, Pull request #47)

- Fix warnings reported by clang 17
  (Pull request #48)

- Added test programm for the filter functions to the build tests
  In the GSoC 2023 Pratyush Ranjan created a program for CI/build/unit
  testing which runs filter tasks defined in a table, by input files,
  input and output file formats, and options settings and checks
  whether they got correctly executed. This allows easily adding test
  cases from bug reports to avoid regressions (similar to
  Ghostscript's CI tests). This program is now incorporated and added
  to the tests run by `make check`, so that it gets commonly used as
  CI test, especially also when distros package libcupsfilters (Pull
  request #58).

- pkgconfig: Add '-I${includedir}' to Cflags
  This way, includes prefixed with the "cupsfilters/" directory path
  also work. Especially libppd build also without problem when
  libcupsfilters is installed in a non-default path (Pull request #57).

- `.gitignore`: Ignore temporary files created by the build tests

- Convert `INSTALL` to `INSTALL.md`
  (Pull request #45)

- `INSTALL.md`: Updated dependencies
  We also need: gettext, libcups2-dev, libqpdf-dev (Pull request #59)

- `Install.md`: Tell that we have `make check` for build testing
  (Pull request #59)

- Added GitHub workflow for Canonical Open Documentation Academy
  OpenPrinting is participating in Canonical's [Open Documentation
  Academy](https://github.com/canonical/open-documentation-academy/),
  as an organization in need of documentation. The workflow is still
  experimental and servs for auto-forwarding documentation-related
  issues.


## CHANGES IN V2.0.0 (22th September 2023)

- `cfFilterUniversal()`: Support `application/vnd.cups-postscript`
  Some filters (like `hpps` from HPLIP) produce this MIME type, so if
  the client uses a classic driver/Printer Application and the server
  IPP Everywhere, jobs fail because the library is not able to find a
  suitable conversion (Pull request #31).

- `CHANGES.md`: Added reference to Chromium bug report.

- `INSTALL`: We need Ghostscript 10.01.1 to get all changes for Raster
  output


## CHANGES IN V2.0rc2 (20th June 2023)

- Ignore unsupported resolution values when preparing a Raster header
  via `cfRasterPrepareHeader()` function, to avoid rasterization with
  wrong resolution (Issue #29, Ubuntu bug: #2022929, Chromium issue
  #1448735).

- `cfRasterPrepareHeader()`: When taking default resolution from
  `urf-supported` printer IPP attribute, use first value (lowest) of
  the list, to match the `ppdLoadAttributes()` function of libppd.

- `cfIPPAttrResolutionForPrinter()`: List of resolutions is not
  `IPP_TAG_RANGE`, corrected the search to use `IPP_TAG_ZERO`.

- `cfIEEE1284NormalizeMakeModel()`: Do not consider "XPrinter" as made
  by Xerox, only "XPrint" is (OpenPrinting CUPS pull request #506).

- `INSTALL`: Recommend QPDF 11.4.0 as it fixes loss of content filled
  into interactive forms as (Issue #28).

- `INSTALL`: Fixed some typos.


## CHANGES IN V2.0rc1 (11th April 2023)

- Many fixes for control of page orientation, printing text in
  landscape, image scaling fixes

- Make orientation-requested work correctly In the filter functions
  cfFilterImageToRaster(), cfFilterImageToPDF(), cfFilterTextToPDF(),
  and cfFilterPDFToPDF() supplying the attributes
  orientation-requested or (no)landscape do the expected, rotating
  content 0/90/180/270 degrees

- Auto-rotation is always done in the printer's default direction, +90
  or -90 degrees as described by the
  landscape-orientation-requested-preferred IPP attribute or by the
  "*LandscapeOrientation: ..." PPD keyword (via libppd).

- The ppi attribute works correctly now,no cropping and using more
  than one sheet if the image gets too large.

- If ore than one image-scaling-related attribute is supplied, only
  the one with the highest priority is used, no mixing with unexpected
  results.

- Default is always print-scaling=auto.

- cfFilterTextToPDF() is now capable of printing text in landscape
  layout, controlled by the orientation-requested and landscape
  attributes.

- The prettyprint attribute of the cfFilterTextToPDF() now uses wider
  margins for binding/stitching/punching as originally designed. If
  the printer has even wider margins this is taken into account.

- cfFilterImageToRaster(), cfFilterImageToPDF(), cfFilterTextToPDF(),
  and cfFilterPDFToPDF() all work now correctly also with no printer
  attributes/capabilities supplied a all, and also with and without
  supplying a page size. With PDF input the input page sizes are used
  if applicable. As last mean we resort to US Letter page size (Issue
  #26).

- The cfFilterUniversal() filter funtion now considers the output of
  cfFilterImageToPDF() correctly as application/vnd.cups-pdf and not
  as application/pdf, avoiding duplicate application of margins or
  rotation.

- cfFilterImageToRaster() now produces 16-bit-per-color output if
  requested by the job/printer, and does not output a blank page any
  more (Issue #25, pull request #22).

- On 1-bit dithered output white got a grid of dots
  An off-by-one bug in cfOneBitLine() made white areas appear with a
  grid of black dots (1 per 16x16 square). This corrected now (Issue
  #20).

- DNS-SD device URI resolution: Cleaned API for upcoming libcups3
  support For resolving DNS-SD-service-name-based device URIs for IPP
  printers as CUPS uses them, libcups2 does not offer any useful API
  and we therefore ended up implementing 2 workarounds. As libcups3
  has an API function for it we have adapted our API for its use
  (libcups3 support will get actually added in version 2.1.0).

- Cleaned up the image scaling and rotation code in
  cfFilterImage...(), removing duplicate code and doing some
  simplification.

- cfFilterImageToPDF() could crash when an image could not get loaded
  and print-scaling was set to fill or none, as a part of the image
  processing was not covered by the NULL check.

- cfFilterUniversal(): Added NULL checks for parameters, so that the
  function can get called without parameters.

- Added "-std=c++17" C++ compiler flag (Pull request #18) Needed to
  build libcupsfilters with QPDF 11.

- Removed unneeded #include entries of libcups


## CHANGES IN V2.0b4 (23rd February 2023)

- Do not free `cf_image_t` data structure in `_cfImageZoomDelete()`
  (cups-filters issue #507)
  The library-internal `_cfImageZoom...()` API does not create the
  `cf_image_t` data structure, so it should not free it, to avoid
  double-free crashes. This made the `cfFilterImageToRaster()` filter
  function (`imagetoraster` CUPS filter) crash.

- `cfImageOpenFP()`: Removed leftover `HAVE_LIBZ` conditionals
  In the 3rd beta we have removed the dependency on libz from the
  build system as there is no explicit dependency on it in
  libcupsfilters. Having forgotten to remove `HAVE_LIBZ` from the
  conditionals in `cfImageOpenFP()` PNG images were rendered as blank
  pages. See cups-filters issue #465.

- Compatibility with QPDF 11 and later
  * Replaced deprecated `PointerHolder` with `shared_ptr` (PR #13)
  * `cfFilterPDFToPDF()`: Replaced deprecated QPDF function name
    `replaceOrRemoveKey` by `replaceKey`.
  * Set `CXXFLAGS="-DPOINTERHOLDER_TRANSITION=0"` to silence QPDF warnings.

- Coverity check done by Zdenek Dohnal for the inclusion of libppd in
  Fedora and Red Hat. Zdenek has fixed all the issues: Missing `free()`,
  files not closed, potential string overflows, ... Thanks a lot!

- `configure.ac`: Change deprecated `AC_PROG_LIBTOOL` for `LT_INIT` (PR #12)

- `INSTALL`: Explain dependencies (PR #10)


## CHANGES IN V2.0b3 (31st January 2023)

- cfFilterGhostscript(): Select correct ICC profile for PCL-XL.
  When using the cfFilterGhostscript() filter function to generate
  PCL-XL (PXL, PCL 6, Ghostscript output devices "pxlmono",
  "pxlcolor") output, always the color IPP profile srgb.c was used,
  also for monochrome output ("pxlmono") and this makes Ghostscript
  error out. Now we correctly select sgray.icc for monochrome output.

- cfGetPrinterAttributes(): Poll "media-col-database" separately if needed
  Some printers are not able to handle a get-printer-attributes
  request querying both the "all" group attribute and the
  "nedia-col-database" atrribute, so query the latter with a separate
  call in such cases.

- cfGenerateSizes(): Also parse the "media-col-ready" IPP attribute
  for page sizes and margins. This often reveals extra margin
  variants, like borderless.

- Removed public cfPDFOut...() API (cupsfilters/pdfutils.h)
  This API only makes sense if the API of fontembed is also public,
  but this we made private earlier.

- Build system, README.md: Remove unnecessary dependencies overlooked
  during the separation: zlib (only needed by libppd), Freetype (not
  needed any more after removal of pdftoopvp), Avahi and GLib (both
  only needed by cups-browsed). Thanks a lot, Zdenek Dohnal (Pull
  request #7).

- COPYING, NOTICE: Simplification for autotools-generated files
  autotools-generated files can be included under the license of the
  upstream code, and FSF copyright added to upstream copyright
  list. Simplified COPYING appropriately.

- COPYING, NOTICE: Added copyright year 2023

- COPYING, NOTICE, AUTHORS: Added Jai Luthra and Vikrant Malik

- Makefile.am: Include LICENSE in distribution tarball


## CHANGES IN V2.0b2 (8th January 2023)

- Manage page dimensions when no printer properties are given.
  If a filter function is called without printer IPP attributes
  (classic CUPS filter wrapper without PPD file) any page size/media
  attributes given are accepted, when no page dimensions are given, US
  Letter is used, and when no margins are given, non-zero default
  margins are used.

- cfFilterTextToPDF(): If no output page dimensions specified, use US
  Letter. Before, the page dimensions were set to 0x0, ending up with
  one empty page per character in the input file being produced.

- cfFilterPDFToPDF(): Initialize output page dimensions to easily
  identify if no dimensions were supplied, to fall back to default
  size Letter.  Otherwise we get invalid PDF output if we do not
  specify the output page dimensions (no printer IPP attributes) but
  need them (for print-scaling=fit/fill, numper-up, booklet).

- cfFilterGhostscript(): Never supply "-dDEVICEWIDTHPOINTS=0
  -dDEVICEHEIGHTPOINTS=0", if no page size got requested with the job
  (page dimensions are zero in raster header) skip these arguments so
  that Ghostscript uses the page dimensions of the input page.

- cfCatalog...() API: Add support to specify the UI
  language/locale. Before, the functions only served for getting
  English human-readable strings for options and choices of options,
  not translations in a requested language.  As the human-readable
  strings are taken from the translation tables of CUPS and also of
  IPP printers, language support is trivial, only adding a parameter
  to supply the desired language (in `xx` or `xx_YY` format) (PR #2,
  #3).

- cfCatalog...() API: Removed "const" qualifier from output string
  pointers as these strings get allocated by the functions.

- Let API header files catalog.h and ipp.h not include config.h.

- Fixed building libcupsfilters with and without libpoppler. By
  default, libpoppler is used, to not use it, supply the
  "--disable-poppler" option to "./configure".

- Without libpoppler the cfFilterUniversal requires Ghostscript to
  turn PDF input into any of the Raster formats, built with both
  "--disable-poppler" and "--disable-ghostscript", the universal
  filter function is not able to rasterize PDF.

- The cfFilterPDFToRaster() gets non-functional when building
  libcupsfilters without libpoppler. Calling it simply produces an
  error message in the log.

- Unnecessary "./configure" options for the former PDF-to-PostScript
  filter function (has moved to libppd as ppdFilterPDFToPS) which were
  forgotten during the separation, are removed now.

- All "AC_DEFINE" macro calls in configure.ac got corrected, setting
  the macros in config.h really to 1 after testing positive.

- libcupsfilters does not use glib, removed the check in configure.ac.

- libcupsfilters.pc.in: Added libqpdf under "Libs.private".

- Makefile.am: Include NOTICE in distribution tarball

- configure.ac: Added "foreign" to to AM_INIT_AUTOMAKE() call. Makes
  automake not require a file named README.

- Cleaned up .gitignore

- Tons of fixes in the source code documentation: README.md, INSTALL,
  DEVELOPING.md, CONTRIBUTING.md, COPYING, NOTICE, ... Adapted to the
  libcupsfilters component, added links.


## CHANGES IN V2.0b1 (17th November 2022)

- Introduced the filter functions concept converting filter
  executables into library functions with common call scheme, moving
  their core functionality into libcupsfilters and allowing easier use
  by Printer Applications. Common data about the printer and the job
  are supplied via a data structure, which is the same for each filter
  in a chain of filters. The data structure can be extended via named
  extensions.

- Converted nearly all filters to filter functions, only exceptions
  are rastertoescpx, rastertopclx, commandtoescpx, commandtopclx, and
  foomatic-rip. The latter is deeply involved with Foomatic PPDs and
  the others are legacy printer drivers. Filter functions which
  output PostScript are implemented in libppd.

- Converted CUPS' rastertopwg filter into the cfFilterRasterToPWG()
  filter function.

- Created new cfFilterPWGToRaster() filter function primarily to print
  raster input (PWG Raster, Apple Raster, images) to CUPS Raster
  drivers in driver-retro-fitting Printer Applications.

- Converted all filter functions to completely work without PPD files,
  using only printer and job IPP attributes and an option list for
  options not mappable to IPP attributes. For some filter functions
  there are also wrappers for a more comprehensive PPD file support in
  libppd.

- Added concept of callback functions for logging, for the filter
  functions not spitting their log to stderr.

- Added concept of callback functions for telling that a job is
  cancelled so that filter functions can return early. This change is
  to get more flexibility and especially to support the
  papplJobIsCanceled() of PAPPL.

- Added new streaming mode triggered by the boolean
  "filter-streaming-mode" option. In this mode a filter (function) is
  supposed to avoid everything which prevents the job data from
  streaming, as loading the whole job (or good part of it) into a
  temporary file or into memory, interpreting PDF, pre-checking input
  file type or zero-page jobs, ... This is mainly to be used by
  Printer Applications when they do raster printing in streaming mode,
  to run with lowest resources possible. Currently
  cfFilterGhostscript() and cfFilterPDFToPDF() got a streaming
  mode. In streaming mode PostScript (not PDF) is assumed as input and
  no zero-page-job check is done, and all QPDF processing (page
  management, page size adjustment, ...) is skipped and only JCL
  according to the PPD added.

- Added raster-only PDF and PCLm output support to the ghostscript()
  filter function. Note that PCLm does not support back side
  orientation for duplex.

- cfFilterPDFToPDF(): Introduced new "input-page-ranges" attribute
  (Issue #365, Pull request #444, #445).

- Added cfFilterChain() filter function to run several filter
  functions in a chain.

- Added filterPOpen() and filterPClose() functions which similar to
  popen() and pclose() create a file descriptor which either takes
  data to feed into a filter function or provides data coming out of a
  filter function.

- Added new cfFilterExternal() filter function which calls an external
  CUPS filter (or backend) executable specified in the parameters, for
  example a legacy or proprietary printer driver which cannot be
  converted into a filter function. Backends can be run both for job
  execution or in their discovery mode. The environment in which the
  external executable is running is resembling CUPS as best as
  possible.

- Added support for the back and side channels which CUPS uses for
  additional communication between the filters and the backend into
  the filter function infrastructure. Now filter functions can use
  these channels and also CUPS filters or backends called via the
  cfFilterExternal() function. Printer Applications can easily create
  the needed pipes via the new function cfFilterOpenBackAndSidePipes()
  and close them via cfFilterCloseBackAndSidePipes() and filter
  functions used as classic CUPS filters get the appropriate file
  descriptors supplied by ihe ppdFilterCUPSWrapper() function of
  libppd.

- Added the cfFilterUniversal() filter function which allows a single
  CUPS filter executable which auto-creates chains of filter function
  calls to convert any input data format into any other output data
  format. So CUPS can call a single filter for any conversion, taking
  up less resources. Thanks to Pranshu Kharkwal for this excellent
  GSoC project (Pull request #421).

- Added functions to read out IPP attributes from the job and check
  them against the IPP attributes (capabilities) of the printer:
  cfIPPAttrEnumValForPrinter(), cfIPPAttrIntValForPrinter(),
  cfIPPAttrResolutionForPrinter()

- Added functions cfGenerateSizes() and cfGetPageDimensions() to match
  input page sizes with the page sizes available on the printer
  according to printer IPP attributes.

- Moved IEEE1284-device-ID-related functions into the public API of
  libcupsfilters, also made the internal functions public and renamed
  them all to cfIEEE1284...(), moved test1284 to cupsfilters/.

- Extended cfIEEE1284NormalizeMakeAndModel() to a universal function
  to clean up and normalize make/model strings (also device IDs) to
  get human-readable, machine-readable, or easily sortable make/model
  strings. Also allow supplying a regular expression to extract driver
  information when the input string is a PPD's *NickName.

- When calling filters without having printer attributes, improved
  understanding of color mode options/attributes. Options
  "output-mode", "OutputMode", "print-color-mode", and choices "auto",
  "color", "auto-monochrome", "process-monochrome", and "bi-level" are
  supported now and default color mode is RGB 8-bit color and not
  1-bit monochrome.

- When parsing IPP attributes/options map the color spaces the same
  way as in the PPD generator (Issue #326, Pull request #327).

- Added new oneBitToGrayLine() API function which converts a line of
  1-bit monochrome pixels into 8-bit grayscale format
  (cupsfilters/bitmap.[ch]).

- Removed support for asymmetric image resolutions ("ppi=XXXxYYY") in
  cfFilterImageToPDF() and cfFilterImageToRaster() as CUPS does not
  support this (Issue #347, Pull request #361, OpenPrinting CUPS issue
  #115).

- Removed now obsolete apply_filters() API function to call a chain of
  external CUPS filter executables, as we have filter functions now
  and even can call one or another filter executable (or even backend)
  via cfFilterExternal().

- Build system, README: Require CUPS 2.2.2+ and QPDF 10.3.2+.  Removed
  now unneeded ./configure switches for PCLm support in QPDF and for
  use of the urftopdf filter for old CUPS versions.

- Renamed function/data type/constant names to get a consistent API:
  Functions start with "cf" and the name is in camel-case, data types
  start with "cf_" and are all-lowercase with "_" separators,
  constants start with "CF_" and are all-uppercase, also with "_"
  separators.

- Bumped soname to 2, as we have a new API now.

- Build system: Remove '-D_PPD_DEPRECATED=""' from the compiling
  command lines of the source files which use libcups. The flag is not
  supported any more for longer times already and all the PPD-related
  functions deprecated by CUPS have moved into libppd now.

- Older versions of libcups (< 2.3.1) had the enum name for
  fold-accordion finishings mistyped.  Added a workaround.

- Added support for Sharp-proprietary "ARDuplex" PPD option name for
  double-sided printing.

- Build system: Add files in gitignore that are generated by
  "autogen.sh", "configure", and "make" (Pull request #336).

- Fixed possible crash bug in oneBitLine() function.

- In ghostscript() pass on LD_LIBRARY_PATH to Ghostscript
