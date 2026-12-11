#include <config.h>
#include <cupsfilters/filter.h>
#include <cups/cups.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int
run_case(const char *name, const char *payload, size_t repeat,
         int num_options, cups_option_t *options)
{
  int in_pipe[2], out_fd;
  char out_path[] = "/tmp/test-texttotext-ff-XXXXXX";
  cf_filter_data_t data;
  int ret;
  pid_t pid;

  if (pipe(in_pipe) < 0)
  {
    perror("pipe");
    return (1);
  }
  out_fd = mkstemp(out_path);
  if (out_fd < 0)
  {
    perror("mkstemp");
    close(in_pipe[0]);
    close(in_pipe[1]);
    return (1);
  }
  unlink(out_path);

  pid = fork();
  if (pid < 0)
  {
    perror("fork");
    close(in_pipe[0]);
    close(in_pipe[1]);
    close(out_fd);
    return (1);
  }
  if (pid == 0)
  {
    size_t len = strlen(payload);
    size_t i;
    close(in_pipe[0]);
    close(out_fd);
    for (i = 0; i < repeat; i ++)
    {
      if (write(in_pipe[1], payload, len) != (ssize_t)len)
        _exit(1);
    }
    close(in_pipe[1]);
    _exit(0);
  }

  close(in_pipe[1]);

  memset(&data, 0, sizeof(data));
  data.num_options = num_options;
  data.options = options;
  data.content_type = "text/plain";
  data.final_content_type = "text/plain";

  ret = cfFilterTextToText(in_pipe[0], out_fd, 0, &data, NULL);
  close(out_fd);
  waitpid(pid, NULL, 0);

  if (ret != 0)
  {
    fprintf(stderr, "FAIL: %s (ret=%d)\n", name, ret);
    return (1);
  }
  printf("PASS: %s\n", name);
  return (0);
}

int
main(void)
{
  cups_option_t *opts1 = NULL;
  int n1 = 0;
  cups_option_t *opts2 = NULL;
  int n2 = 0;
  int failures = 0;

  n1 = cupsAddOption("pagination", "false", n1, &opts1);
  n1 = cupsAddOption("send-ff", "false", n1, &opts1);
  failures += run_case("pagination=false send-ff=false with 6000x PWNED\\f",
                       "PWNED\f", 6000, n1, opts1);
  cupsFreeOptions(n1, opts1);

  n2 = cupsAddOption("page-left", "79", n2, &opts2);
  failures += run_case("page-left=79 with 400x \\f",
                       "\f", 400, n2, opts2);
  cupsFreeOptions(n2, opts2);

  return (failures ? 1 : 0);
}
