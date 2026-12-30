//
// Regression test for multi-page ICC profile embedding, stream caching,
// profile lifecycle, and PDF 1.7 xref output in cfFilterPWGToPDF().
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//

#include <config.h>
#include <cups/cups.h>
#include <cups/raster.h>
#include <cupsfilters/filter.h>
#include <cupsfilters/libcups2-private.h>
#include <errno.h>
#include <fcntl.h>
#ifdef USE_LCMS1
#include <lcms.h>
#else
#include <lcms2.h>
#endif
#include <pdfio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>


static bool
pdf_error_cb(pdfio_file_t *pdf,
             const char   *message,
             void         *cb_data)
{
  (void)pdf;
  fprintf(stderr, "PDFio error: %s\n", message);
  (*(int *)cb_data) ++;
  return false;
}


static int
write_pwg(const char          *path,
          const cups_cspace_t *pages,
          size_t               npages,
          unsigned             width,
          unsigned             height)
{
  int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, 0644);
  cups_raster_t *ras;

  if (fd < 0)
    return 1;
  if ((ras = cupsRasterOpen(fd, CUPS_RASTER_WRITE_PWG)) == NULL)
  {
    close(fd);
    return 1;
  }

  for (size_t i = 0; i < npages; i ++)
  {
    cups_cspace_t cs = pages[i];
    unsigned num_colors = (cs == CUPS_CSPACE_SW || cs == CUPS_CSPACE_K) ? 1 : 3;
    unsigned bpl = width * num_colors;
    unsigned char *row = malloc(bpl);
    cups_page_header_t header;

    if (!row)
    {
      cupsRasterClose(ras);
      close(fd);
      return 1;
    }

    memset(&header, 0, sizeof(header));
    snprintf(header.MediaClass, sizeof(header.MediaClass), "PwgRaster");
    snprintf(header.cupsRenderingIntent, sizeof(header.cupsRenderingIntent),
             "Relative");
    header.HWResolution[0] = header.HWResolution[1] = 300;
    header.PageSize[0] = header.cupsPageSize[0] = 612;
    header.PageSize[1] = header.cupsPageSize[1] = 792;
    header.ImagingBoundingBox[2] = 612;
    header.ImagingBoundingBox[3] = 792;
    header.NumCopies = 1;
    header.cupsWidth = width;
    header.cupsHeight = height;
    header.cupsBitsPerColor = 8;
    header.cupsBitsPerPixel = num_colors * 8;
    header.cupsBytesPerLine = bpl;
    header.cupsColorOrder = CUPS_ORDER_CHUNKED;
    header.cupsColorSpace = cs;
    header.cupsNumColors = num_colors;
    header.cupsInteger[0] = 1;

    for (unsigned x = 0; x < bpl; x ++)
      row[x] = (unsigned char)((i * 60 + x * 7) & 0xff);

    if (!cupsRasterWriteHeader(ras, &header))
    {
      free(row);
      cupsRasterClose(ras);
      close(fd);
      return 1;
    }
    for (unsigned y = 0; y < height; y ++)
    {
      if (cupsRasterWritePixels(ras, row, bpl) != bpl)
      {
        free(row);
        cupsRasterClose(ras);
        close(fd);
        return 1;
      }
    }
    free(row);
  }

  cupsRasterClose(ras);
  close(fd);
  return 0;
}


static int
run_pwgtopdf(const char *pwg_path,
             const char *pdf_path,
             const char *profile_path,
             const char *intent,
             ipp_t      *printer_attrs)
{
  cf_filter_data_t data;
  cf_filter_out_format_t outformat = CF_FILTER_OUT_FORMAT_PDF;
  cups_option_t *options = NULL;
  int num_options = 0;
  int infd = open(pwg_path, O_RDONLY);
  int outfd = open(pdf_path, O_CREAT | O_TRUNC | O_WRONLY, 0644);
  int status;

  if (infd < 0 || outfd < 0)
  {
    perror("open");
    if (infd >= 0)
      close(infd);
    if (outfd >= 0)
      close(outfd);
    return 1;
  }

  if (profile_path)
    num_options = cupsAddOption("profile", profile_path, num_options, &options);
  if (intent)
    num_options = cupsAddOption("print-rendering-intent", intent, num_options,
                                &options);

  memset(&data, 0, sizeof(data));
  data.content_type = (char *)"image/pwg-raster";
  data.final_content_type = (char *)"application/pdf";
  data.num_options = num_options;
  data.options = options;
  data.printer_attrs = printer_attrs;

  // cfFilterPWGToPDF() closes both infd and outfd on exit.
  status = cfFilterPWGToPDF(infd, outfd, 1, &data, &outformat);
  cupsFreeOptions(num_options, options);
  return status;
}


