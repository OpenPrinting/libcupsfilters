ACLOCAL_AMFLAGS = -I m4

pkgconfdir = $(libdir)/pkgconfig
pkgconf_DATA = \
	libcupsfilters.pc

doc_DATA = \
	ABOUT-NLS \
	AUTHORS \
	COPYING \
	CHANGES.md \
	CHANGES-1.x.md \
	INSTALL.md \
	LICENSE \
	NOTICE \
	README.md \
	DEVELOPING.md \
	CONTRIBUTING.md \
	doc/libcupsfilters.html

EXTRA_DIST = \
	$(doc_DATA) \
	autogen.sh \
	dependency-versions \
	config.rpath \
	libcupsfilters.pc.in

EXTRA_DIST += \
	cupsfilters/test-pclm-overflow.sh \
	cupsfilters/test-imagetoraster-row-size.sh \
	cupsfilters/test-pwgtopdf-bit-row.sh \
	cupsfilters/test-pwgtopdf-pclm.sh \
	cupsfilters/test-pwgtopdf-output-error.sh \
	cupsfilters/test-staging-short-writes.sh \
	cupsfilters/test-pdftoraster-1bit-polarity.sh \
	cupsfilters/test-pdf-duplicate-page.sh \
	cupsfilters/test-image-tile-cache.sh \
	cupsfilters/test-fontembed.sh \
	data/makePDFfromPS.sh \
	data/classified.ps \
	data/confidential.ps \
	data/default-testpage.ps \
	data/mono-testpage.ps \
	data/secret.ps \
	data/standard.ps \
	data/topsecret.ps \
	data/unclassified.ps \
	data/banner-instr-append.txt \
	data/form-instr-append.txt \
	data/testprint-instr-append.txt

# =========
# utilities
# =========

pkgutilsdir = $(bindir)
pkgutils_PROGRAMS =

# =======
# Banners
# =======
pkgbannerdir = $(CUPS_DATADIR)/banners
pkgbanner_DATA =

bannerfiles = \
	banners/classified \
	banners/confidential \
	banners/secret \
	banners/standard \
	banners/form \
	banners/topsecret \
	banners/unclassified

pkgbanner_DATA += $(bannerfiles)

EXTRA_DIST += $(bannerfiles)

# ========
# Charsets
# ========
pkgcharsetdir = $(CUPS_DATADIR)/charsets
pkgcharset_DATA = \
	charset/pdf.utf-8.heavy \
	charset/pdf.utf-8.simple

# ====================
# CUPS Filters library
# ====================
pkgfiltersincludedir = $(includedir)/cupsfilters
pkgfiltersinclude_DATA = \
	cupsfilters/bitmap.h \
	cupsfilters/catalog.h \
	cupsfilters/colord.h \
	cupsfilters/colormanager.h \
	cupsfilters/driver.h \
	cupsfilters/filter.h \
	cupsfilters/ieee1284.h \
	cupsfilters/image.h \
	cupsfilters/ipp.h \
	cupsfilters/log.h \
	cupsfilters/pdf.h \
	cupsfilters/raster.h

lib_LTLIBRARIES = libcupsfilters.la

