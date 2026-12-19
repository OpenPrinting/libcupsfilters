//
// Test for cfFilterRunAsUser(): the wrapped filter function runs as
// the requested user and group when we are root, its exit status is
// passed on, and canceling the filter chain stops it.
//
// Licensed under Apache License v2.0. See the file "LICENSE" for more
// information.
//

#include "config.h"
#include <cupsfilters/filter.h>
#include <cupsfilters/libcups2-private.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

static struct timeval	cancel_start;

static int
id_filter(int inputfd, int outputfd, int seekable,
          cf_filter_data_t *data, void *parameters)
{
  gid_t groups[64];
  int ngroups = getgroups(64, groups);

  (void)inputfd;
  (void)seekable;
  (void)data;
  (void)parameters;
  dprintf(outputfd, "%d %d %d %d\n", (int)getuid(), (int)getgid(), ngroups,
	  ngroups > 0 ? (int)groups[0] : -1);
  return (0);
}

static int
status_filter(int inputfd, int outputfd, int seekable,
              cf_filter_data_t *data, void *parameters)
{
  (void)inputfd;
  (void)outputfd;
  (void)seekable;
  (void)data;
  (void)parameters;
  return (3);
}

static int
sleep_filter(int inputfd, int outputfd, int seekable,
             cf_filter_data_t *data, void *parameters)
{
  (void)inputfd;
  (void)seekable;
  (void)data;
  (void)parameters;
  dprintf(outputfd, "%d\n", (int)getpid());
  sleep(30);
  return (0);
}

static int
canceled_after_delay(void *data)
{
  struct timeval now;

  (void)data;
  gettimeofday(&now, NULL);
  return ((now.tv_sec - cancel_start.tv_sec) * 1000000 +
	  (now.tv_usec - cancel_start.tv_usec) > 500000);
}

//
// Run [cfFilterRunAsUser(function)] via cfFilterChain(), put what
// the function wrote into buf and return the chain's status.
//

static int
run_chain(cf_filter_function_t function, int root, uid_t user, gid_t group,
          int cancel, char *buf, size_t bufsize)
{
  cf_filter_run_as_user_t params = { function, NULL, root, user, group };
  cf_filter_filter_in_chain_t filter = { cfFilterRunAsUser, &params,
					 "run-as-user" };
  cf_filter_data_t data = { 0 };
  cups_array_t *chain = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
  char tmpl[] = "/tmp/test-filter-run-as-user.XXXXXX";
  int inputfd, outputfd, readfd, result;
  ssize_t bytes;

  buf[0] = '\0';
  if (!chain || (inputfd = open("/dev/null", O_RDONLY)) < 0 ||
      (outputfd = mkstemp(tmpl)) < 0)
    return (-1);
  readfd = open(tmpl, O_RDONLY);
  unlink(tmpl);
  cupsArrayAdd(chain, &filter);
  if (cancel)
  {
    gettimeofday(&cancel_start, NULL);
    data.iscanceledfunc = canceled_after_delay;
  }
  result = cfFilterChain(inputfd, outputfd, 0, &data, chain);
  cupsArrayDelete(chain);
  if (readfd < 0)
    return (-1);
  if (cancel)
    usleep(200000);
  bytes = read(readfd, buf, bufsize - 1);
  buf[bytes > 0 ? bytes : 0] = '\0';
  close(readfd);
  return (result);
}

static int
check_id(const char *label, int root, uid_t user, gid_t group,
         uid_t expected_uid, gid_t expected_gid, int check_groups)
{
  char buf[256];
  int result, uid, gid, ngroups, group0;

  result = run_chain(id_filter, root, user, group, 0, buf, sizeof(buf));
  if (result != 0 ||
      sscanf(buf, "%d %d %d %d", &uid, &gid, &ngroups, &group0) != 4)
  {
    fprintf(stderr, "FAIL: %s: status %d, output \"%s\"\n", label, result,
	    buf);
    return (1);
  }
  printf("%s: uid %d gid %d groups %d (%d)\n", label, uid, gid, ngroups,
	 group0);
  if (uid != (int)expected_uid || gid != (int)expected_gid ||
      (check_groups && (ngroups != 1 || group0 != (int)expected_gid)))
  {
    fprintf(stderr, "FAIL: %s: expected uid %d gid %d\n", label,
	    (int)expected_uid, (int)expected_gid);
    return (1);
  }
  return (0);
}