static int
check_plain_xref(const char *pdf_path)
{
  FILE *fp = fopen(pdf_path, "rb");
  char header[9], tail[128], check[5], *p;
  long fsize, seek_pos;
  long long xref_offset = -1;
  size_t n;
  int ok = 0;

  if (!fp)
    return 1;

  if (fread(header, 1, 8, fp) == 8 && memcmp(header, "%PDF-1.7", 8) == 0 &&
      fseek(fp, 0, SEEK_END) == 0 && (fsize = ftell(fp)) >= 0)
  {
    seek_pos = fsize > (long)(sizeof(tail) - 1)
                 ? fsize - (long)(sizeof(tail) - 1) : 0;
    if (fseek(fp, seek_pos, SEEK_SET) == 0)
    {
      n = fread(tail, 1, sizeof(tail) - 1, fp);
      tail[n] = '\0';
      if ((p = strstr(tail, "startxref")) != NULL &&
          sscanf(p, "startxref %lld", &xref_offset) == 1 && xref_offset >= 0 &&
          fseek(fp, (long)xref_offset, SEEK_SET) == 0 &&
          fread(check, 1, 5, fp) == 5 && memcmp(check, "xref\n", 5) == 0)
        ok = 1;
    }
  }

  fclose(fp);
  if (!ok)
    fprintf(stderr, "Missing %%PDF-1.7 header or plain xref table in %s\n",
            pdf_path);
  return ok ? 0 : 1;
}


static int
check_icc_stream(pdfio_obj_t *icc_stream,
                 double       expected_n,
                 const char  *expected_alt)
{
  pdfio_dict_t *dict = icc_stream ? pdfioObjGetDict(icc_stream) : NULL;
  const char *alt = dict ? pdfioDictGetName(dict, "Alternate") : NULL;
  pdfio_stream_t *st;
  unsigned char hdr[128];
  char buf[512];
  size_t total = 0;
  ssize_t got;

  if (!dict ||
      pdfioDictGetType(dict, "N") != PDFIO_VALTYPE_NUMBER ||
      pdfioDictGetNumber(dict, "N") != expected_n ||
      !alt || strcmp(alt, expected_alt) != 0)
  {
    fprintf(stderr, "ICC stream dict mismatch (expected /N %.0f /Alternate /%s)\n",
            expected_n, expected_alt);
    return 1;
  }

  if ((st = pdfioObjOpenStream(icc_stream, true)) == NULL)
  {
    fprintf(stderr, "Unable to decode ICC profile stream\n");
    return 1;
  }

  while ((got = pdfioStreamRead(st, buf, sizeof(buf))) > 0)
  {
    if (total < sizeof(hdr))
    {
      size_t copy_len = sizeof(hdr) - total;
      if ((size_t)got < copy_len)
        copy_len = (size_t)got;
      memcpy(hdr + total, buf, copy_len);
    }
    total += (size_t)got;
  }
  pdfioStreamClose(st);

  if (got < 0 || total < 128 || memcmp(hdr + 36, "acsp", 4) != 0)
  {
    fprintf(stderr, "Invalid decoded ICC profile payload (total=%zu, got=%zd)\n",
            total, got);
    return 1;
  }

  return 0;
}


static int
count_icc_streams(pdfio_file_t *pdf)
{
  size_t i, count = pdfioFileGetNumObjs(pdf);
  int icc_streams = 0;

  for (i = 0; i < count; i ++)
  {
    pdfio_obj_t *obj = pdfioFileGetObj(pdf, i);
    pdfio_dict_t *dict = obj ? pdfioObjGetDict(obj) : NULL;
    if (dict &&
        pdfioDictGetType(dict, "N") != PDFIO_VALTYPE_NONE &&
        pdfioDictGetType(dict, "Alternate") == PDFIO_VALTYPE_NAME)
      icc_streams ++;
  }

  return icc_streams;
}