check_SCRIPTS = \
	cupsfilters/testfilters.sh \
	cupsfilters/test-pclm-overflow.sh \
	cupsfilters/test-imagetoraster-row-size.sh \
	cupsfilters/test-pwgtopdf-bit-row.sh \
	cupsfilters/test-pwgtopdf-pclm.sh \
	cupsfilters/test-pwgtopdf-output-error.sh \
	cupsfilters/test-staging-short-writes.sh \
	cupsfilters/test-pdftoraster-copy-height.sh \
	cupsfilters/test-pdftoraster-1bit-polarity.sh \
	cupsfilters/test-pdftopdf-inherited-mediabox.sh \
	cupsfilters/test-pdftopdf-inherited-resources.sh \
	cupsfilters/test-pdftopdf-no-appearance.sh \
	cupsfilters/test-pdftopdf-merge-resources.sh \
	cupsfilters/test-pdf-duplicate-page.sh \
	cupsfilters/test-image-tile-cache.sh \
	cupsfilters/test-fontembed.sh \
	cupsfilters/test-image-jpeg-no-app-marker.sh \
	cupsfilters/test-image-png-alpha.sh \
	cupsfilters/test-image-jxl-icc.sh \
	cupsfilters/test-image-png-gray-transparency.sh \
	cupsfilters/test-pdftopdf-print-scaling-none.sh \
	cupsfilters/test-pdftopdf-print-scaling-none-landscape.sh \
	cupsfilters/test-pdftopdf-print-scaling-auto.sh \
	cupsfilters/test-pdftopdf-requested-pagesize.sh \
	cupsfilters/test-pdftopdf-job-sheets.sh \
	cupsfilters/test-pdftopdf-copies.sh \
	cupsfilters/test-pdftopdf-number-up.sh \
	cupsfilters/test-pdftopdf-duplex-backside.sh \
	cupsfilters/test-pdftopdf-duplex-blank-page.sh \
	cupsfilters/test-pdftopdf-single-document-new-sheet.sh \
	cupsfilters/test-pdftopdf-page-ranges-open.sh \
	cupsfilters/test-pdftopdf-media-margins.sh \
	cupsfilters/test-pdftopdf-landscape-centered.sh \
	cupsfilters/test-pdftopdf-rotate-upright.sh \
	cupsfilters/test-pdftopdf-mirror-print.sh \
	cupsfilters/test-pdftopdf-booklet-order.sh \
	cupsfilters/test-pdftopdf-scaling-options.sh \
	cupsfilters/test-pdftopdf-page-label.sh \
	cupsfilters/test-pdftopdf-orientation.sh \
	cupsfilters/test-pdftopdf-input-page-ranges.sh \
	cupsfilters/test-pdftopdf-form-many-pages.sh \
	cupsfilters/test-pdftopdf-split-content-streams.sh \
	cupsfilters/test-pdftopdf-stream-error.sh \
	cupsfilters/test-pdftopdf-page-box.sh \
	cupsfilters/test-bannertopdf-unicode.sh \
	cupsfilters/test-bannertopdf-long-line.sh \
	cupsfilters/test-bannertopdf-template-security.sh \
	cupsfilters/test-texttopdf-font-coverage.sh \
	cupsfilters/test-texttopdf-invalid-utf8-title.sh \
	cupsfilters/test-texttopdf-utf8-supplementary.sh \
	cupsfilters/test-ghostscript-ocr.sh \
	cupsfilters/test-image-tiff-scanline.sh \
	cupsfilters/test-image-jpeg-exif-orientation.sh \
	cupsfilters/test-texttotext-copies.sh \
	cupsfilters/test-texttotext-unprintable.sh \
	cupsfilters/test-ghostscript-adobe-reader-ps.sh \
	cupsfilters/test-pdftopdf-print-as-image.sh

check_PROGRAMS = \
	testcmyk \
	testdither \
	testimage \
	testrgb \
	test1284 \
	testpdf1 \
	testpdf2 \
	test-analyze \
	test-pdf \
	test-pdf-widths \
	test-ps \
	test-ieee1284-normalize \
	test-raster-color-mode \
	test-rgb-separation \
	test-image-rgbadjust \
	test-convert-bits \
	test-image-density \
	test-cmyk-api \
	test-ipp-media-sizes \
	test-filter-allocation \
	test-filter-chain-status \
	test-filter-run-as-user \
	test-pclmtoraster-stream-errors \
	test-pclmtoraster-colorspace \
	test-pdftopdf-printer-defaults \
	test-pdftopdf-null-value \
	test-pdftopdf-job-matrix \
	test-catalog-uri \
	test-texttotext-ff-overflow \
	test-rastertopwg-cancel \
	test-imagetoraster-printable-area \
	test-filter-close-fds \
	test-pdftopdf-cancel \
	test-pdftopdf-thread-stack \
	test-pwgtopdf-srgb \
	test-pwgtopdf-icc \
	testfilters

