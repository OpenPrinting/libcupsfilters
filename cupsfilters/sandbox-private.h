//
// Sandbox for the filter functions of libcupsfilters.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#ifndef _CUPS_FILTERS_SANDBOX_PRIVATE_H_
#  define _CUPS_FILTERS_SANDBOX_PRIVATE_H_

#  include <cupsfilters/filter.h>

#  ifdef __cplusplus
extern "C" {
#  endif // __cplusplus

//
// Prototypes...
//

extern int	_cfSandboxRestrict(cf_filter_function_t function,
				   void *parameters, int inputfd, int outputfd,
				   cf_logfunc_t log, void *ld);

#  ifdef __cplusplus
}
#  endif // __cplusplus

#endif // !_CUPS_FILTERS_SANDBOX_PRIVATE_H_
