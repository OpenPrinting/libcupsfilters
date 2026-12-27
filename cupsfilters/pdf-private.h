//
// Private PDF functions for libcupsfilters.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#ifndef _CUPS_FILTERS_PDF_PRIVATE_H_
#  define _CUPS_FILTERS_PDF_PRIVATE_H_

#  include <pdfio.h>

pdfio_stream_t	*_cfPDFCreatePage(pdfio_file_t *pdf, pdfio_dict_t *dict);

#endif // !_CUPS_FILTERS_PDF_PRIVATE_H_