TESTS = \
	testdither \
	testpdf1 \
	testpdf2 \
	test-analyze \
	test-pdf \
	test-pdf-widths \
	test-ps \
	test-ieee1284-normalize \
	test-raster-color-mode \
	test-rgb-separation \
	test-image-rgbadjust \
	test-convert-bits \
	test-image-density \
	test-cmyk-api \
	test-ipp-media-sizes \
	test-filter-allocation \
	test-filter-chain-status \
	test-filter-run-as-user \
	test-pclmtoraster-stream-errors \
	test-pclmtoraster-colorspace \
	test-pdftopdf-printer-defaults \
	test-pdftopdf-null-value \
	test-pdftopdf-job-matrix \
	test-catalog-uri \
	test-texttotext-ff-overflow \
	test-rastertopwg-cancel \
	test-imagetoraster-printable-area \
	test-filter-close-fds \
	test-pdftopdf-cancel \
	test-pdftopdf-thread-stack \
	test-pwgtopdf-srgb \
	test-pwgtopdf-icc \
	cupsfilters/testfilters.sh \
	cupsfilters/test-pclm-overflow.sh \
	cupsfilters/test-imagetoraster-row-size.sh \
	cupsfilters/test-pwgtopdf-bit-row.sh \
	cupsfilters/test-pwgtopdf-pclm.sh \
	cupsfilters/test-pwgtopdf-output-error.sh \
	cupsfilters/test-staging-short-writes.sh \
	cupsfilters/test-pdftoraster-copy-height.sh \
	cupsfilters/test-pdftoraster-1bit-polarity.sh \
	cupsfilters/test-pdftopdf-inherited-mediabox.sh \
	cupsfilters/test-pdftopdf-inherited-resources.sh \
	cupsfilters/test-pdftopdf-no-appearance.sh \
	cupsfilters/test-pdftopdf-merge-resources.sh \
	cupsfilters/test-pdf-duplicate-page.sh \
	cupsfilters/test-image-tile-cache.sh \
	cupsfilters/test-fontembed.sh \
	cupsfilters/test-image-jpeg-no-app-marker.sh \
	cupsfilters/test-image-png-alpha.sh \
	cupsfilters/test-image-jxl-icc.sh \
	cupsfilters/test-image-png-gray-transparency.sh \
	cupsfilters/test-pdftopdf-print-scaling-none.sh \
	cupsfilters/test-pdftopdf-print-scaling-none-landscape.sh \
	cupsfilters/test-pdftopdf-print-scaling-auto.sh \
	cupsfilters/test-pdftopdf-requested-pagesize.sh \
	cupsfilters/test-pdftopdf-job-sheets.sh \
	cupsfilters/test-pdftopdf-copies.sh \
	cupsfilters/test-pdftopdf-number-up.sh \
	cupsfilters/test-pdftopdf-duplex-backside.sh \
	cupsfilters/test-pdftopdf-duplex-blank-page.sh \
	cupsfilters/test-pdftopdf-single-document-new-sheet.sh \
	cupsfilters/test-pdftopdf-page-ranges-open.sh \
	cupsfilters/test-pdftopdf-media-margins.sh \
	cupsfilters/test-pdftopdf-landscape-centered.sh \
	cupsfilters/test-pdftopdf-rotate-upright.sh \
	cupsfilters/test-pdftopdf-mirror-print.sh \
	cupsfilters/test-pdftopdf-booklet-order.sh \
	cupsfilters/test-pdftopdf-scaling-options.sh \
	cupsfilters/test-pdftopdf-page-label.sh \
	cupsfilters/test-pdftopdf-orientation.sh \
	cupsfilters/test-pdftopdf-input-page-ranges.sh \
	cupsfilters/test-pdftopdf-form-many-pages.sh \
	cupsfilters/test-pdftopdf-split-content-streams.sh \
	cupsfilters/test-pdftopdf-stream-error.sh \
	cupsfilters/test-pdftopdf-page-box.sh \
	cupsfilters/test-bannertopdf-unicode.sh \
	cupsfilters/test-bannertopdf-long-line.sh \
	cupsfilters/test-bannertopdf-template-security.sh \
	cupsfilters/test-texttopdf-font-coverage.sh \
	cupsfilters/test-texttopdf-invalid-utf8-title.sh \
	cupsfilters/test-texttopdf-utf8-supplementary.sh \
	cupsfilters/test-ghostscript-ocr.sh \
	cupsfilters/test-image-tiff-scanline.sh \
	cupsfilters/test-image-jpeg-exif-orientation.sh \
	cupsfilters/test-texttotext-copies.sh \
	cupsfilters/test-texttotext-unprintable.sh \
	cupsfilters/test-ghostscript-adobe-reader-ps.sh \
	cupsfilters/test-pdftopdf-print-as-image.sh

#	testcmyk # fails as it opens some image.ppm which is nowerhe to be found.
#	testimage # requires also some ppm file as argument
#	testrgb # same error
# FIXME: run old testdither
#	./testdither > test/0-255.pgm 2>test/0-255.log
#	./testdither 0 127 255 > test/0-127-255.pgm 2>test/0-127-255.log
#	./testdither 0 85 170 255 > test/0-85-170-255.pgm 2>test/0-85-170-255.log
#	./testdither 0 63 127 170 198 227 255 > test/0-63-127-170-198-227-255.pgm 2>test/0-63-127-170-198-227-255.log
#	./testdither 0 210 383 > test/0-210-383.pgm 2>test/0-210-383.log
#	./testdither 0 82 255 > test/0-82-255.pgm 2>test/0-82-255.log
#	./testdither 0 510 > test/0-510.pgm 2>test/0-510.log
#	./testdither 0 1020 > test/0-1020.pgm 2>test/0-1020.log

# We need ieee1284 up and running.
# Leave it to the user to run if they have the bus.
#TESTS += test1284

