//
// Filter functions support for libcupsfilters.
//
// Copyright © 2020-2022 by Till Kamppeter.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//


//
// Include necessary headers...
//

#include "config.h"
#include "filter.h"
#include "sandbox-private.h"
#include <limits.h>
#include <math.h>
#include <errno.h>
#include <grp.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <cups/file.h>
#include <cups/array.h>
#include <cupsfilters/libcups2-private.h>
#include <time.h>
#include <unistd.h>


extern char **environ;      // Environment variables for filter functions @private@


//
// Type definitions
//

typedef struct filter_function_pid_s    // Filter in filter chain @private@
{
  char          *name;                  // Filter executable name
  int           pid;                    // PID of filter process
} filter_function_pid_t;


//
// 'fcntl_add_cloexec()' - Add FD_CLOEXEC flag to the flags
//                         of a given file descriptor.
//

static int                // Return value of fcntl()
fcntl_add_cloexec(int fd) // File descriptor to add FD_CLOEXEC to
{
  return (fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC));
}


//
// 'fcntl_add_nonblock()' - Add O_NONBLOCK flag to the flags
//                          of a given file descriptor.
//

static int                 // Return value of fcntl()
fcntl_add_nonblock(int fd) // File descriptor to add O_NONBLOCK to
{
  return (fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK));
}


//
// 'cfCUPSLogFunc()' - Output log messages on stderr, compatible to
//                     CUPS, meaning that the debug level is
//                     represented by a prefix like "DEBUG: ", "INFO:
//                     ", ....
//

void
cfCUPSLogFunc(void *data,            // I - User data (not used)
	     cf_loglevel_t level,          // I - Log level
	     const char *message,          // I - Message format string
	     ...)                          // I - Additional arguments
{
  va_list    arglist;
  const char *prefix;                // Prefix for the log level
  char       buf[2048],              // Buffer for the line
             *mem = NULL,            // Buffer for a longer line
             *line = buf;            // The line
  size_t     prefix_len,             // Length of the prefix
             avail;                  // Room for the message in the buffer
  int        len;                    // Length of the message


  (void)data; // No extra data needed

  if (!message)
    message = "";

  switch(level)
  {
    case CF_LOGLEVEL_UNSPEC:
    case CF_LOGLEVEL_DEBUG:
    default:
      prefix = "DEBUG: ";
      break;
    case CF_LOGLEVEL_INFO:
      prefix = "INFO: ";
      break;
    case CF_LOGLEVEL_WARN:
      prefix = "WARNING: ";
      break;
    case CF_LOGLEVEL_ERROR:
    case CF_LOGLEVEL_FATAL:
      prefix = "ERROR: ";
      break;
    case CF_LOGLEVEL_CONTROL:
      prefix = "";
      break;
  }

  // Put the line together and write it with one call: all the filter
  // processes of a job write to the same pipe, and a line which got
  // mixed with the line of another process is not what CUPS expects
  // any more (lines longer than PIPE_BUF can still get mixed)
  prefix_len = strlen(prefix);
  avail      = sizeof(buf) - prefix_len;

  va_start(arglist, message);
  len = vsnprintf(line + prefix_len, avail, message, arglist);
  va_end(arglist);

  if (len >= 0 && (size_t)len >= avail &&
      (mem = malloc(prefix_len + (size_t)len + 1)) != NULL)
  {
    // The line does not fit into the buffer on the stack
    line  = mem;
    avail = (size_t)len + 1;

    va_start(arglist, message);
    len = vsnprintf(line + prefix_len, avail, message, arglist);
    va_end(arglist);
  }

  // Cut what does not fit: no memory for a long line, or the arguments
  // changed between the two passes
  if (len < 0)
    len = 0;
  else if ((size_t)len >= avail)
    len = (int)avail - 1;

  memcpy(line, prefix, prefix_len);
  line[prefix_len + (size_t)len] = '\n';
  fwrite(line, 1, prefix_len + (size_t)len + 1, stderr);
  fflush(stderr);

  free(mem);
}


//
// 'cfCUPSIsCanceledFunc()' - Return 1 if the job is canceled, which
//                            is the case when the integer pointed at
//                            by data is not zero.  A NULL pointer
//                            means the job is not canceled.
//

int                                       // O - 1 if canceled, 0 otherwise
cfCUPSIsCanceledFunc(void *data)          // I - Pointer to canceled flag (int *)
{
  return (data && *((int *)data) != 0 ? 1 : 0);
}


static cf_filter_data_ext_t *
get_filter_data_ext_entry(cups_array_t *ext_array,
			  const char *name)
{
  cf_filter_data_ext_t *entry;

  if (!ext_array || !name)
    return (NULL);

  for (entry = (cf_filter_data_ext_t *)cupsArrayGetFirst(ext_array);
       entry;
       entry = (cf_filter_data_ext_t *)cupsArrayGetNext(ext_array))
    if (strcmp(entry->name, name) == 0)
      break;

  return (entry);
}


//
// 'cfFilterDataAddExt()' - Add or replace an extension record in the filter data.
//

void *                                     //  O - Replaced extension record, or NULL if none was replaced
cfFilterDataAddExt(cf_filter_data_t *data, // I - Filter data record
		   const char *name,                   // I - Name of extension
		   void *ext)                          // I - Extension record to be added
{
  cf_filter_data_ext_t *entry;
  void *old_ext = NULL;

  if (!data || !name || !ext)
    return (NULL);

  if (data->extension == NULL)
    data->extension = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);

  if (data->extension == NULL)
    return (NULL);

  if ((entry = get_filter_data_ext_entry(data->extension, name)) != NULL)
  {
    old_ext = entry->ext;
    entry->ext = ext;
  }
  else
  {
    entry = (cf_filter_data_ext_t *)calloc(1, sizeof(cf_filter_data_ext_t));
    if (entry)
    {
      entry->name = strdup(name);
      entry->ext = ext;
      cupsArrayAdd(data->extension, entry);
    }
  }

  return (old_ext);
}


//
// 'cfFilterDataGetExt()' - Get an extension record from the filter data.
//

void *                                             // O - Extension record, or NULL 
cfFilterDataGetExt(cf_filter_data_t *data,         // I - Filter data record
		   const char *name)                           // I - Name of extension
{
  cf_filter_data_ext_t *entry;

  if (!data || !name || data->extension == NULL)
    return (NULL);

  if ((entry = get_filter_data_ext_entry(data->extension, name)) != NULL)
    return (entry->ext);
  else
    return (NULL);
}


//
// 'cfFilterDataRemoveExt()' - Remove an extension record from the filter data and return it.
//

void *                                             // O - Extension record, or NULL
cfFilterDataRemoveExt(cf_filter_data_t *data,      // I - Filter data record
		      const char *name)                        // I - Name of extension
{
  cf_filter_data_ext_t *entry;
  void *ext = NULL;

  if (!data || !name || data->extension == NULL)
    return (NULL);

  if ((entry = get_filter_data_ext_entry(data->extension, name)) != NULL)
  {
    ext = entry->ext;
    cupsArrayRemove(data->extension, entry);
    free(entry->name);
    free(entry);
    if (cupsArrayGetCount(data->extension) == 0)
    {
      cupsArrayDelete(data->extension);
      data->extension = NULL;
    }
    return (ext);
  }
  else
    return (NULL);
}


//
// 'cfFilterGetEnvVar()' - Auxiliary function for cfFilterExternal(),
//                         gets value of an environment variable in a
//                         list of environment variables as used by
//                         the execve() function.
//
//

char *				                 // O - Value of variable, or NULL
cfFilterGetEnvVar(char *name,	// I - Name of environment variable to read
		  char **env)	            // I - List of environment variable 
{
  int i = 0;


  if (env)
    for (i = 0; env[i]; i ++)
      if (strncmp(env[i], name, strlen(name)) == 0 &&
	  strlen(env[i]) > strlen(name) &&
	  env[i][strlen(name)] == '=')
	return (env[i] + strlen(name) + 1);

  return (NULL);
}


//
// 'cfFilterAddEnvVar()' - Add or replace an environment variable in an environment list.
//