static int
check_cancel(uid_t user, gid_t group)
{
  char buf[256];
  int result, i;
  pid_t pid;
  time_t start = time(NULL);

  result = run_chain(sleep_filter, 0, user, group, 1, buf, sizeof(buf));
  if (time(NULL) - start > 5 || result == 0 || (pid = atoi(buf)) <= 0)
  {
    fprintf(stderr, "FAIL: cancel: status %d after %d sec, output \"%s\"\n",
	    result, (int)(time(NULL) - start), buf);
    return (1);
  }
  for (i = 0; i < 50; i ++)
  {
    while (waitpid(-1, NULL, WNOHANG) > 0);
    if (kill(pid, 0) < 0 && errno == ESRCH)
    {
      printf("cancel: status %d, filter function (PID %d) is gone\n",
	     result, (int)pid);
      return (0);
    }
    usleep(100000);
  }
  fprintf(stderr, "FAIL: cancel: filter function (PID %d) still running\n",
	  (int)pid);
  kill(pid, SIGKILL);
  return (1);
}

//
// Our unflushed stdio buffers must not get written out a second time
// by the sub-process.
//

static int
check_flush(uid_t user, gid_t group)
{
  cf_filter_run_as_user_t params = { id_filter, NULL, 0, user, group };
  cf_filter_data_t data = { 0 };
  char tmpl[] = "/tmp/test-filter-run-as-user.XXXXXX", line[256];
  int fd, lines = 0;
  FILE *fp;

  if ((fd = mkstemp(tmpl)) < 0 || !(fp = fdopen(fd, "w+")))
    return (1);
  unlink(tmpl);
  fputs("buffered\n", fp);
  cfFilterRunAsUser(open("/dev/null", O_RDONLY), open("/dev/null", O_WRONLY),
		    0, &data, &params);
  rewind(fp);
  while (fgets(line, sizeof(line), fp))
    lines ++;
  fclose(fp);
  if (lines != 1)
  {
    fprintf(stderr, "FAIL: flush: buffered line written %d times\n", lines);
    return (1);
  }
  puts("flush: buffered line written once");
  return (0);
}

int
main(void)
{
  struct passwd *pw = NULL;
  char buf[256];
  int failed = 0, result;
  uid_t user;
  gid_t group;

  setbuf(stdout, NULL);

  if (getuid() == 0)
  {
    if (!(pw = getpwnam("nobody")) && !(pw = getpwnam("lp")))
    {
      puts("SKIP: No unprivileged user (nobody, lp) to switch to");
      return (77);
    }
    user = pw->pw_uid;
    group = pw->pw_gid;
    failed |= check_id("switched", 0, user, group, user, group, 1);
    failed |= check_id("root", 1, user, group, 0, getgid(), 0);

    if ((result = run_chain(id_filter, 0, 0, 0, 0, buf, sizeof(buf))) == 0 ||
	buf[0])
    {
      fprintf(stderr, "FAIL: uid 0: status %d, output \"%s\"\n", result, buf);
      failed = 1;
    }
    else
      puts("uid 0: refused");

    failed |= check_flush(user, group);
  }
  else
  {
    user = getuid() + 1;
    group = getgid() + 1;
    failed |= check_id("unprivileged", 0, user, group, getuid(), getgid(), 0);
  }

  if ((result = run_chain(status_filter, 0, user, group, 0, buf,
			  sizeof(buf))) != 3)
  {
    fprintf(stderr, "FAIL: status: got %d, expected 3\n", result);
    failed = 1;
  }
  else
    puts("status: 3 passed on");

  failed |= check_cancel(user, group);

  if (!failed)
    puts("PASS: cfFilterRunAsUser()");
  return (failed);
}