libcupsfilters_la_SOURCES = \
	cupsfilters/bannertopdf.c \
	cupsfilters/bitmap.c \
	cupsfilters/catalog.c \
	cupsfilters/check.c \
	cupsfilters/cmyk.c \
	cupsfilters/colord.c \
	cupsfilters/colormanager.c \
	cupsfilters/debug.c \
	cupsfilters/debug-internal.h \
	cupsfilters/dither.c \
	cupsfilters/filter.c \
	cupsfilters/fontembed-private.h \
	cupsfilters/fontembed/aglfn13.c \
	cupsfilters/fontembed/dynstring.c \
	cupsfilters/fontembed/dynstring-private.h \
	cupsfilters/fontembed/embed.c \
	cupsfilters/fontembed/embed-sfnt.c \
	cupsfilters/fontembed/embed-sfnt-private.h \
	cupsfilters/fontembed/embed-pdf.c \
	cupsfilters/fontembed/embed-pdf-private.h \
	cupsfilters/fontembed/fontfile.c \
	cupsfilters/fontembed/frequent.c \
	cupsfilters/fontembed/frequent-private.h \
	cupsfilters/fontembed/macroman-private.h \
	cupsfilters/fontembed/sfnt.c \
	cupsfilters/fontembed/sfnt-private.h \
	cupsfilters/fontembed/sfnt-subset.c \
	cupsfilters/ghostscript.c \
	cupsfilters/ieee1284.c \
	cupsfilters/image.c \
	cupsfilters/image-colorspace.c \
	cupsfilters/image-jpeg.c \
	cupsfilters/image-png.c \
	cupsfilters/image-private.h \
	cupsfilters/image-tiff.c \
	cupsfilters/image-jpeg-xl.c \
	cupsfilters/image-jpeg-xl-private.h \
	cupsfilters/image-zoom.c \
	cupsfilters/imagetopdf.c \
	cupsfilters/imagetoraster.c \
	cupsfilters/ipp.c \
	cupsfilters/libcups2.c \
	cupsfilters/libcups2-private.h \
	cupsfilters/lut.c \
	cupsfilters/mupdftopwg.c \
	cupsfilters/pack.c \
	cupsfilters/pclmtoraster.c \
	cupsfilters/pdf.c \
	cupsfilters/pdf-private.h \
	cupsfilters/pdftopdf.c \
	cupsfilters/pdftopdf-private.h \
	cupsfilters/ipp-options.c \
	cupsfilters/ipp-options-private.h \
	cupsfilters/pdftoraster.c \
	cupsfilters/pdfutils.c \
	cupsfilters/pdfutils-private.h \
	cupsfilters/pwgtopdf.c \
	cupsfilters/pwgtoraster.c \
	cupsfilters/raster.c \
	cupsfilters/rastertopwg.c \
	cupsfilters/rgb.c \
	cupsfilters/srgb.c \
	cupsfilters/texttopdf.c \
	cupsfilters/texttotext.c \
	cupsfilters/universal.c \
	$(pkgfiltersinclude_DATA)
libcupsfilters_la_LIBADD = \
	$(LTLIBINTL) \
	$(FONTCONFIG_LIBS) \
	$(CUPS_LIBS) \
	$(LCMS_LIBS) \
	$(LIBPDFIO_LIBS) \
	$(LIBJPEG_LIBS) \
	$(LIBJXL_LIBS) \
	$(EXIF_LIBS) \
	$(LIBPNG_LIBS) \
	$(TIFF_LIBS) \
	-lm
libcupsfilters_la_CFLAGS = \
	-DLOCALEDIR=\"$(localedir)\" \
	-I$(srcdir)/cupsfilters/fontembed/ \
	$(FONTCONFIG_CFLAGS) \
	$(CUPS_CFLAGS) \
	$(LCMS_CFLAGS) \
	$(LIBPDFIO_CFLAGS) \
	$(LIBJPEG_CFLAGS) \
	$(LIBJXL_CFLAGS) \
	$(EXIF_CFLAGS) \
	$(LIBPNG_CFLAGS) \
	$(TIFF_CFLAGS)
libcupsfilters_la_LDFLAGS = \
	-no-undefined \
	-version-info 2 \
	$(LIBJXL_LIBS)
if BUILD_DBUS
libcupsfilters_la_CFLAGS += $(DBUS_CFLAGS) -DHAVE_DBUS
libcupsfilters_la_LIBADD += $(DBUS_LIBS)
endif

testcmyk_SOURCES = \
	cupsfilters/testcmyk.c \
	$(pkgfiltersinclude_DATA)
testcmyk_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS) \
	-lm
testcmyk_CFLAGS = \
	$(CUPS_CFLAGS)

testdither_SOURCES = \
	cupsfilters/testdither.c \
	$(pkgfiltersinclude_DATA)
testdither_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS) \
	-lm
testdither_CFLAGS = \
	$(CUPS_CFLAGS)

testimage_SOURCES = \
	cupsfilters/testimage.c \
	$(pkgfiltersinclude_DATA)
testimage_LDADD = \
	$(LIBJPEG_LIBS) \
	$(LIBPNG_LIBS) \
	$(TIFF_LIBS) \
	libcupsfilters.la \
	$(CUPS_LIBS) \
	-lm
testimage_CFLAGS = \
	$(LIBJPEG_CFLAGS) \
	$(LIBPNG_CFLAGS) \
	$(TIFF_CFLAGS) \
	$(CUPS_CFLAGS)