int				                         // O - Index of inserted entry, or -1 on error
cfFilterAddEnvVar(char *name,      // I - Name of environment variable to set
		  char *value,                 // I - Value of environment variable to set
		  char ***env)                 // I - List of environment variable
{
  char *p;
  int i = 0,
      name_len;


  if (!name || !env || !name[0])
    return (-1);

  // Assemble a "VAR=VALUE" string and the string length of "VAR"
  if ((p = strchr(name, '=')) != NULL)
  {
    // User supplied "VAR=VALUE" as name and NULL as value
    if (value)
      return (-1);
    name_len = p - name;
    p = strdup(name);
    if (!p)
      return (-1);
  }
  else
  {
    // User supplied variable name and value as the name and as the value
    name_len = strlen(name);
    p = (char *)calloc(strlen(name) + (value ? strlen(value) : 0) + 2,
		       sizeof(char));
    if (!p)
      return (-1);
    sprintf(p, "%s=%s", name, (value ? value : ""));
  }

  // Check whether we already have this variable in the list and update its
  // value if it is there
  if (*env)
    for (i = 0; (*env)[i]; i ++)
      if (strncmp((*env)[i], p, name_len) == 0 && (*env)[i][name_len] == '=')
      {
	free((*env)[i]);
	(*env)[i] = p;
	return (i);
      }

  // Add the variable as new item to the list
  {
    char **tmp_env = (char **)realloc(*env, (i + 2) * sizeof(char *));

    if (!tmp_env)
    {
      free(p);
      return (-1);
    }
    *env = tmp_env;
  }
  (*env)[i] = p;
  (*env)[i + 1] = NULL;
  return (i);
}


//
// 'cfFilterTee()' - This filter function is mainly for debugging. it
//                   resembles the "tee" utility, passing through the
//                   data unfiltered and copying it to a file. The
//                   file name is simply given as parameter. This
//                   makes using the function easy (add it as item of
//                   a filter chain called via cfFilterChain()) and
//                   can even be used more than once in the same
//                   filter chain (using different file names). In
//                   case of write error to the copy file, copying is
//                   stopped but the rest of the job is passed on to
//                   the next filter. If NULL is supplied as file
//                   name, the data is simply passed through without
//                   getting copied.
//

int                                 // O - 0 on success, -1 on error
cfFilterTee(int inputfd,            // I - File descriptor input stream
	    int outputfd,                 // I - File descriptor output stream
	    int inputseekable,            // I - Is input stream seekable? (unused)
	    cf_filter_data_t *data,       // I - Job and printer data
	    void *parameters)            // I - File name (const char *) 
{
  const char           *filename = (const char *)parameters;
  ssize_t	       bytes, total = 0;      // Bytes read/written
  char	               buffer[65536];         // Read/write buffer
  cf_logfunc_t         log = data->logfunc;   // Log function
  void                 *ld = data->logdata;   // log function data
  int                  teefd = -1;            // File descriptor for "tee"ed
                                              // copy


  (void)inputseekable;

  // Open the "tee"ed copy file
  if (filename)
    teefd = open(filename, O_CREAT | O_WRONLY, S_IRUSR | S_IWUSR);

  while ((bytes = read(inputfd, buffer, sizeof(buffer))) > 0)
  {
    total += bytes;
    if (log)
      log(ld, CF_LOGLEVEL_DEBUG,
	  "cfFilterTee (%s): Passing on%s %d bytes, total %d bytes.",
	  filename, teefd >= 0 ? " and copying" : "", bytes, total);

    if (teefd >= 0)
      if (write(teefd, buffer, (size_t)bytes) != bytes)
      {
	if (log)
	  log(ld, CF_LOGLEVEL_ERROR,
	      "cfFilterTee (%s): Unable to write %d bytes to the copy, stopping copy, continuing job output.",
	      filename, (int)bytes);
	close(teefd);
	teefd = -1;
      }

    if (write(outputfd, buffer, (size_t)bytes) != bytes)
    {
      if (log)
	log(ld, CF_LOGLEVEL_ERROR,
	    "cfFilterTee (%s): Unable to pass on %d bytes.",
	    filename, (int)bytes);
      if (teefd >= 0)
	close(teefd);
      if (inputfd >= 0)
	close(inputfd);
      if (outputfd >= 0 && outputfd != inputfd)
	close(outputfd);
      return (1);
    }
  }

  if (teefd >= 0)
    close(teefd);
  if (inputfd >= 0)
    close(inputfd);
  if (outputfd >= 0 && outputfd != inputfd)
    close(outputfd);
  return (0);
}


//
// 'cfFilterPOpen()' - Create a pipe to a filter function and
//                     return a file descriptor for communicating with it.
//

int                                   // O - File descriptor
cfFilterPOpen(cf_filter_function_t filter_func,
	                              // I - Filter function
	      int inputfd,            // I - File descriptor input stream or -1
	      int outputfd,           // I - File descriptor output stream or -1
	      int inputseekable,      // I - Is input stream seekable?
	      cf_filter_data_t *data, // I - Job and printer data
	      void *parameters,       // I - Filter-specific parameters
	      int *filter_pid)        // O - PID of forked filter process
{
  int		pipefds[2],           // Pipes for filters
		pid,		      // Process ID of filter
                ret,
                infd, outfd;          // Temporary file descriptors
  cf_logfunc_t log = data->logfunc;
  void          *ld = data->logdata;


  //
  // Check file descriptors...
  //

  if (inputfd < 0 && outputfd < 0)
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR,
	  "cfFilterPOpen: Either inputfd or outputfd must be < 0, not both");
    return (-1);
  }

  if (inputfd >= 0 && outputfd >= 0)
  {
    if (log)
      log(ld, CF_LOGLEVEL_ERROR,
	  "cfFilterPOpen: One of inputfd or outputfd must be < 0");
    return (-1);
  }

  //
  // Ignore broken pipe signals...
  //

  signal(SIGPIPE, SIG_IGN);

  //
  // Open a pipe ...
  //

  if (pipe(pipefds) < 0)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPOpen: Could not create pipe for %s: %s",
		 inputfd < 0 ? "input" : "output",
		 strerror(errno));
    return (-1);
  }

  // The child ends with exit(), which would write out a copy of our
  // unflushed stdio buffers
  fflush(NULL);

  if ((pid = fork()) == 0)
  {
    //
    // Child process goes here...
    //
    // Update input and output FDs as needed...
    //

    if (inputfd < 0)
    {
      inputseekable = 0;
      infd = pipefds[0];
      outfd = outputfd;
      close(pipefds[1]);
    }
    else
    {
      infd = inputfd;
      outfd = pipefds[1];
      close(pipefds[0]);
    }

    //
    // Give up the access to the system which a conversion does not need...
    //

    _cfSandboxRestrict(filter_func, parameters, infd, outfd, data);

    //
    // Execute filter function...
    //

    ret = (filter_func)(infd, outfd, inputseekable, data, parameters);

    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterPOpen: Filter function completed with status %d.",
		 ret);
    exit(ret);

  }
  else if (pid > 0)
  {
    if (log) log(ld, CF_LOGLEVEL_INFO,
		 "cfFilterPOpen: Filter function (PID %d) started.", pid);

    //
    // Save PID for waiting for or terminating the sub-process
    //

    *filter_pid = pid;

    //
    // Return file descriptor to stream to or from
    //

    if (inputfd < 0)
    {
      close(pipefds[0]);
      return (pipefds[1]);
    }
    else
    {
      close(pipefds[1]);
      return (pipefds[0]);
    }

  }
  else
  {

    //
    // fork() error
    //

    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterPOpen: Could not fork to start filter function: %s",
		 strerror(errno));
    close(pipefds[0]);
    close(pipefds[1]);
    return (-1);
  }
}


//
// 'cfFilterPClose()' - Close a piped stream created with
//                      cfFilterPOpen() and wait for the filter process to finish.
//