static int
check_pdf(const char          *name,
          const char          *pdf_path,
          const cups_cspace_t *pages,
          size_t               npages,
          double               expected_n,
          const char          *expected_alt)
{
  pdfio_file_t *pdf;
  size_t shared_stream_num = 0;
  int pdf_errors = 0;
  int rc = 1;

  if (check_plain_xref(pdf_path) != 0)
    return 1;

  pdf = pdfioFileOpen(pdf_path, NULL, NULL, pdf_error_cb, &pdf_errors);
  if (!pdf || pdf_errors != 0 || pdfioFileGetNumPages(pdf) != npages)
  {
    fprintf(stderr, "%s: failed to open PDF cleanly or page count mismatch\n",
            name);
    goto done;
  }

  for (size_t i = 0; i < npages; i ++)
  {
    pdfio_obj_t *page = pdfioFileGetPage(pdf, i);
    pdfio_dict_t *pdict = page ? pdfioObjGetDict(page) : NULL;
    pdfio_dict_t *res = pdict ? pdfioDictGetDict(pdict, "Resources") : NULL;
    pdfio_dict_t *xobj = res ? pdfioDictGetDict(res, "XObject") : NULL;
    pdfio_obj_t *img = xobj ? pdfioDictGetObj(xobj, "I") : NULL;
    pdfio_dict_t *idict = img ? pdfioObjGetDict(img) : NULL;
    pdfio_array_t *cs_arr;
    const char *cs_name;

    if (!idict || pdfioDictGetType(idict, "ColorSpace") != PDFIO_VALTYPE_ARRAY)
    {
      fprintf(stderr, "%s: page %zu missing /ColorSpace array\n", name, i + 1);
      goto done;
    }

    cs_arr = pdfioDictGetArray(idict, "ColorSpace");
    cs_name = cs_arr ? pdfioArrayGetName(cs_arr, 0) : NULL;

    // SW (sGray) pages must stay /CalGray rather than being hijacked by sRGB
    if (pages[i] == CUPS_CSPACE_SW)
    {
      if (!cs_name || strcmp(cs_name, "CalGray") != 0)
      {
        fprintf(stderr, "%s: page %zu expected /CalGray, got %s\n",
                name, i + 1, cs_name ? cs_name : "(null)");
        goto done;
      }
      continue;
    }

    if (!cs_arr || pdfioArrayGetSize(cs_arr) != 2 ||
        !cs_name || strcmp(cs_name, "ICCBased") != 0)
    {
      fprintf(stderr, "%s: page %zu expected [/ICCBased stream]\n",
              name, i + 1);
      goto done;
    }

    pdfio_obj_t *icc_stream = pdfioArrayGetObj(cs_arr, 1);
    size_t stream_num = icc_stream ? pdfioObjGetNumber(icc_stream) : 0;
    if (!icc_stream || check_icc_stream(icc_stream, expected_n, expected_alt) != 0)
      goto done;
    if (shared_stream_num == 0)
      shared_stream_num = stream_num;
    else if (shared_stream_num != stream_num)
    {
      fprintf(stderr, "%s: page %zu duplicated ICC stream %zu (expected %zu)\n",
              name, i + 1, stream_num, shared_stream_num);
      goto done;
    }
  }

  if (count_icc_streams(pdf) != 1)
  {
    fprintf(stderr, "%s: expected 1 ICC stream, found %d\n",
            name, count_icc_streams(pdf));
    goto done;
  }

  rc = 0;

done:
  if (pdf)
    pdfioFileClose(pdf);
  return rc;
}


static int
test_pdf_case(const char          *name,
              const char          *pwg_path,
              const char          *pdf_path,
              const cups_cspace_t *pages,
              size_t               npages,
              unsigned             size,
              const char          *profile_path,
              double               expected_n,
              const char          *expected_alt)
{
  if (write_pwg(pwg_path, pages, npages, size, size) != 0 ||
      run_pwgtopdf(pwg_path, pdf_path, profile_path, NULL, NULL) != 0)
  {
    fprintf(stderr, "%s: cfFilterPWGToPDF failed\n", name);
    return 1;
  }

  return check_pdf(name, pdf_path, pages, npages, expected_n, expected_alt);
}