testrgb_SOURCES = \
	cupsfilters/testrgb.c \
	$(pkgfiltersinclude_DATA)
testrgb_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS) \
	-lm
testrgb_CFLAGS = \
	$(CUPS_CFLAGS)

test1284_SOURCES = \
	cupsfilters/test1284.c
test1284_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)
test1284_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)

test_ieee1284_normalize_SOURCES = \
	cupsfilters/test-ieee1284-normalize.c
test_ieee1284_normalize_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_ieee1284_normalize_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_raster_color_mode_SOURCES = \
	cupsfilters/test-raster-color-mode.c
test_raster_color_mode_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_raster_color_mode_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_image_rgbadjust_SOURCES = \
	cupsfilters/test-image-rgbadjust.c
test_image_rgbadjust_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_image_rgbadjust_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_convert_bits_SOURCES = \
	cupsfilters/test-convert-bits.c
test_convert_bits_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_convert_bits_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_image_density_SOURCES = \
	cupsfilters/test-image-density.c
test_image_density_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_image_density_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_rgb_separation_SOURCES = \
	cupsfilters/test-rgb-separation.c
test_rgb_separation_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_rgb_separation_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_cmyk_api_SOURCES = \
	cupsfilters/test-cmyk-api.c
test_cmyk_api_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_cmyk_api_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_catalog_uri_SOURCES = \
	cupsfilters/test-catalog-uri.c
test_catalog_uri_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_catalog_uri_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_texttotext_ff_overflow_SOURCES = \
	cupsfilters/test-texttotext-ff-overflow.c
test_texttotext_ff_overflow_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_texttotext_ff_overflow_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_filter_close_fds_SOURCES = \
	cupsfilters/test-filter-close-fds.c
test_filter_close_fds_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_filter_close_fds_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_pdftopdf_cancel_SOURCES = \
	cupsfilters/test-pdftopdf-cancel.c
test_pdftopdf_cancel_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_pdftopdf_cancel_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_pdftopdf_thread_stack_SOURCES = \
	cupsfilters/test-pdftopdf-thread-stack.c
test_pdftopdf_thread_stack_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS) \
	-pthread
test_pdftopdf_thread_stack_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS) \
	-lpthread

test_pwgtopdf_srgb_SOURCES = \
	cupsfilters/test-pwgtopdf-srgb.c
test_pwgtopdf_srgb_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(LIBPDFIO_CFLAGS) \
	$(CUPS_CFLAGS)
test_pwgtopdf_srgb_LDADD = \
	libcupsfilters.la \
	$(LIBPDFIO_LIBS) \
	$(CUPS_LIBS)

test_rastertopwg_cancel_SOURCES = \
	cupsfilters/test-rastertopwg-cancel.c
test_rastertopwg_cancel_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_rastertopwg_cancel_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_imagetoraster_printable_area_SOURCES = \
	cupsfilters/test-imagetoraster-printable-area.c
test_imagetoraster_printable_area_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_imagetoraster_printable_area_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_ipp_media_sizes_SOURCES = \
	cupsfilters/test-ipp-media-sizes.c
test_ipp_media_sizes_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_ipp_media_sizes_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_filter_allocation_SOURCES = \
	cupsfilters/test-filter-allocation.c
test_filter_allocation_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_filter_allocation_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_filter_chain_status_SOURCES = \
	cupsfilters/test-filter-chain-status.c
test_filter_chain_status_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_filter_chain_status_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_filter_run_as_user_SOURCES = \
	cupsfilters/test-filter-run-as-user.c
test_filter_run_as_user_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_filter_run_as_user_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_pclmtoraster_stream_errors_SOURCES = \
	cupsfilters/test-pclmtoraster-stream-errors.c
test_pclmtoraster_stream_errors_CFLAGS = \
	-D_GNU_SOURCE -I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_pclmtoraster_stream_errors_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_pclmtoraster_colorspace_SOURCES = \
	cupsfilters/test-pclmtoraster-colorspace.c
test_pclmtoraster_colorspace_CFLAGS = \
	-D_GNU_SOURCE -I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
test_pclmtoraster_colorspace_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_pdftopdf_printer_defaults_SOURCES = \
	cupsfilters/test-pdftopdf-printer-defaults.c
test_pdftopdf_printer_defaults_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(LIBPDFIO_CFLAGS) \
	$(CUPS_CFLAGS)
test_pdftopdf_printer_defaults_LDADD = \
	libcupsfilters.la \
	$(LIBPDFIO_LIBS) \
	$(CUPS_LIBS)

test_pdftopdf_job_matrix_SOURCES = \
	cupsfilters/test-pdftopdf-job-matrix.c
test_pdftopdf_job_matrix_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(LIBPDFIO_CFLAGS) \
	$(CUPS_CFLAGS)
