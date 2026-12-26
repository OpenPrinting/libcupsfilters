//
// Test that canceling a filter chain stops the program run by
// cfFilterExternal().
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//

#include "config.h"
#include <cupsfilters/filter.h>
#include <cupsfilters/libcups2-private.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static int output[2];

// Cancel once the program has written its PID
static int
is_canceled(void *data)
{
  struct pollfd pfd = { output[0], POLLIN, 0 };

  (void)data;
  return (poll(&pfd, 1, 0) > 0);
}

int
main(void)
{
  char script[] = "/tmp/test-filter-external-cancel.XXXXXX", buf[32] = "";
  cf_filter_external_t params = { script, 0, 0, NULL, NULL };
  cf_filter_filter_in_chain_t filter = { cfFilterExternal, &params,
					 "external" };
  cf_filter_data_t data = { 0 };
  cups_array_t *chain = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
  int fd, i;
  pid_t pid;

  if (pipe(output) || (fd = mkstemp(script)) < 0 ||
      dprintf(fd, "#!/bin/sh\necho $$\nexec sleep 30\n") < 0 ||
      fchmod(fd, 0700) || close(fd))
  {
    perror("FAIL: setup");
    return (1);
  }

  data.iscanceledfunc = is_canceled;
  cupsArrayAdd(chain, &filter);
  cfFilterChain(open("/dev/null", O_RDONLY), output[1], 0, &data, chain);
  cupsArrayDelete(chain);
  unlink(script);

  if (read(output[0], buf, sizeof(buf) - 1) <= 0 || (pid = atoi(buf)) <= 0)
  {
    fputs("FAIL: program did not start\n", stderr);
    return (1);
  }

  for (i = 0; i < 50 && kill(pid, 0) == 0; i ++)
    usleep(100000);
  if (i == 50)
  {
    fprintf(stderr, "FAIL: program (PID %d) still running\n", (int)pid);
    kill(pid, SIGKILL);
    return (1);
  }

  puts("PASS: program stopped");
  return (0);
}