static int
test_pipe_streaming(const char *pwg_path, const char *pdf_path)
{
  static const cups_cspace_t pages[] = { CUPS_CSPACE_SRGB, CUPS_CSPACE_SRGB };
  cf_filter_data_t data;
  cf_filter_out_format_t outformat = CF_FILTER_OUT_FORMAT_PDF;
  int pfd[2], infd, outfd, status;
  pid_t pid;
  char buf[4096];
  ssize_t n;

  if (write_pwg(pwg_path, pages, 2, 8, 8) != 0 || pipe(pfd) != 0)
    return 1;
  if ((infd = open(pwg_path, O_RDONLY)) < 0)
  {
    close(pfd[0]);
    close(pfd[1]);
    return 1;
  }

  // Read the pipe in a child so that the filter never blocks on a full
  // pipe buffer, whatever its size.  Reaching EOF verifies that
  // cfFilterPWGToPDF() closed pfd[1] on exit.
  if ((pid = fork()) < 0)
  {
    close(infd);
    close(pfd[0]);
    close(pfd[1]);
    return 1;
  }
  else if (pid == 0)
  {
    close(infd);
    close(pfd[1]);
    if ((outfd = open(pdf_path, O_CREAT | O_TRUNC | O_WRONLY, 0644)) < 0)
      _exit(1);
    while ((n = read(pfd[0], buf, sizeof(buf))) > 0)
      if (write(outfd, buf, (size_t)n) != n)
        _exit(1);
    _exit(n < 0 || close(outfd) != 0);
  }

  close(pfd[0]);

  memset(&data, 0, sizeof(data));
  data.content_type = (char *)"image/pwg-raster";
  data.final_content_type = (char *)"application/pdf";

  // cfFilterPWGToPDF() closes both infd and pfd[1] on exit.
  if (cfFilterPWGToPDF(infd, pfd[1], 0, &data, &outformat) != 0)
  {
    fprintf(stderr, "test_pipe_streaming: cfFilterPWGToPDF failed\n");
    waitpid(pid, NULL, 0);
    return 1;
  }

  while (waitpid(pid, &status, 0) < 0)
    if (errno != EINTR)
      return 1;
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
  {
    fprintf(stderr, "test_pipe_streaming: reader failed\n");
    return 1;
  }

  return check_pdf("test_pipe_streaming", pdf_path, pages, 2, 3.0, "DeviceRGB");
}


static int
test_empty_input(const char *pwg_path, const char *pdf_path)
{
  struct stat st;

  if (write_pwg(pwg_path, NULL, 0, 0, 0) != 0 ||
      run_pwgtopdf(pwg_path, pdf_path, NULL, NULL, NULL) != 0 ||
      stat(pdf_path, &st) != 0 || st.st_size != 0)
  {
    fprintf(stderr, "test_empty_input: expected 0 status and 0-byte PDF\n");
    return 1;
  }

  return 0;
}


static int
test_render_intent(const char *pwg_path,
                   const char *pdf_path,
                   const char *requested,
                   const char *printer_default,
                   const char *expected)
{
  // "relative" is left out so that the "Relative" intent of the input
  // raster header is not supported and the printer default is used.
  static const char * const supported[] = {
    "auto", "perceptual", "relative-bpc", "saturation"
  };
  static const cups_cspace_t pages[] = { CUPS_CSPACE_SRGB };
  ipp_t *attrs = ippNew();
  pdfio_file_t *pdf = NULL;
  pdfio_obj_t *page, *img;
  pdfio_dict_t *pdict, *res, *xobj, *idict;
  const char *intent = NULL;
  int pdf_errors = 0;
  int rc = 1;

  ippAddStrings(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
                "print-rendering-intent-supported",
                (int)(sizeof(supported) / sizeof(supported[0])), NULL,
                supported);
  ippAddString(attrs, IPP_TAG_PRINTER, IPP_TAG_KEYWORD,
               "print-rendering-intent-default", NULL, printer_default);

  if (write_pwg(pwg_path, pages, 1, 8, 8) != 0 ||
      run_pwgtopdf(pwg_path, pdf_path, NULL, requested, attrs) != 0)
  {
    fprintf(stderr, "render_intent: cfFilterPWGToPDF failed\n");
    goto done;
  }

  if ((pdf = pdfioFileOpen(pdf_path, NULL, NULL, pdf_error_cb,
                           &pdf_errors)) != NULL &&
      (page = pdfioFileGetPage(pdf, 0)) != NULL &&
      (pdict = pdfioObjGetDict(page)) != NULL &&
      (res = pdfioDictGetDict(pdict, "Resources")) != NULL &&
      (xobj = pdfioDictGetDict(res, "XObject")) != NULL &&
      (img = pdfioDictGetObj(xobj, "I")) != NULL &&
      (idict = pdfioObjGetDict(img)) != NULL)
    intent = pdfioDictGetName(idict, "Intent");

  if (intent && !strcmp(intent, expected))
    rc = 0;
  else
    fprintf(stderr, "render_intent: requested %s, printer default %s, "
            "expected /Intent /%s, got %s\n",
            requested ? requested : "(none)", printer_default, expected,
            intent ? intent : "(none)");

done:
  if (pdf)
    pdfioFileClose(pdf);
  ippDelete(attrs);
  return rc;
}