test_pdftopdf_job_matrix_LDADD = \
	libcupsfilters.la \
	$(LIBPDFIO_LIBS) \
	$(CUPS_LIBS)

test_pdftopdf_null_value_SOURCES = \
	cupsfilters/test-pdftopdf-null-value.c
test_pdftopdf_null_value_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(LIBPDFIO_CFLAGS) \
	$(CUPS_CFLAGS)
test_pdftopdf_null_value_LDADD = \
	libcupsfilters.la \
	$(LIBPDFIO_LIBS) \
	$(CUPS_LIBS)

test_pwgtopdf_icc_SOURCES = \
	cupsfilters/test-pwgtopdf-icc.c
test_pwgtopdf_icc_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(LIBPDFIO_CFLAGS) \
	$(LCMS_CFLAGS) \
	$(CUPS_CFLAGS)
test_pwgtopdf_icc_LDADD = \
	libcupsfilters.la \
	$(LIBPDFIO_LIBS) \
	$(LCMS_LIBS) \
	$(CUPS_LIBS)

testpdf1_SOURCES = \
	cupsfilters/testpdf1.c \
	cupsfilters/fontembed-private.h
testpdf1_CFLAGS = \
	-I$(srcdir)/cupsfilters/fontembed/ \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
testpdf1_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

testpdf2_SOURCES = \
	cupsfilters/testpdf2.c \
	cupsfilters/fontembed-private.h
testpdf2_CFLAGS = \
	-I$(srcdir)/cupsfilters/fontembed/ \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
testpdf2_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS)

test_analyze_SOURCES = cupsfilters/fontembed/test-analyze.c
test_analyze_LDADD = libcupsfilters.la $(CUPS_LIBS)
test_analyze_CFLAGS = $(CUPS_CFLAGS)

test_pdf_SOURCES = cupsfilters/fontembed/test-pdf.c
test_pdf_LDADD = libcupsfilters.la $(CUPS_LIBS)
test_pdf_CFLAGS = $(CUPS_CFLAGS)

test_pdf_widths_SOURCES = cupsfilters/fontembed/test-pdf-widths.c
test_pdf_widths_LDADD = libcupsfilters.la $(CUPS_LIBS)
test_pdf_widths_CFLAGS = $(CUPS_CFLAGS)

test_ps_SOURCES = cupsfilters/fontembed/test-ps.c
test_ps_LDADD = libcupsfilters.la $(CUPS_LIBS)
test_ps_CFLAGS = $(CUPS_CFLAGS)

testfilters_SOURCES = \
	cupsfilters/testfilters.c \
	$(pkgfiltersinclude_DATA)
testfilters_LDADD = \
	libcupsfilters.la \
	$(CUPS_LIBS) \
	-lm -ldl
testfilters_CFLAGS = \
	-I$(srcdir)/cupsfilters/ \
	$(CUPS_CFLAGS)
testfilters_LDFLAGS = \
	-D_GNU_SOURCE \
	-L/usr/lib

check_PROGRAMS += gen-lorem-text
gen_lorem_text_SOURCES = cupsfilters/gen-lorem-text.c
EXTRA_DIST += cupsfilters/gen-lorem-text.c
# Built by cupsfilters/test-pdftoraster-copy-height.sh under AddressSanitizer
# (not a check_PROGRAM, so it can skip when ASan is absent); named here so it
# ships in "make dist".
EXTRA_DIST += cupsfilters/test-pdftoraster-copy-height.c
EXTRA_DIST += cupsfilters/test-pdftopdf-inherited-mediabox.c
EXTRA_DIST += cupsfilters/test-pdftopdf-no-appearance.c
EXTRA_DIST += cupsfilters/test-pdftopdf-print-scaling-none.c
EXTRA_DIST += cupsfilters/test-pdftopdf-print-scaling-auto.c
EXTRA_DIST += cupsfilters/test-pdftopdf-print-scaling-auto-mixed.c
EXTRA_DIST += cupsfilters/test-pdftopdf-requested-pagesize.c
EXTRA_DIST += cupsfilters/test-pdftopdf-job-sheets.c
EXTRA_DIST += cupsfilters/test-pdftopdf-copies.c
EXTRA_DIST += cupsfilters/test-pdftopdf-number-up.c
EXTRA_DIST += cupsfilters/test-pdftopdf-duplex-backside.c
EXTRA_DIST += cupsfilters/test-pdftopdf-duplex-blank-page.c
EXTRA_DIST += cupsfilters/test-pdftopdf-single-document-new-sheet.c
EXTRA_DIST += cupsfilters/test-pdftopdf-landscape-centered.c
EXTRA_DIST += cupsfilters/test-pdftopdf-page-box.c
EXTRA_DIST += cupsfilters/test-pdftopdf-booklet-order.c
EXTRA_DIST += cupsfilters/test-pdftopdf-page-label.c
EXTRA_DIST += cupsfilters/test-pdftopdf-orientation.c
EXTRA_DIST += cupsfilters/test-pdftopdf-form-many-pages.c
EXTRA_DIST += cupsfilters/test-pdftopdf-split-content-streams.c
EXTRA_DIST += cupsfilters/test-pdftopdf-print-as-image.c
EXTRA_DIST += cupsfilters/test-bannertopdf-unicode.c
EXTRA_DIST += cupsfilters/test-ghostscript-ocr.c
EXTRA_DIST += cupsfilters/test-image-tiff-scanline.c
EXTRA_DIST += cupsfilters/test-image-jxl-icc.c
EXTRA_DIST += cupsfilters/test-image-jpeg-exif-orientation.c
# Generated deterministic lorem text for texttopdf tests.  Only needed by
# "make check"; gen-lorem-text cannot be run on the build host when cross
# compiling.
check_DATA = cupsfilters/test_files/test_text_lorem.txt
CLEANFILES   = cupsfilters/test_files/test_text_lorem.txt