int                                // O - 0 on success, -1 on error
cfFilterPClose(int fd,             // I - Pipe file descriptor
	       int filter_pid,           // I - PID of forked filter process
	       cf_filter_data_t *data)   // O - Job and printer data
{
  int		status,		 // Exit status
                retval;		 // Return value
  cf_logfunc_t log = data->logfunc;
  void          *ld = data->logdata;


  //
  // close the stream...
  //

  if (fd >= 0)
    close(fd);

  //
  // Wait for the child process to exit...
  //

  retval = 0;

 retry_wait:
  if (waitpid (filter_pid, &status, 0) == -1)
  {
    if (errno == EINTR)
      goto retry_wait;
    if (log)
      log(ld, CF_LOGLEVEL_DEBUG,
	  "cfFilterPClose: Filter function (PID %d) stopped with an error: %s!",
	  filter_pid, strerror(errno));
    goto out;
  }

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
               "cfFilterPClose: Filter function (PID %d) exited with no errors.",
               filter_pid);

  // How did the filter function terminate
  if (WIFEXITED(status))
    // Via exit() anywhere or return() in the main() function
    retval = WEXITSTATUS(status);
  else if (WIFSIGNALED(status))
    // Via signal
    retval = 256 * WTERMSIG(status);

 out:
  return (retval);
}


//
// 'compare_filter_pids()' - Compare two filter PIDs...
//

static int					// O - Result of comparison
compare_filter_pids(filter_function_pid_t *a,	// I - First filter
		    filter_function_pid_t *b)	// I - Second filter
{
  return (a->pid - b->pid);
}


//
// 'cfFilterChain()' - Call filter functions in a chain to perform a data
//                     format conversion which none of the individual
//                     filter functions can do alone.
//

static void
cf_kill_and_reap_filters(cups_array_t *pids)
{
  filter_function_pid_t *pid_entry;
  int status;

  if (!pids || cupsArrayGetCount(pids) == 0)
    return;

  for (pid_entry = (filter_function_pid_t *)cupsArrayGetFirst(pids);
       pid_entry;
       pid_entry = (filter_function_pid_t *)cupsArrayGetNext(pids))
    kill(pid_entry->pid, SIGTERM);

  // Give filters a brief grace period to handle SIGTERM before escalating to SIGKILL
  for (int attempt = 0; attempt < 50 && cupsArrayGetCount(pids) > 0; attempt ++)
  {
    for (int idx = 0; idx < cupsArrayGetCount(pids); )
    {
      pid_entry = (filter_function_pid_t *)cupsArrayGetElement(pids, idx);
      if (!pid_entry)
        break;
      pid_t pid = waitpid(pid_entry->pid, &status, WNOHANG);
      if (pid == 0)
      {
        idx ++;
      }
      else if (pid < 0 && errno == EINTR)
      {
        continue;
      }
      else
      {
        cupsArrayRemove(pids, pid_entry);
        free(pid_entry);
      }
    }
    if (cupsArrayGetCount(pids) > 0)
      usleep(10000);
  }

  while (cupsArrayGetCount(pids) > 0)
  {
    pid_entry = (filter_function_pid_t *)cupsArrayGetFirst(pids);
    if (!pid_entry)
      break;
    kill(pid_entry->pid, SIGKILL);
    while (waitpid(pid_entry->pid, &status, 0) < 0 && errno == EINTR);
    cupsArrayRemove(pids, pid_entry);
    free(pid_entry);
  }
}