static int
save_icc_profile(const char *path, cmsHPROFILE profile)
{
  int ok = profile && cmsSaveProfileToFile(profile, path);
  if (profile)
    cmsCloseProfile(profile);
  return ok ? 0 : 1;
}


int
test_pwgtopdf_icc(void)
{
  static const cups_cspace_t srgb3[] = {
    CUPS_CSPACE_SRGB, CUPS_CSPACE_SRGB, CUPS_CSPACE_SRGB
  };
  static const cups_cspace_t mixed3[] = {
    CUPS_CSPACE_SRGB, CUPS_CSPACE_SW, CUPS_CSPACE_SRGB
  };
  static const cups_cspace_t k2[] = { CUPS_CSPACE_K, CUPS_CSPACE_K };
  char workdir[] = "/tmp/test-pwgtopdf-icc.XXXXXX";
  char pwg_path[512], pdf_path[512], icc_path[512];
  int status = 0;

  if (!mkdtemp(workdir))
  {
    perror("mkdtemp");
    return 1;
  }

  snprintf(pwg_path, sizeof(pwg_path), "%s/in.pwg", workdir);
  snprintf(pdf_path, sizeof(pdf_path), "%s/out.pdf", workdir);
  snprintf(icc_path, sizeof(icc_path), "%s/profile.icc", workdir);

  status |= test_pdf_case("multipage_srgb", pwg_path, pdf_path,
                          srgb3, 3, 32, NULL, 3.0, "DeviceRGB");
  status |= test_pdf_case("mixed_srgb_sw_srgb", pwg_path, pdf_path,
                          mixed3, 3, 32, NULL, 3.0, "DeviceRGB");
  status |= test_pipe_streaming(pwg_path, pdf_path);
  status |= test_empty_input(pwg_path, pdf_path);
  status |= test_render_intent(pwg_path, pdf_path, "relative-bpc",
                               "perceptual", "RelativeColorimetric");
  status |= test_render_intent(pwg_path, pdf_path, NULL, "saturation",
                               "Saturation");
  status |= test_render_intent(pwg_path, pdf_path, NULL, "relative-bpc",
                               "RelativeColorimetric");

  if (save_icc_profile(icc_path, cmsCreate_sRGBProfile()) != 0 ||
      test_pdf_case("explicit_srgb_profile", pwg_path, pdf_path,
                    srgb3, 2, 24, icc_path, 3.0, "DeviceRGB") != 0)
    status = 1;

#ifndef USE_LCMS1
  cmsToneCurve *gamma = cmsBuildGamma(NULL, 2.2);
  cmsHPROFILE gray = gamma ? cmsCreateGrayProfile(cmsD50_xyY(), gamma) : NULL;
  if (gamma)
    cmsFreeToneCurve(gamma);
  if (save_icc_profile(icc_path, gray) != 0 ||
      test_pdf_case("explicit_gray_profile", pwg_path, pdf_path,
                    k2, 2, 16, icc_path, 1.0, "DeviceGray") != 0)
    status = 1;

  if (save_icc_profile(icc_path, cmsCreateLab4Profile(NULL)) != 0 ||
      write_pwg(pwg_path, srgb3, 1, 8, 8) != 0 ||
      run_pwgtopdf(pwg_path, pdf_path, icc_path, NULL, NULL) == 0)
  {
    fprintf(stderr, "unsupported_profile_cleanup: expected error for Lab profile\n");
    status = 1;
  }
#endif

  unlink(pwg_path);
  unlink(pdf_path);
  unlink(icc_path);
  rmdir(workdir);
  return status;
}