cupsfilters/test_files/test_text_lorem.txt: gen-lorem-text
	$(MKDIR_P) $(@D)
	$(AM_V_GEN)./gen-lorem-text > $@

EXTRA_DIST += \
	$(check_SCRIPTS) \
	$(pkgfiltersinclude_DATA) \
	cupsfilters/image.pgm \
	cupsfilters/image.ppm \
	cupsfilters/fontembed/README \
	cupsfilters/test-filter-cases.txt \
	cupsfilters/test_files/filled-2.pdf \
	cupsfilters/test_files/gen-png-transparency.py \
	cupsfilters/test_files/gen-symbol-only-font.py \
	cupsfilters/test_files/form_english.pdf \
	cupsfilters/test_files/inherited_mediabox.pdf \
	cupsfilters/test_files/jpeg-no-app-marker.jpg \
	cupsfilters/test_files/png-rgba-semitransparent.png \
	cupsfilters/test_files/png-rgba16-semitransparent.png \
	cupsfilters/test_files/link-annots-no-appearance.pdf \
	cupsfilters/test_files/malformed.pdf \
	cupsfilters/test_files/onepage-a4-adobe-rgb-8-150dpi.pwg \
	cupsfilters/test_files/png-gray-alpha-transparent.png \
	cupsfilters/test_files/png-gray-trns-transparent.png \
	cupsfilters/test_files/png-gray16-alpha-transparent.png \
	cupsfilters/test_files/symbol-only.ttf \
	cupsfilters/test_files/test_file_1pg.pdf \
	cupsfilters/test_files/test_file_4pg.pdf \
	cupsfilters/test_files/test_file_8pg.pdf \
	cupsfilters/test_files/test_text_arabic_rtl.txt \
	cupsfilters/test_files/test_text_greek.txt \
	cupsfilters/test_files/test_text_lorem.txt \
	cupsfilters/test_files/test_text_russian.txt \
	cupsfilters/test_files/urf_test_file_4pg.urf

# =========
# CUPS Data
# =========
pkgcupsdatadir = $(CUPS_DATADIR)/data
pkgcupsdata_DATA = \
	data/default.pdf \
	data/form_russian.pdf \
	data/form_english.pdf \
	data/form_english_in.odt \
	data/form_russian_in.odt \
	data/default-testpage.pdf \
	data/testprint \
	data/mono-testpage.pdf \
	data/testprint-mono \
	data/classified.pdf \
	data/confidential.pdf \
	data/secret.pdf \
	data/standard.pdf \
	data/topsecret.pdf \
	data/unclassified.pdf

EXTRA_DIST += $(pkgcupsdata_DATA)

distclean-local:
	rm -rf *.cache *~

install-data-hook:
	$(LN_S) -f pdf.utf-8.simple \
		$(DESTDIR)$(pkgcharsetdir)/pdf.utf-8
uninstall-hook:
	$(RM) $(DESTDIR)$(pkgcharsetdir)/pdf.utf-8

SUBDIRS = po

# =============================================================================
# Downstream Debian autopkgtest harness (DESTDIR staging)
#
# Builds, DESTDIR-installs into an ephemeral $(CIROOT) tree, tops up the
# test-only programs/data that `make install` does not ship, rewrites the
# staged libcupsfilters.pc so a consumer resolves THIS build, then runs the
# vendored downstream scripts against it.  No privilege, no bind mounts, no
# proot -> identical on native and QEMU-emulated architectures.
# =============================================================================
CIROOT = $(abs_top_builddir)/_ciroot

EXTRA_DIST += \
	ci/autopkgtest/run.sh \
	ci/autopkgtest/debian-tests/control \
	ci/autopkgtest/debian-tests/libcupsfilters-2-dev \
	ci/autopkgtest/debian-tests/libcupsfilters-2-functionality