int                                // O - 0 on success, -1 on error
cfFilterChain(int inputfd,         // I - File descriptor input stream
	      int outputfd,        // I - File descriptor output stream
	      int inputseekable,   // I - Is input stream seekable?
	      cf_filter_data_t *data,
	                           // I - Job and printer data
	      void *parameters)    // I - Filter-specific parameters
{
  cups_array_t  *filter_chain = (cups_array_t *)parameters;
  cf_filter_filter_in_chain_t *filter,  // Current filter
		*next;		     // Next filter
  int		current,	     // Current filter
		filterfds[2][2],     // Pipes for filters
		pid,		     // Process ID of filter
		status,		     // Exit status
		retval,		     // Return value
		ret;
  int		last_pid = -1,	     // Process ID of last filter in chain
		last_status = 0;     // Exit status of last filter in chain
  int		infd, outfd;         // Temporary file descriptors
  char          buf[4096];
  ssize_t       bytes;
  cups_array_t	*pids;		     // Executed filters array
  filter_function_pid_t	*pid_entry;  // Entry in executed filters array
  cf_logfunc_t log = data->logfunc;
  void          *ld = data->logdata;
  cf_filter_iscanceledfunc_t iscanceled = data->iscanceledfunc;
  void          *icd = data->iscanceleddata;


  //
  // Ignore broken pipe signals...
  //

  signal(SIGPIPE, SIG_IGN);

  //
  // Remove NULL filters...
  //

  retval = 0;

  for (filter = (cf_filter_filter_in_chain_t *)cupsArrayGetFirst(filter_chain);
       filter;
       filter = (cf_filter_filter_in_chain_t *)cupsArrayGetNext(filter_chain))
  {
    if (!filter->function)
    {
      if (log) log(ld, CF_LOGLEVEL_INFO,
		   "cfFilterChain: Invalid filter: %s - Removing...",
		   filter->name ? filter->name : "Unspecified");
      cupsArrayRemove(filter_chain, filter);
    }
    else
      if (log) log(ld, CF_LOGLEVEL_INFO,
		   "cfFilterChain: Running filter: %s",
		   filter->name ? filter->name : "Unspecified");
  }

  //
  // Empty filter chain -> Pass through the data unchanged
  //

  if (cupsArrayGetCount(filter_chain) == 0)
  {
    if (log) log(ld, CF_LOGLEVEL_INFO,
		 "cfFilterChain: No filter at all in chain, passing through the data.");
    while ((bytes = read(inputfd, buf, sizeof(buf))) > 0)
      if (write(outputfd, buf, bytes) < bytes)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterChain: Data write error: %s", strerror(errno));
	retval = 1;
	break;
      }
    if (bytes < 0)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterChain: Data read error: %s", strerror(errno));
      retval = 1;
    }
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0 && outputfd != inputfd)
      close(outputfd);
    return (retval);
  }

  //
  // Execute all of the filters...
  //

  pids            = cupsArrayNew((cups_array_cb_t)compare_filter_pids, NULL,
				 NULL, 0, NULL, NULL);
  if (!pids)
  {
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0 && outputfd != inputfd)
      close(outputfd);
    return (1);
  }
  current         = 0;
  filterfds[0][0] = inputfd;
  filterfds[0][1] = -1;
  filterfds[1][0] = -1;
  filterfds[1][1] = -1;

  for (filter = (cf_filter_filter_in_chain_t *)cupsArrayGetFirst(filter_chain);
       filter;
       filter = next, current = 1 - current)
  {
    next = (cf_filter_filter_in_chain_t *)cupsArrayGetNext(filter_chain);

    if (filterfds[1 - current][0] > 1)
    {
      if (filterfds[1 - current][0] != outputfd)
        close(filterfds[1 - current][0]);
      filterfds[1 - current][0] = -1;
    }
    if (filterfds[1 - current][1] > 1)
    {
      if (filterfds[1 - current][1] != outputfd)
        close(filterfds[1 - current][1]);
      filterfds[1 - current][1] = -1;
    }

    if (next)
    {
      if (pipe(filterfds[1 - current]) < 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterChain: Could not create pipe for output of %s: %s",
		     filter->name ? filter->name : "Unspecified filter",
		     strerror(errno));
        retval = 1;
        break;
      }
      fcntl_add_cloexec(filterfds[1 - current][0]);
      fcntl_add_cloexec(filterfds[1 - current][1]);
    }
    else
      filterfds[1 - current][1] = outputfd;

    pid_entry = malloc(sizeof(filter_function_pid_t));
    if (!pid_entry)
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterChain: Unable to allocate filter PID entry");
      retval = 1;
      break;
    }

    // The child ends with exit(), which would write out a copy of our
    // unflushed stdio buffers
    fflush(NULL);

    if ((pid = fork()) == 0)
    {
      free(pid_entry);
      //
      // Child process goes here...
      //
      // Update input and output FDs as needed...
      //

      infd = filterfds[current][0];
      outfd = filterfds[1 - current][1];
      if (filterfds[current][1] > 1 && filterfds[current][1] != infd &&
	  filterfds[current][1] != outfd)
	close(filterfds[current][1]);
      if (filterfds[1 - current][0] > 1 && filterfds[1 - current][0] != infd &&
	  filterfds[1 - current][0] != outfd)
	close(filterfds[1 - current][0]);

      if (infd < 0)
	infd = open("/dev/null", O_RDONLY);

      if (outfd < 0)
	outfd = open("/dev/null", O_WRONLY);

      //
      // Give up the access to the system which a conversion does not need...
      //

      _cfSandboxRestrict(filter->function, filter->parameters, infd, outfd,
			 data);

      //
      // Execute filter function...
      //

      ret = (filter->function)(infd, outfd, inputseekable, data,
			       filter->parameters);

      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterChain: %s completed with status %d.",
		   filter->name ? filter->name : "Unspecified filter", ret);
      exit(ret);

    }
    else if (pid > 0)
    {
      if (log) log(ld, CF_LOGLEVEL_INFO,
		   "cfFilterChain: %s (PID %d) started.",
		   filter->name ? filter->name : "Unspecified filter", pid);

      pid_entry->pid = pid;
      pid_entry->name = filter->name ? filter->name : "Unspecified filter";
      if (!next)
	last_pid = pid;
      if (!cupsArrayAdd(pids, pid_entry))
      {
        kill(pid, SIGKILL);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR);
        free(pid_entry);
        retval = 1;
        break;
      }
    }
    else
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterChain: Could not fork to start %s: %s",
		   filter->name ? filter->name : "Unspecified filter",
		   strerror(errno));
      free(pid_entry);
      retval = 1;
      break;
    }

    inputseekable = 0;
  }

  //
  // Close remaining pipes...
  //

  if (filterfds[0][0] > 1)
    close(filterfds[0][0]);
  if (filterfds[0][1] > 1 && filterfds[0][1] != filterfds[0][0])
    close(filterfds[0][1]);
  if (filterfds[1][0] > 1 && filterfds[1][0] != filterfds[0][0] &&
      filterfds[1][0] != filterfds[0][1])
    close(filterfds[1][0]);
  if (filterfds[1][1] > 1 && filterfds[1][1] != filterfds[0][0] &&
      filterfds[1][1] != filterfds[0][1] &&
      filterfds[1][1] != filterfds[1][0])
    close(filterfds[1][1]);
  if (outputfd > 1 && outputfd != filterfds[0][0] &&
      outputfd != filterfds[0][1] && outputfd != filterfds[1][0] &&
      outputfd != filterfds[1][1])
    close(outputfd);

  //
  // Start dynamic timeout clock on first filter exit.  When a filter
  // process exits (zero or non-zero), record the time.  Then, if any
  // filter continues running more than 60 seconds after that event,
  // kill all remaining filter processes.
  //
  time_t first_exit_time = 0;
  while (cupsArrayGetCount(pids) > 0)
  {
    int reaped = 0;
    int canceled = 0;

    if (iscanceled && iscanceled(icd))
    {
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
                   "cfFilterChain: Job canceled, killing filters ...");
      cf_kill_and_reap_filters(pids);
      retval = 1;
      break;
    }

    for (int idx = 0; idx < cupsArrayGetCount(pids); )
    {
      pid_entry = (filter_function_pid_t *)cupsArrayGetElement(pids, idx);
      if (!pid_entry)
        break;

      pid = waitpid(pid_entry->pid, &status, WNOHANG);
      if (pid == 0)
      {
        idx ++;
      }
      else if (pid < 0)
      {
        if (errno == EINTR)
        {
          if (iscanceled && iscanceled(icd))
          {
            if (log) log(ld, CF_LOGLEVEL_DEBUG,
                         "cfFilterChain: Job canceled, killing filters ...");
            cf_kill_and_reap_filters(pids);
            retval = 1;
            canceled = 1;
            break;
          }
          continue;
        }
        else
        {
          cupsArrayRemove(pids, pid_entry);
          free(pid_entry);
        }
      }
      else
      {
        reaped = 1;
        cupsArrayRemove(pids, pid_entry);
        if (status)
        {
          if (WIFEXITED(status))
          {
            if (log) log(ld, CF_LOGLEVEL_ERROR,
                         "cfFilterChain: %s (PID %d) stopped with status %d",
                         pid_entry->name, pid, WEXITSTATUS(status));
            if (pid == last_pid)
              last_status = WEXITSTATUS(status);
          }
          else
          {
            if (log) log(ld, CF_LOGLEVEL_ERROR,
                         "cfFilterChain: %s (PID %d) crashed on signal %d",
                         pid_entry->name, pid, WTERMSIG(status));
          }
          retval = 1;
        }
        else
        {
          if (log) log(ld, CF_LOGLEVEL_INFO,
                       "cfFilterChain: %s (PID %d) exited with no errors.",
                       pid_entry->name, pid);
        }
        free(pid_entry);
        if (retval && !first_exit_time)
          first_exit_time = time(NULL);
      }
    }

    if (canceled || cupsArrayGetCount(pids) == 0)
      break;

    if (!reaped)
    {
      if (first_exit_time && (time(NULL) - first_exit_time) > 60)
      {
        if (log) log(ld, CF_LOGLEVEL_ERROR,
                     "cfFilterChain: Timeout expired, killing hanging filters ...");
        cf_kill_and_reap_filters(pids);
        retval = 1;
        break;
      }
      usleep(10000);
    }
  }

  cupsArrayDelete(pids);

  //
  // Return the exit status of the last filter in the chain (usually a
  // CUPS backend) if it failed, so that the caller can pass it on, for
  // example CUPS_BACKEND_CANCEL for a job canceled at the printer
  //

  if (retval && last_status)
    retval = last_status;

  return (retval);
}


//
// 'sanitize_device_uri()' - Remove authentication info from a device URI
//

static char *                           // O - Sanitized URI
sanitize_device_uri(const char *uri,	// I - Device URI
		    char *buf,          // I - Buffer for output
		    size_t bufsize)     // I - Size of buffer
{
  char	*start,				// Start of data after scheme
	*slash,				// First slash after scheme://
	*ptr;				// Pointer into user@host:port part


  // URI not supplied
  if (!uri)
    return (NULL);

  // Copy the device URI to a temporary buffer so we can sanitize any auth
  // info in it...
  strncpy(buf, uri, bufsize - 1);
  buf[bufsize - 1] = '\0';

  // Find the end of the scheme:// part...
  if ((ptr = strchr(buf, ':')) != NULL)
  {
    for (start = ptr + 1; *start; start ++)
      if (*start != '/')
        break;

    // Find the next slash (/) in the URI...
    if ((slash = strchr(start, '/')) == NULL)
      slash = start + strlen(start);	// No slash, point to the end

    // Check for an @ sign before the slash...
    if ((ptr = strchr(start, '@')) != NULL && ptr < slash)
    {
      // Found an @ sign and it is before the resource part, so we have
      // an authentication string.  Copy the remaining URI over the
      // authentication string...
      memmove(start, ptr + 1, strlen(ptr + 1) + 1);
    }
  }

  // Return the sanitized URI...
  return (buf);
}


//
// 'external_sigterm()' - Forward SIGTERM to the sub-processes of
//                        cfFilterExternal().
//

// Per process, so cfFilterExternal() is not thread safe
static volatile pid_t external_pid = 0,
		      external_log_pid = 0;
static struct sigaction external_oldaction;

static void
external_sigterm(int sig,		// I - Signal number
		 siginfo_t *info,	// I - Signal information
		 void *context)		// I - Signal context
{
  if (external_pid > 0)
    kill(external_pid, sig);
  if (external_log_pid > 0)
    kill(external_log_pid, sig);

  // Also call the caller's own handler
  if (external_oldaction.sa_handler == SIG_DFL ||
      external_oldaction.sa_handler == SIG_IGN)
    return;
  if (external_oldaction.sa_flags & SA_SIGINFO)
    external_oldaction.sa_sigaction(sig, info, context);
  else
    external_oldaction.sa_handler(sig);
}


//
// 'cfFilterExternal()' - Filter function which calls an external
//                        classic CUPS filter or System V interface
//                        script, for example a (proprietary) printer
//                        driver which cannot be converted to a filter
//                        function or if it is too awkward or risky to
//                        convert for example when the printer
//                        hardware is not available for testing.
//
//

int                                        // O - 0 on success, -1 on error
cfFilterExternal(int inputfd,              // I - File descriptor input stream
		 int outputfd,             // I - File descriptor output stream
		 int inputseekable,        // I - Is input stream seekable?
		 cf_filter_data_t *data,   // I - Job and printer data
		 void *parameters)         // I - Filter-specific parameters
{
  cf_filter_external_t *params = (cf_filter_external_t *)parameters;
  int           i;
  int           is_backend = 0;      // Do we call a CUPS backend?
  int           fds_closed = 0;      // Have inputfd/outputfd been closed?
  int		pid,		     // Process ID of filter
                stderrpid,           // Process ID for stderr logging process
                wpid;                // PID reported as terminated
  int		fd;		     // Temporary file descriptor
  int           backfd, sidefd;      // file descriptors for back and side
                                     // channels
  int           stderrpipe[2];       // Pipe to log stderr
  cups_file_t   *fp;                 // File pointer to read log lines
  char          tmp_name[BUFSIZ] = "";
  char          buf[2048];           // Log line buffer
  cf_loglevel_t log_level;           // Log level of filter's log message
  char          *ptr1, *ptr2,
                *msg,                // Filter log message
                *filter_name;        // Filter name for logging
  char          filter_path[1024];   // Full path of the filter
  char          **argv = NULL,		     // Command line args for filter
                **envp = NULL;       // Environment variables for filter
  int           num_all_options = 0;
  cups_option_t *all_options = NULL;
  char          job_id_str[16],
                copies_str[16],
                *options_str = NULL;
  cups_option_t *opt;
  int           status = 65536;
  int           wstatus;
  cf_logfunc_t  log = data->logfunc;
  void          *ld = data->logdata;
  cf_filter_iscanceledfunc_t iscanceled = data->iscanceledfunc;
  void          *icd = data->iscanceleddata;
  struct sigaction action, oldaction;
  sigset_t      mask, oldmask;
  int           forwarding = 0;


  if (!params->filter || !params->filter[0])
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterExternal: Filter executable path/command not specified");
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0 && outputfd != inputfd)
      close(outputfd);
    return (1);
  }

  // Check whether back/side channel FDs are valid and not all-zero
  // from calloc'ed filter_data
  if (data->back_pipe[0] == 0 && data->back_pipe[1] == 0)
    data->back_pipe[0] = data->back_pipe[1] = -1;
  if (data->side_pipe[0] == 0 && data->side_pipe[1] == 0)
    data->side_pipe[0] = data->side_pipe[1] = -1;

  // Select the correct end of the back/side channel pipes:
  // [0] for filters, [1] for backends
  is_backend = (params->exec_mode > 0 ? 1 : 0);
  backfd = data->back_pipe[is_backend];
  sidefd = data->side_pipe[is_backend];

  // Filter name for logging
  if ((filter_name = strrchr((char *)params->filter, '/')) != NULL)
    filter_name ++;
  else
    filter_name = (char *)params->filter;

  //
  // Ignore broken pipe signals...
  //

  signal(SIGPIPE, SIG_IGN);

  //
  // Copy the current environment variables and add the ones from the
  // parameters
  //

  // Copy the environment in which the caller got started
  if (environ)
    for (i = 0; environ[i]; i ++)
      cfFilterAddEnvVar(environ[i], NULL, &envp);

  // Set the environment variables given by the parameters
  if (params->envp)
    for (i = 0; params->envp[i]; i ++)
      cfFilterAddEnvVar(params->envp[i], NULL, &envp);

  // Add CUPS_SERVERBIN to the beginning of PATH
  ptr1 = cfFilterGetEnvVar("PATH", envp);
  ptr2 = cfFilterGetEnvVar("CUPS_SERVERBIN", envp);
  if (ptr2 && ptr2[0])
  {
    if (ptr1 && ptr1[0])
    {
      snprintf(buf, sizeof(buf), "%s/%s:%s",
	       ptr2, params->exec_mode > 0 ? "backend" : "filter", ptr1);
      ptr1 = buf;
    }
    else
      ptr1 = ptr2;
    cfFilterAddEnvVar("PATH", ptr1, &envp);
  }

  // Determine full path for the filter
  if (params->filter[0] == '/' ||
      (ptr1 = cfFilterGetEnvVar("CUPS_SERVERBIN", envp)) == NULL || !ptr1[0])
  {
    strncpy(filter_path, params->filter, sizeof(filter_path) - 1);
    filter_path[sizeof(filter_path) - 1] = '\0';
  }
  else
    snprintf(filter_path, sizeof(filter_path), "%s/%s/%s", ptr1,
	     params->exec_mode > 0 ? "backend" : "filter", params->filter);

  // Log the resulting list of environment variable settings
  // (with any authentication info removed)
  if (log)
  {
    for (i = 0; envp[i]; i ++)
      if (!strncmp(envp[i], "AUTH_", 5))
	log(ld, CF_LOGLEVEL_DEBUG,
	    "cfFilterExternal (%s): envp[%d]: AUTH_%c****",
	    filter_name, i, envp[i][5]);
      else if (!strncmp(envp[i], "DEVICE_URI=", 11))
	log(ld, CF_LOGLEVEL_DEBUG,
	    "cfFilterExternal (%s): envp[%d]: DEVICE_URI=%s",
	    filter_name, i, sanitize_device_uri(envp[i] + 11,
						buf, sizeof(buf)));
      else
	log(ld, CF_LOGLEVEL_DEBUG, "cfFilterExternal (%s): envp[%d]: %s",
	    filter_name, i, envp[i]);
  }

  if (params->exec_mode < 2)
  {
    //
    // Filter or backend for job execution
    //

    //
    // Join the options from the filter data and from the parameters
    // If an option is present in both filter data and parameters, the
    // value in the filter data has priority
    //

    for (i = 0, opt = params->options; i < params->num_options; i ++, opt ++)
      num_all_options = cupsAddOption(opt->name, opt->value, num_all_options,
				      &all_options);
    for (i = 0, opt = data->options; i < data->num_options; i ++, opt ++)
      num_all_options = cupsAddOption(opt->name, opt->value, num_all_options,
				      &all_options);

    //
    // Create command line arguments for the CUPS filter
    //

    if (params->exec_mode >= 0)
      // CUPS filter or backend

      // CUPS filter allow input via stdin, so no 6th command line
      // argument needed
      argv = (char **)calloc(7, sizeof(char *));
    else
    {
      // System V interface script

      // Needs input via file name as 6th command line
      // argument, not via stdin
      argv = (char **)calloc(8, sizeof(char *));

      fd = cupsCreateTempFd(NULL, NULL, tmp_name, sizeof(tmp_name));
      if (fd < 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterExternal: Can't create temporary file.");
	status = 1;
	goto out;
      }
      int bytes;
      while ((bytes = read(inputfd, buf, sizeof(buf))) > 0)
      {
	if (write(fd, buf, bytes) != bytes)
	{
	  if (log) log(ld, CF_LOGLEVEL_ERROR,
		       "cfFilterExternal: Can't copy input data to temporary file.");
	  close(fd);
	  status = 1;
	  goto out;
	}
      }
      close(fd);
      if (inputfd >= 0 && inputfd != outputfd)
	close(inputfd);
      inputfd = open("/dev/null", O_RDONLY);
    }

    // Numeric parameters
    snprintf(job_id_str, sizeof(job_id_str) - 1, "%d",
	     data->job_id > 0 ? data->job_id : 1);
    snprintf(copies_str, sizeof(copies_str) - 1, "%d",
	     data->copies > 0 ? data->copies : 1);

    // Options, build string of "Name1=Value1 Name2=Value2 ..." but use
    // "Name" and "noName" instead for boolean options
    for (i = 0, opt = all_options; i < num_all_options; i ++, opt ++)
    {
      if (strcasecmp(opt->value, "true") == 0 ||
	  strcasecmp(opt->value, "false") == 0)
      {
      char *temp_str =
        (char *)realloc(options_str,
            ((options_str ? strlen(options_str) : 0) +
            strlen(opt->name) +
            (strcasecmp(opt->value, "false") == 0 ? 2 : 0) + 2) *
            sizeof(char));
      if (!temp_str)
      {
        if (log) log(ld, CF_LOGLEVEL_ERROR, "cfFilterExternal: Memory allocation failed for options");
        free(options_str);
        options_str = NULL;
        status = 1;
        goto out;
      }
      options_str = temp_str;
      if (i == 0)
        options_str[0] = '\0';
      sprintf(options_str + strlen(options_str), " %s%s",
        (strcasecmp(opt->value, "false") == 0 ? "no" : ""), opt->name);
      }
      else
      {
      char *temp_str =
        (char *)realloc(options_str,
            ((options_str ? strlen(options_str) : 0) +
            strlen(opt->name) + strlen(opt->value) + 3) *
            sizeof(char));
      if (!temp_str)
      {
        if (log) log(ld, CF_LOGLEVEL_ERROR, "cfFilterExternal: Memory allocation failed for options");
        free(options_str);
        options_str = NULL;
        status = 1;
        goto out;
      }
      options_str = temp_str;
      if (i == 0)
        options_str[0] = '\0';
      sprintf(options_str + strlen(options_str), " %s=%s", opt->name,
        opt->value);
      }
    }
    // Find DEVICE_URI environment variable
    if (params->exec_mode > 0)
      for (i = 0; envp[i]; i ++)
	if (strncmp(envp[i], "DEVICE_URI=", 11) == 0)
	  break;

    // Add items to array
    argv[0] = strdup((params->exec_mode > 0 && envp[i] ?
		      (char *)sanitize_device_uri(envp[i] + 11,
						  buf, sizeof(buf)) :
		       (data->printer ? data->printer :
			(char *)params->filter)));
    argv[1] = job_id_str;
    argv[2] = data->job_user ? data->job_user : "Unknown";
    argv[3] = data->job_title ? data->job_title : "Untitled";
    argv[4] = copies_str;
    argv[5] = options_str ? options_str + 1 : "";
    if (params->exec_mode >= 0)
      // CUPS Filter/backend: Input from stdin
      argv[6] = NULL;
    else
    {
      // System V Interface: Input file from 6th argument
      argv[6] = tmp_name;
      argv[7] = NULL;
    }
  }
  else
  {
    //
    // Backend in device discovery mode
    //

    argv = (char **)calloc(2, sizeof(char *));
    if (!argv)
    {
      status = 1;
      goto out;
    }
    argv[0] = strdup((char *)params->filter);
    if (!argv[0])
    {
      status = 1;
      goto out;
    }
    argv[1] = NULL;
  }

  // Log the arguments
  if (log)
    for (i = 0; argv[i]; i ++)
      log(ld, CF_LOGLEVEL_DEBUG, "cfFilterExternal (%s): argv[%d]: %s",
	  filter_name, i, argv[i]);

  //
  // Execute the filter
  //

  if (pipe(stderrpipe) < 0)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterExternal (%s): Could not create pipe for stderr: %s",
		 filter_name, strerror(errno));
    status = 1;
    goto out;
  }

  sigemptyset(&mask);
  sigaddset(&mask, SIGTERM);
  sigprocmask(SIG_BLOCK, &mask, &oldmask);

  memset(&action, 0, sizeof(action));
  sigemptyset(&action.sa_mask);
  action.sa_flags = SA_SIGINFO;
  action.sa_sigaction = external_sigterm;
  sigaction(SIGTERM, &action, &oldaction);
  // Do not save our own handler if two calls overlap
  if (oldaction.sa_sigaction != external_sigterm)
    external_oldaction = oldaction;
  forwarding = 1;

  if ((pid = fork()) == 0)
  {
    signal(SIGTERM,
	   external_oldaction.sa_handler == SIG_IGN ? SIG_IGN : SIG_DFL);
    sigprocmask(SIG_SETMASK, &oldmask, NULL);

    //
    // Child process goes here...
    //
    // Update stdin/stdout/stderr as needed...
    //

    if (outputfd == 0 && inputfd != 0)
    {
      int dup_out = dup(outputfd);
      if (dup_out < 0)
      {
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterExternal (%s): Failed to duplicate output file descriptor - %s",
		     filter_name, strerror(errno));
	goto fd_error;
      }
      if (dup_out > 1)
	fcntl_add_cloexec(dup_out);
      outputfd = dup_out;
    }

    if (inputfd != 0)
    {
      if (inputfd < 0)
      {
        inputfd = open("/dev/null", O_RDONLY);
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterExternal (%s): No input file descriptor supplied for CUPS filter - %s",
		     filter_name, strerror(errno));
      }

      if (inputfd > 0)
      {
	if (inputfd > 1 && inputfd != outputfd)
	  fcntl_add_cloexec(inputfd);
        if (dup2(inputfd, 0) < 0)
	{
	  if (log) log(ld, CF_LOGLEVEL_ERROR,
		       "cfFilterExternal (%s): Failed to connect input file descriptor with CUPS filter's stdin - %s",
		       filter_name, strerror(errno));
	  goto fd_error;
	}
	else
	  if (log) log(ld, CF_LOGLEVEL_DEBUG,
		       "cfFilterExternal (%s): Connected input file descriptor %d to CUPS filter's stdin.",
		       filter_name, inputfd);
	if (inputfd != outputfd)
	  close(inputfd);
      }
    }
    else
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterExternal (%s): Input file descriptor is stdin, no redirection needed.",
		   filter_name);

    if (tmp_name[0])
      if (log) log(ld, CF_LOGLEVEL_DEBUG,
		   "cfFilterExternal (%s): Input comes from temporary file %s, supplied as 6th command line argument.",
		   filter_name, tmp_name);
    
    if (outputfd != 1)
    {
      if (outputfd < 0)
        outputfd = open("/dev/null", O_WRONLY);

      if (outputfd >= 0 && outputfd != 1)
      {
	if (outputfd > 1)
	  fcntl_add_cloexec(outputfd);
	if (dup2(outputfd, 1) < 0)
	{
	  if (log) log(ld, CF_LOGLEVEL_ERROR,
		       "cfFilterExternal (%s): Failed to connect output file descriptor with CUPS filter's stdout - %s",
		       filter_name, strerror(errno));
	  goto fd_error;
	}
	if (outputfd > 1)
	  close(outputfd);
      }
    }

    if (strcasestr(params->filter, "gziptoany"))
    {
      // Send stderr to the Nirwana if we are running gziptoany, as
      // gziptoany emits a false "PAGE: 1 1"
      if ((fd = open("/dev/null", O_RDWR)) >= 0)
      {
	if (fd != 2)
	{
	  fcntl_add_cloexec(fd);
	  dup2(fd, 2);
	  close(fd);
	}
      }
    }
    else
    {
      // Send stderr into pipe for logging
      fcntl_add_cloexec(stderrpipe[1]);
      dup2(stderrpipe[1], 2);
      fcntl_add_nonblock(2);
    }
    if (stderrpipe[0] > 2)
      close(stderrpipe[0]);
    if (stderrpipe[1] > 2)
      close(stderrpipe[1]);

    if (params->exec_mode < 2) // Not needed in discovery mode of backend
    {
      // Back channel
      if (backfd != 3 && backfd >= 0)
      {
	dup2(backfd, 3);
	close(backfd);
	fcntl_add_nonblock(3);
      }
      else if (backfd < 0)
      {
	if ((backfd = open("/dev/null", O_RDWR)) >= 0)
	{
	  if (backfd != 3)
	  {
	    dup2(backfd, 3);
	    close(backfd);
	  }
	  fcntl_add_nonblock(3);
	}
      }

      // Side channel
      if (sidefd != 4 && sidefd >= 0)
      {
	dup2(sidefd, 4);
	close(sidefd);
	fcntl_add_nonblock(4);
      }
      else if (sidefd < 0)
      {
	if ((sidefd = open("/dev/null", O_RDWR)) >= 0)
	{
	  if (sidefd != 4)
	  {
	    dup2(sidefd, 4);
	    close(sidefd);
	  }
	  fcntl_add_nonblock(4);
	}
      }
    }

    //
    // Execute command...
    //

    execve(filter_path, argv, envp);

    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterExternal (%s): Execution of %s %s failed - %s",
		 filter_name, params->exec_mode > 0 ? "backend" : "filter",
		 filter_path, strerror(errno));

  fd_error:
    exit(errno);
  }
  else if (pid > 0)
  {
    external_pid = pid;

    if (log) log(ld, CF_LOGLEVEL_INFO,
		 "cfFilterExternal (%s): %s (PID %d) started.",
		 filter_name, filter_path, pid);
  }
  else
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterExternal (%s): Unable to fork process for %s %s",
		 filter_name, params->exec_mode > 0 ? "backend" : "filter",
		 filter_path);
    close(stderrpipe[0]);
    close(stderrpipe[1]);
    status = 1;
    goto out;
  }
  if (inputfd >= 0)
    close(inputfd);
  if (outputfd >= 0 && outputfd != inputfd)
    close(outputfd);
  fds_closed = 1;

  //
  // Log the filter's stderr
  //

  if ((stderrpid = fork()) == 0)
  {
    //
    // Child process goes here...
    //

    signal(SIGTERM,
	   external_oldaction.sa_handler == SIG_IGN ? SIG_IGN : SIG_DFL);
    sigprocmask(SIG_SETMASK, &oldmask, NULL);

    close(stderrpipe[1]);
    fp = cupsFileOpenFd(stderrpipe[0], "r");
    while (cupsFileGets(fp, buf, sizeof(buf)))
      if (log)
      {
	if (strncmp(buf, "DEBUG: ", 7) == 0)
	{
	  log_level = CF_LOGLEVEL_DEBUG;
	  msg = buf + 7;
	}
	else if (strncmp(buf, "DEBUG2: ", 8) == 0)
	{
	  log_level = CF_LOGLEVEL_DEBUG;
	  msg = buf + 8;
	}
	else if (strncmp(buf, "INFO: ", 6) == 0)
	{
	  log_level = CF_LOGLEVEL_INFO;
	  msg = buf + 6;
	}
	else if (strncmp(buf, "WARNING: ", 9) == 0)
	{
	  log_level = CF_LOGLEVEL_WARN;
	  msg = buf + 9;
	}
	else if (strncmp(buf, "ERROR: ", 7) == 0)
	{
	  log_level = CF_LOGLEVEL_ERROR;
	  msg = buf + 7;
	}
	else if (strncmp(buf, "PAGE: ", 6) == 0 ||
		 strncmp(buf, "ATTR: ", 6) == 0 ||
		 strncmp(buf, "STATE: ", 7) == 0 ||
		 strncmp(buf, "PPD: ", 5) == 0)
	{
	  log_level = CF_LOGLEVEL_CONTROL;
	  msg = buf;
	}
	else
	{
	  log_level = CF_LOGLEVEL_DEBUG;
	  msg = buf;
	}
	if (log_level == CF_LOGLEVEL_CONTROL)
	  log(ld, log_level, "%s", msg);
	else
	  log(ld, log_level, "cfFilterExternal (%s): %s",
	      filter_name, msg);
      }
    cupsFileClose(fp);
    // No need to close the fd stderrpipe[0], as cupsFileClose(fp) does this
    // already
    // Ignore errors of the logging process
    exit(0);
  }
  else if (stderrpid > 0)
  {
    external_log_pid = stderrpid;
    sigprocmask(SIG_SETMASK, &oldmask, NULL);

    if (log) log(ld, CF_LOGLEVEL_INFO,
		 "cfFilterExternal (%s): Logging (PID %d) started.",
		 filter_name, stderrpid);
  }
  else
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterExternal (%s): Unable to fork process for logging",
		 filter_name);
    close(stderrpipe[0]);
    close(stderrpipe[1]);
    kill(pid, SIGKILL);
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR);
    external_pid = 0;
    status = 1;
    goto out;
  }

  close(stderrpipe[0]);
  close(stderrpipe[1]);

  //
  // Wait for filter and logging processes to finish
  //

  status = 0;

  while (pid > 0 || stderrpid > 0)
  {
    int flags = (pid > 0 && stderrpid > 0) ? WNOHANG : 0;

    wpid = 0;
    if (pid > 0)
    {
      wpid = waitpid(pid, &wstatus, flags);
      if (wpid < 0 && errno != EINTR)
      {
	external_pid = 0;
	pid = -1;
	continue;
      }
    }
    if (wpid == 0 && stderrpid > 0)
    {
      wpid = waitpid(stderrpid, &wstatus, flags);
      if (wpid < 0 && errno != EINTR)
      {
	external_log_pid = 0;
	stderrpid = -1;
	continue;
      }
    }

    if (wpid < 0)
    {
      if (errno == EINTR && iscanceled && iscanceled(icd))
      {
	if (log) log(ld, CF_LOGLEVEL_DEBUG,
		     "cfFilterExternal (%s): Job canceled, killing %s ...",
		     filter_name, params->exec_mode > 0 ? "backend" : "filter");
	if (pid > 0)
	{
	  kill(pid, SIGTERM);
	  while ((wpid = waitpid(pid, &wstatus, 0)) < 0 && errno == EINTR);
	  external_pid = 0;
	  if (wpid == pid && params->exec_mode > 0 && WIFEXITED(wstatus))
	    status = WEXITSTATUS(wstatus);
	  pid = -1;
	}
	if (stderrpid > 0)
	{
	  kill(stderrpid, SIGTERM);
	  while (waitpid(stderrpid, NULL, 0) < 0 && errno == EINTR);
	  external_log_pid = 0;
	  stderrpid = -1;
	}
	if (status == 0)
	  status = 1;
	break;
      }
      else
	continue;
    }
    else if (wpid == 0)
    {
      usleep(10000);
      continue;
    }

    // How did the filter terminate
    if (wstatus)
    {
      if (WIFEXITED(wstatus))
      {
	// Via exit() anywhere or return() in the main() function
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterExternal (%s): %s (PID %d) stopped with status %d",
		     filter_name,
		     (wpid == pid ?
		      (params->exec_mode > 0 ? "Backend" : "Filter") :
		      "Logging"),
		     wpid, WEXITSTATUS(wstatus));

	// Return the exit status of a CUPS backend unchanged, so that the
	// caller can tell, for example, a job canceled at the printer
	// (CUPS_BACKEND_CANCEL) from a failure (CUPS_BACKEND_FAILED)
	if (wpid == pid && params->exec_mode > 0)
	  status = WEXITSTATUS(wstatus);
      }
      else
      {
	// Via signal
	if (log) log(ld, CF_LOGLEVEL_ERROR,
		     "cfFilterExternal (%s): %s (PID %d) crashed on signal %d",
		     filter_name,
		     (wpid == pid ?
		      (params->exec_mode > 0 ? "Backend" : "Filter") :
		      "Logging"),
		     wpid, WTERMSIG(wstatus));
      }
      if (status == 0)
	status = 1;
    }
    else
    {
      if (log) log(ld, CF_LOGLEVEL_INFO,
		   "cfFilterExternal (%s): %s (PID %d) exited with no errors.",
		   filter_name,
		   (wpid == pid ?
		    (params->exec_mode > 0 ? "Backend" : "Filter") : "Logging"),
		   wpid);
    }
    if (wpid == pid)
    {
      external_pid = 0;
      pid = -1;
    }
    else  if (wpid == stderrpid)
    {
      external_log_pid = 0;
      stderrpid = -1;
    }
  }

  //
  // Clean up
  //

 out:
  if (!fds_closed)
  {
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0 && outputfd != inputfd)
      close(outputfd);
  }
  if (forwarding)
  {
    sigaction(SIGTERM, &external_oldaction, NULL);
    sigprocmask(SIG_SETMASK, &oldmask, NULL);
  }
  if (params->exec_mode < 0)
    unlink(tmp_name);
  cupsFreeOptions(num_all_options, all_options);
  if (options_str)
    free(options_str);
  if (argv)
    free(argv[0]);
  free(argv);
  for (i = 0; envp[i]; i ++)
    free(envp[i]);
  free(envp);

  return (status);
}