# Fix A: these are check_PROGRAMS (build-only; never copied by `make install`).
# The functionality test executes them as installed binaries (/usr/bin/...),
# so build them and stage them into $(CIROOT)$(bindir).  libtool --mode=install
# relinks each cleanly against $(libdir) (LD_LIBRARY_PATH then forces the
# staged library at run time).
STAGED_TEST_BINARIES = \
	testdither \
	testpdf1 \
	testpdf2 \
	test-analyze \
	test-pdf \
	test-ps \
	testcmyk \
	testrgb

install-test-programs: $(STAGED_TEST_BINARIES)
	$(MKDIR_P) "$(CIROOT)$(bindir)"
	@for p in $(STAGED_TEST_BINARIES); do \
	  echo "  STAGE   $$p -> $(CIROOT)$(bindir)/$$p"; \
	  $(LIBTOOL) --mode=install $(INSTALL_PROGRAM) "$$p" "$(CIROOT)$(bindir)/$$p" || exit 1; \
	done

# Fix C (data seeding): the functionality test copies its input images from
# $(datadir)/libcupsfilters-tests, which upstream `make install` does not ship.
# Seed image.pgm and image.ppm (both are cupsfilters/image.pgm, matching the
# downstream packaging) so the unmodified script finds them.
install-test-data:
	$(MKDIR_P) "$(CIROOT)$(datadir)/libcupsfilters-tests"
	@echo "  STAGE   cupsfilters/image.pgm -> $(CIROOT)$(datadir)/libcupsfilters-tests/image.pgm"
	$(INSTALL_DATA) "$(srcdir)/cupsfilters/image.pgm" "$(CIROOT)$(datadir)/libcupsfilters-tests/image.pgm"
	@echo "  STAGE   cupsfilters/image.pgm -> $(CIROOT)$(datadir)/libcupsfilters-tests/image.ppm"
	$(INSTALL_DATA) "$(srcdir)/cupsfilters/image.pgm" "$(CIROOT)$(datadir)/libcupsfilters-tests/image.ppm"

stage-ciroot: all
	rm -rf "$(CIROOT)"
	$(MAKE) $(AM_MAKEFLAGS) install DESTDIR="$(CIROOT)"
	$(MAKE) $(AM_MAKEFLAGS) install-test-programs install-test-data
	@pc="$(CIROOT)$(libdir)/pkgconfig/libcupsfilters.pc"; \
	if [ -f "$$pc" ]; then \
	  sed -i.bak -E "s#^(prefix|exec_prefix|libdir|includedir)=(/.*)#\1=$(CIROOT)\2#" "$$pc"; \
	  rm -f "$$pc.bak"; \
	  echo "stage-ciroot: rewrote staged-tree paths in $$pc"; \
	fi

# Common environment for the wrapper.  LIBCUPSFILTERS_BINDIR / LIBCUPSFILTERS_TESTDIR
# point the functionality test at the staged binaries and data instead of the
# system /usr paths, so it needs no absolute-path redirection (no root, no proot)
# and runs identically on native and QEMU-emulated architectures.
CIROOT_ENV = \
	CIROOT="$(CIROOT)" \
	CIPREFIX="$(exec_prefix)" \
	TOP_BUILDDIR="$(abs_top_builddir)" \
	LIBCUPSFILTERS_BINDIR="$(CIROOT)$(bindir)" \
	LIBCUPSFILTERS_TESTDIR="$(CIROOT)$(datadir)/libcupsfilters-tests"

# Full downstream suite in a single wrapper invocation -> one aggregate
# PASS/FAIL summary across both tests.  Identical on every architecture.
test-autopkgtest: stage-ciroot
	$(CIROOT_ENV) \
	    $(SHELL) $(srcdir)/ci/autopkgtest/run.sh libcupsfilters-2-dev libcupsfilters-2-functionality

# Single-test convenience targets (handy for debugging one case in isolation).
test-autopkgtest-dev: stage-ciroot
	$(CIROOT_ENV) \
	    $(SHELL) $(srcdir)/ci/autopkgtest/run.sh libcupsfilters-2-dev

test-autopkgtest-func: stage-ciroot
	$(CIROOT_ENV) \
	    $(SHELL) $(srcdir)/ci/autopkgtest/run.sh libcupsfilters-2-functionality

.PHONY: stage-ciroot install-test-programs install-test-data \
	test-autopkgtest test-autopkgtest-dev test-autopkgtest-func

#
# Create HTML documentation using codedoc (https://www.msweet.org/codedoc)...
#

apihelp:
	@echo "Generating libcupsfilters API documentation..."
	codedoc --title "libcupsfilters API" \
		$(pkgfiltersinclude_DATA) \
		$(filter %.c,$(libcupsfilters_la_SOURCES)) \
		> $(srcdir)/doc/libcupsfilters.html

.PHONY: apihelp