//
// 'run_as_user_sigterm()' - Forward SIGTERM to the sub-process of
//                           cfFilterRunAsUser().
//

static volatile pid_t run_as_user_pid = 0;

static void
run_as_user_sigterm(int sig)		// I - Signal number
{
  if (run_as_user_pid > 0)
    kill(run_as_user_pid, sig);
}


//
// 'cfFilterRunAsUser()' - Filter function which runs another filter
//                         function as a given user and group, like
//                         cupsdStartProcess() of CUPS runs filters and
//                         backends.
//

int                                // O - Exit status
cfFilterRunAsUser(int inputfd,     // I - File descriptor input stream
		  int outputfd,    // I - File descriptor output stream
		  int inputseekable, // I - Is input stream seekable?
		  cf_filter_data_t *data, // I - Job and printer data
		  void *parameters) // I - Filter function and user/group
{
  cf_filter_run_as_user_t *params =
    (cf_filter_run_as_user_t *)parameters;
  cf_logfunc_t		log = data->logfunc;
  void			*ld = data->logdata;
  struct sigaction	action,		// SIGTERM forwarding action
			oldaction;	// Previous SIGTERM action
  sigset_t		mask,		// SIGTERM only
			oldmask;	// Previous signal mask
  pid_t			pid,		// Sub-process
			wpid;		// Result of waitpid()
  int			status,		// Exit status of sub-process
			ret;		// Return value


  if (params->root || getuid() != 0)
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "cfFilterRunAsUser: Running filter function as uid %d, gid %d.",
		 (int)getuid(), (int)getgid());
    return ((params->function)(inputfd, outputfd, inputseekable, data,
			       params->parameters));
  }

  if (params->user == 0)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterRunAsUser: Will not run filter function as uid 0 without \"root\" set.");
    if (inputfd >= 0)
      close(inputfd);
    if (outputfd >= 0 && outputfd != inputfd)
      close(outputfd);
    return (1);
  }

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "cfFilterRunAsUser: Running filter function as uid %d, gid %d.",
	       (int)params->user, (int)params->group);

  // So that the sub-process does not write out a copy of our unflushed
  // stdio buffers when it exits
  fflush(NULL);

  // Block SIGTERM until the sub-process PID is known, so that a
  // cancel arriving in between is forwarded and not lost.
  sigemptyset(&mask);
  sigaddset(&mask, SIGTERM);
  sigprocmask(SIG_BLOCK, &mask, &oldmask);

  memset(&action, 0, sizeof(action));
  sigemptyset(&action.sa_mask);
  action.sa_handler = run_as_user_sigterm;
  sigaction(SIGTERM, &action, &oldaction);

  if ((pid = fork()) == 0)
  {
    // Give the sub-process the caller's SIGTERM handler, so that the
    // filter function's is-canceled function still sees the cancel
    sigaction(SIGTERM, &oldaction, NULL);
    sigprocmask(SIG_SETMASK, &oldmask, NULL);

    if (setgid(params->group) ||
	setgroups(1, &params->group) ||
	setuid(params->user))
    {
      if (log) log(ld, CF_LOGLEVEL_ERROR,
		   "cfFilterRunAsUser: Unable to switch to uid %d, gid %d: %s",
		   (int)params->user, (int)params->group, strerror(errno));
      _exit(1);
    }

    ret = (params->function)(inputfd, outputfd, inputseekable, data,
			     params->parameters);
    exit(ret);
  }

  if (inputfd >= 0)
    close(inputfd);
  if (outputfd >= 0 && outputfd != inputfd)
    close(outputfd);

  if (pid < 0)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterRunAsUser: Unable to fork process: %s",
		 strerror(errno));
    sigaction(SIGTERM, &oldaction, NULL);
    sigprocmask(SIG_SETMASK, &oldmask, NULL);
    return (1);
  }

  run_as_user_pid = pid;
  sigprocmask(SIG_SETMASK, &oldmask, NULL);

  while ((wpid = waitpid(pid, &status, 0)) < 0 && errno == EINTR);

  run_as_user_pid = 0;
  sigaction(SIGTERM, &oldaction, NULL);

  if (wpid < 0)
  {
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterRunAsUser: Unable to wait for PID %d: %s",
		 (int)pid, strerror(errno));
    return (1);
  }

  if (WIFSIGNALED(status))
  {
    // Not 256 * signal like cfFilterPClose(), as our caller usually
    // passes the return value to exit(), which keeps only the low 8 bits
    if (log) log(ld, CF_LOGLEVEL_ERROR,
		 "cfFilterRunAsUser: PID %d crashed on signal %d",
		 (int)pid, WTERMSIG(status));
    return (1);
  }
  return (WEXITSTATUS(status));
}


//
// 'cfFilterOpenBackAndSidePipes()' - Open the pipes for the back
//                                    channel and the side channel, so
//                                    that the filter functions can
//                                    communicate with a backend. Only
//                                    needed if a CUPS backend (either
//                                    implemented as filter function
//                                    or called via
//                                    cfFilterExternal()) is called
//                                    with the same filter_data record
//                                    as the filters. Usually to be
//                                    called when populating the
//                                    filter_data record.
//

int                                                  // O - 0 on success, -1 on error
cfFilterOpenBackAndSidePipes(cf_filter_data_t *data) // O - FDs in filter_data record
{
  cf_logfunc_t log = data->logfunc;
  void         *ld = data->logdata;


  //
  // Initialize FDs...
  //

  data->back_pipe[0] = -1;
  data->back_pipe[1] = -1;
  data->side_pipe[0] = -1;
  data->side_pipe[1] = -1;

  //
  // Create the back channel pipe...
  //

  if (pipe(data->back_pipe))
    goto out;

  //
  // Set the "close on exec" flag on each end of the pipe...
  //

  if (fcntl_add_cloexec(data->back_pipe[0]))
    goto out;

  if (fcntl_add_cloexec(data->back_pipe[1]))
    goto out;

  //
  // Create a socket pair as bi-directional pipe for the side channel...
  //

  if (socketpair(AF_LOCAL, SOCK_STREAM, 0, data->side_pipe))
    goto out;

  //
  // Make the side channel FDs non-blocking...
  //

  if (fcntl_add_nonblock(data->side_pipe[0]))
    goto out;
  if (fcntl_add_nonblock(data->side_pipe[1]))
    goto out;

  if (fcntl_add_cloexec(data->side_pipe[0]))
    goto out;
  if (fcntl_add_cloexec(data->side_pipe[1]))
    goto out;

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "Pipes for back and side channels opened");

  //
  // Return 0 indicating success...
  //

  return (0);

 out:

  //
  // Clean up after failure...
  //

  if (log) log(ld, CF_LOGLEVEL_ERROR,
	       "Unable to open pipes for back and side channels");

  cfFilterCloseBackAndSidePipes(data);

  return (-1);
}


//
// 'cfFilterCloseBackAndSidePipes()' - Close the pipes for the back
//                                     channel and the side channel.
//                                     Usually to be called when done
//                                     with the filter chain .
//

void
cfFilterCloseBackAndSidePipes(cf_filter_data_t *data) // I - FDs in filter_data record
{
  cf_logfunc_t log = data->logfunc;
  void         *ld = data->logdata;


  //
  // close all valid FDs...
  //

  if (data->back_pipe[0] >= 0)
    close(data->back_pipe[0]);
  if (data->back_pipe[1] >= 0)
    close(data->back_pipe[1]);
  if (data->side_pipe[0] >= 0)
    close(data->side_pipe[0]);
  if (data->side_pipe[1] >= 0)
    close(data->side_pipe[1]);

  //
  // ... and invalidate them
  //

  data->back_pipe[0] = -1;
  data->back_pipe[1] = -1;
  data->side_pipe[0] = -1;
  data->side_pipe[1] = -1;

  if (log) log(ld, CF_LOGLEVEL_DEBUG,
	       "Closed the pipes for back and side channels");
}
