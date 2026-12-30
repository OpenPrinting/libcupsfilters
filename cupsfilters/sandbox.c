//
// Sandbox for the filter functions of libcupsfilters.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

//
// Include necessary headers...
//

#include "config.h"
#include "sandbox-private.h"
#include "libcups2-private.h"

#ifdef HAVE_LINUX_LANDLOCK_H
#  include <dirent.h>
#  include <errno.h>
#  include <fcntl.h>
#  include <limits.h>
#  include <stdint.h>
#  include <stdio.h>
#  include <stdlib.h>
#  include <string.h>
#  include <strings.h>
#  include <unistd.h>
#  include <linux/landlock.h>
#  include <sys/prctl.h>
#  include <sys/stat.h>
#  include <sys/syscall.h>


//
// Constants which older kernel headers do not have...
//

#  ifndef LANDLOCK_ACCESS_FS_REFER
#    define LANDLOCK_ACCESS_FS_REFER		(1ULL << 13)
#  endif // !LANDLOCK_ACCESS_FS_REFER
#  ifndef LANDLOCK_ACCESS_FS_TRUNCATE
#    define LANDLOCK_ACCESS_FS_TRUNCATE		(1ULL << 14)
#  endif // !LANDLOCK_ACCESS_FS_TRUNCATE
#  ifndef LANDLOCK_ACCESS_NET_BIND_TCP
#    define LANDLOCK_ACCESS_NET_BIND_TCP	(1ULL << 0)
#    define LANDLOCK_ACCESS_NET_CONNECT_TCP	(1ULL << 1)
#  endif // !LANDLOCK_ACCESS_NET_BIND_TCP
#  ifndef LANDLOCK_ACCESS_NET_BIND_UDP
#    define LANDLOCK_ACCESS_NET_BIND_UDP	(1ULL << 2)
#    define LANDLOCK_ACCESS_NET_CONNECT_SEND_UDP (1ULL << 3)
#  endif // !LANDLOCK_ACCESS_NET_BIND_UDP
#  ifndef LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET
#    define LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET (1ULL << 0)
#    define LANDLOCK_SCOPE_SIGNAL		(1ULL << 1)
#  endif // !LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET


//
// Access rights...
//

// Read files and run programs
#  define SANDBOX_READ		(LANDLOCK_ACCESS_FS_EXECUTE | \
				 LANDLOCK_ACCESS_FS_READ_FILE | \
				 LANDLOCK_ACCESS_FS_READ_DIR)

// Use temporary files, but do not run programs from there
#  define SANDBOX_TEMP		(LANDLOCK_ACCESS_FS_READ_FILE | \
				 LANDLOCK_ACCESS_FS_READ_DIR | \
				 LANDLOCK_ACCESS_FS_WRITE_FILE | \
				 LANDLOCK_ACCESS_FS_TRUNCATE | \
				 LANDLOCK_ACCESS_FS_REMOVE_DIR | \
				 LANDLOCK_ACCESS_FS_REMOVE_FILE | \
				 LANDLOCK_ACCESS_FS_MAKE_DIR | \
				 LANDLOCK_ACCESS_FS_MAKE_REG | \
				 LANDLOCK_ACCESS_FS_MAKE_SOCK | \
				 LANDLOCK_ACCESS_FS_MAKE_FIFO | \
				 LANDLOCK_ACCESS_FS_MAKE_SYM | \
				 LANDLOCK_ACCESS_FS_REFER)

// Everything that gets restricted
#  define SANDBOX_ALL		(SANDBOX_READ | SANDBOX_TEMP | \
				 LANDLOCK_ACCESS_FS_MAKE_CHAR | \
				 LANDLOCK_ACCESS_FS_MAKE_BLOCK)

// The part of it that applies to files
#  define SANDBOX_FILE		(LANDLOCK_ACCESS_FS_EXECUTE | \
				 LANDLOCK_ACCESS_FS_READ_FILE | \
				 LANDLOCK_ACCESS_FS_WRITE_FILE | \
				 LANDLOCK_ACCESS_FS_TRUNCATE)


//
// Types...
//

typedef struct sandbox_attr_s		// struct landlock_ruleset_attr, which
					// is smaller in older kernel headers
{
  uint64_t	handled_access_fs,	// Restricted file system accesses
		handled_access_net,	// Restricted network accesses
		scoped;			// Restricted IPC
} sandbox_attr_t;

typedef struct sandbox_path_s		// Path with its own access rights
{
  char		*path;			// Absolute path without symlinks
  uint64_t	access;			// Allowed accesses, 0 for none
} sandbox_path_t;

typedef struct sandbox_s		// Sandbox being set up
{
  int		fd;			// Landlock rule set
  uint64_t	handled;		// Supported file system access rights
  int		num_paths;		// Number of paths
  sandbox_path_t paths[32];		// Paths with their own access rights
} sandbox_t;


//
// 'sandbox_contains()' - Check whether a path is a directory, or below it.
//

static int				// O - 1 if it is, 0 if not
sandbox_contains(const char *dir,	// I - Path of the directory
		 const char *path)	// I - Path to check
{
  size_t	len = strlen(dir);	// Length of the directory's path


  return (!strncmp(dir, path, len) && (!path[len] || path[len] == '/'));
}


//
// 'sandbox_add_path()' - Remember a directory which has its own access rights.
//

static void
sandbox_add_path(sandbox_t  *sb,	// I - Sandbox
		 const char *path,	// I - Path of the directory
		 uint64_t   access)	// I - Allowed accesses, 0 for none
{
  char		*real;			// Path without symbolic links


  // A directory which does not exist does not need a rule
  if (sb->num_paths < (int)(sizeof(sb->paths) / sizeof(sb->paths[0])) &&
      (real = realpath(path, NULL)) != NULL)
  {
    sb->paths[sb->num_paths].path   = real;
    sb->paths[sb->num_paths].access = access;
    sb->num_paths ++;
  }
}


//
// 'sandbox_allow_path()' - Allow access to a file, or to a directory and
//                          everything below it.
//

static void
sandbox_allow_path(sandbox_t  *sb,	// I - Sandbox
		   const char *path,	// I - Path
		   uint64_t   access)	// I - Allowed accesses
{
  struct landlock_path_beneath_attr rule = { 0 };
					// Rule for the path


  // What cannot be opened is not accessible for the filter function anyway
  if ((rule.parent_fd = open(path, O_PATH | O_CLOEXEC)) < 0)
    return;

  rule.allowed_access = access & sb->handled;

  if (syscall(__NR_landlock_add_rule, sb->fd, LANDLOCK_RULE_PATH_BENEATH,
	      &rule, 0) && errno == EINVAL)
  {
    // Not a directory, so the rights for directories are not valid
    rule.allowed_access &= SANDBOX_FILE;
    syscall(__NR_landlock_add_rule, sb->fd, LANDLOCK_RULE_PATH_BENEATH,
	    &rule, 0);
  }

  close(rule.parent_fd);
}


//
// 'sandbox_allow_tree()' - Allow to read everything in a directory, except the
//                          paths which have their own access rights.
//

static int				// O - 1 on success, 0 on error
sandbox_allow_tree(sandbox_t  *sb,	// I - Sandbox
		   const char *dir)	// I - Path of the directory
{
  int		i,			// Looping var
		ret = 1;		// Return value
  DIR		*dp;			// Directory
  struct dirent	*entry;			// Directory entry
  struct stat	info;			// File information
  char		path[PATH_MAX];		// Path of the entry


  if ((dp = opendir(dir)) == NULL)
    return (0);

  while (ret && (entry = readdir(dp)) != NULL)
  {
    if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..") ||
	snprintf(path, sizeof(path), "%s/%s", dir[1] ? dir : "",
		 entry->d_name) >= (int)sizeof(path))
      continue;

    // The target of a symbolic link gets its own rule, if at all
    if (entry->d_type == DT_LNK ||
	(entry->d_type == DT_UNKNOWN &&
	 (lstat(path, &info) || S_ISLNK(info.st_mode))))
      continue;

    // Is this one of the paths, or does it contain one?
    for (i = 0; i < sb->num_paths; i ++)
      if (!strcmp(path, sb->paths[i].path))
	break;

    if (i < sb->num_paths)
      continue;

    for (i = 0; i < sb->num_paths; i ++)
      if (sandbox_contains(path, sb->paths[i].path))
	break;

    if (i < sb->num_paths)
      ret = sandbox_allow_tree(sb, path);
    else
      sandbox_allow_path(sb, path, SANDBOX_READ);
  }

  closedir(dp);

  return (ret);
}


//
// 'sandbox_allow_dirs()' - Allow to read directories which the caller of the
//                          filter function has set.
//
// These can be in a home directory, or in a directory for temporary files, if
// the software is not installed in the system.
//

static void
sandbox_allow_dirs(sandbox_t  *sb,	// I - Sandbox
		   const char *dirs,	// I - Paths, separated by ":", or NULL
		   const char *subdir)	// I - Directory in them, "" for none
{
  int		i,			// Looping var
		inside;			// In a path with own access rights?
  size_t	len;			// Length of path
  char		path[PATH_MAX],		// Path
		*real;			// Path without symbolic links


  for (; dirs && *dirs; dirs += len + (dirs[len] == ':'))
  {
    len = strcspn(dirs, ":");
    if (snprintf(path, sizeof(path), "%.*s%s", (int)len, dirs, subdir) >=
	    (int)sizeof(path) ||
	(real = realpath(path, NULL)) == NULL)
      continue;

    // Everything else can be read anyway, and a directory which contains one
    // of the paths must not give access to it
    for (i = 0, inside = 0; i < sb->num_paths; i ++)
      if (sandbox_contains(real, sb->paths[i].path))
	break;
      else if (sandbox_contains(sb->paths[i].path, real))
	inside = 1;

    if (i == sb->num_paths && inside)
      sandbox_allow_path(sb, real, SANDBOX_READ);

    free(real);
  }
}


//
// 'sandbox_function()' - Check whether a filter function converts print data
//                        without needing anything else than its input and
//                        output, and temporary files.
//
// These are the filter functions of this library which do the conversions, and
// the ones which the filter data lists as such, for example the ones of libppd.
// All others can do anything, for example talk to a printer.
//

static int				// O - 1 if it does, 0 if not
sandbox_function(
    cf_filter_function_t function,	// I - Filter function
    cf_filter_data_t     *data)		// I - Job and printer data
{
  int		i;			// Looping var
  cf_filter_data_ext_t *ext;		// Extension of the data
  const cf_filter_function_t *others;	// Functions which it lists
  static const cf_filter_function_t functions[] =
  {					// Conversion filter functions
    cfFilterBannerToPDF,
    cfFilterGhostscript,
    cfFilterImageToPDF,
    cfFilterImageToRaster,
    cfFilterMuPDFToPWG,
    cfFilterPCLmToRaster,
    cfFilterPDFToPDF,
    cfFilterPDFToRaster,
    cfFilterPWGToPDF,
    cfFilterPWGToRaster,
    cfFilterRasterToPWG,
    cfFilterTextToPDF,
    cfFilterTextToText,
    cfFilterUniversal
  };


  for (i = 0; i < (int)(sizeof(functions) / sizeof(functions[0])); i ++)
    if (function == functions[i])
      return (1);

  for (i = 0; i < cupsArrayGetCount(data->extension); i ++)
  {
    ext = (cf_filter_data_ext_t *)cupsArrayGetElement(data->extension, i);
    if (!strncmp(ext->name, CF_FILTER_SANDBOX_DATA_EXT,
		 strlen(CF_FILTER_SANDBOX_DATA_EXT)))
      for (others = (const cf_filter_function_t *)ext->ext; *others; others ++)
	if (function == *others)
	  return (1);
  }

  return (0);
}
#endif // HAVE_LINUX_LANDLOCK_H


//
// '_cfSandboxRestrict()' - Give up access which a filter function does not
//                          need.
//
// The filter functions process data which can come from anybody who is allowed
// to print, partly with external programs like Ghostscript.  In a Printer
// Application they run as the same user as the Printer Application itself,
// often this is root.  This function limits what a bug in one of them can be
// used for.  Afterwards the calling process and all of its children can
//
// - not access the spool directories, except the input and output files,
// - not access the home directories, except fonts and color profiles, and not
//   read passwords and private keys of the system if they run as root,
// - only change files in the directories for temporary files, and not run
//   programs from there,
// - only access the devices without hardware, like /dev/null,
// - not use TCP (Landlock ABI version 4) and UDP (version 10), and
// - not trace, or send signals to (version 6), processes which are not in the
//   sandbox.
//
// Files which are already open are not affected.  What the system does not
// support is left out, as printing has to work in any case.
//
// There is no way back, so this must only be called in a process which was
// forked to run this one filter function.  Nothing is restricted if the filter
// function is not one of the conversions of this library or of the ones listed
// in the filter data, or if the environment variable CUPS_FILTERS_SANDBOX is
// set to "off".
//

int					// O - 1 if restricted, 0 if not
_cfSandboxRestrict(
    cf_filter_function_t function,	// I - Filter function to be called
    void                 *parameters,	// I - Its parameters
    int                  inputfd,	// I - Its input
    int                  outputfd,	// I - Its output
    cf_filter_data_t     *data)		// I - Job and printer data
{
#ifdef HAVE_LINUX_LANDLOCK_H
  cf_logfunc_t	log = data->logfunc;	// Log function
  void		*ld = data->logdata;	// Log function data
  int		i,			// Looping var
		abi,			// Landlock ABI version
		ret = 0;		// Return value
  const char	*env,			// Environment variable
		*tmpdir;		// Directory for temporary files
  char		path[64];		// Path of a file descriptor
  sandbox_t	sb;			// Sandbox
  sandbox_attr_t attr;			// What to restrict
  static const char * const devices[] =	// Devices without hardware
  {
    "/dev/null", "/dev/zero", "/dev/full", "/dev/random", "/dev/urandom"
  };
  static const char * const secrets[] =	// Passwords and private keys
  {
    "/etc/shadow", "/etc/shadow-", "/etc/gshadow", "/etc/gshadow-",
    "/etc/ssh", "/etc/ssl/private", "/etc/pki/tls/private", "/etc/cups/ssl"
  };
  static const char * const dirs[] =	// Directories in the environment
  {
    "PATH", "LD_LIBRARY_PATH", "CUPS_DATADIR", "CUPS_LOCALEDIR",
    "CUPS_SERVERBIN", "TESSDATA_PREFIX"
  };
  static const char * const home_dirs[] =
  {					// Fonts and color profiles of the user
    "/.fonts", "/.fontconfig", "/.config/fontconfig", "/.local/share/fonts",
    "/.local/share/icc", "/.color/icc"
  };


  //
  // Is there anything to do?
  //

  if (function == cfFilterRunAsUser && parameters)
  {
    // What counts is the filter function which gets called by this one
    cf_filter_run_as_user_t *params = (cf_filter_run_as_user_t *)parameters;

    function   = params->function;
    parameters = params->parameters;
  }

  if (!sandbox_function(function, data))
    return (0);

  if ((env = getenv("CUPS_FILTERS_SANDBOX")) != NULL &&
      (!strcasecmp(env, "off") || !strcasecmp(env, "no") ||
       !strcasecmp(env, "false")))
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "Sandbox: Turned off by CUPS_FILTERS_SANDBOX.");
    return (0);
  }

  if ((abi = (int)syscall(__NR_landlock_create_ruleset, NULL, 0,
			  LANDLOCK_CREATE_RULESET_VERSION)) < 1)
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG, "Sandbox: Landlock is not available.");
    return (0);
  }

  // The root directory cannot be listed in the sandbox, so then this was
  // already set up, for the filter which calls us or for cfFilterUniversal()
  if ((i = open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0)
    close(i);
  else if (errno == EACCES)
    return (1);

  //
  // Restrict everything that this version of Landlock supports.  Older kernels
  // accept the full size of the structure if the unknown fields are zero...
  //

  memset(&attr, 0, sizeof(attr));

  attr.handled_access_fs = SANDBOX_ALL;
  if (abi < 2)
    attr.handled_access_fs &= ~LANDLOCK_ACCESS_FS_REFER;
  if (abi < 3)
    attr.handled_access_fs &= ~LANDLOCK_ACCESS_FS_TRUNCATE;

  if (abi >= 4)
    attr.handled_access_net = LANDLOCK_ACCESS_NET_BIND_TCP |
			      LANDLOCK_ACCESS_NET_CONNECT_TCP;
  if (abi >= 10)
    attr.handled_access_net |= LANDLOCK_ACCESS_NET_BIND_UDP |
			       LANDLOCK_ACCESS_NET_CONNECT_SEND_UDP;

  if (abi >= 6)
    attr.scoped = LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET | LANDLOCK_SCOPE_SIGNAL;

  memset(&sb, 0, sizeof(sb));
  sb.handled = attr.handled_access_fs;

  if ((sb.fd = (int)syscall(__NR_landlock_create_ruleset, &attr, sizeof(attr),
			    0)) < 0)
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "Sandbox: Unable to create the rule set: %s", strerror(errno));
    return (0);
  }

  //
  // Directories with their own access rights...
  //

  if ((tmpdir = getenv("TMPDIR")) == NULL || !tmpdir[0])
    tmpdir = "/tmp";

  if ((env = getenv("CUPS_REQUESTROOT")) != NULL && env[0])
    sandbox_add_path(&sb, env, 0);

  sandbox_add_path(&sb, "/var/spool", 0);
  sandbox_add_path(&sb, "/home", 0);
  sandbox_add_path(&sb, "/root", 0);
  sandbox_add_path(&sb, "/dev", 0);
  sandbox_add_path(&sb, "/dev/shm", SANDBOX_TEMP);
  sandbox_add_path(&sb, "/tmp", SANDBOX_TEMP);
  sandbox_add_path(&sb, "/var/tmp", SANDBOX_TEMP);
  sandbox_add_path(&sb, tmpdir, SANDBOX_TEMP);

  if (geteuid() == 0)
    for (i = 0; i < (int)(sizeof(secrets) / sizeof(secrets[0])); i ++)
      sandbox_add_path(&sb, secrets[i], 0);

  //
  // Everything else can be read, as there is no standard for where programs,
  // libraries, fonts, ... are.  As Landlock can only allow accesses, this
  // means to allow all directories next to the ones from above...
  //

  if (!sandbox_allow_tree(&sb, "/"))
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "Sandbox: Unable to read the directories: %s",
		 strerror(errno));
    goto done;
  }

  for (i = 0; i < sb.num_paths; i ++)
    if (sb.paths[i].access)
      sandbox_allow_path(&sb, sb.paths[i].path, sb.paths[i].access);

  for (i = 0; i < (int)(sizeof(devices) / sizeof(devices[0])); i ++)
    sandbox_allow_path(&sb, devices[i], LANDLOCK_ACCESS_FS_READ_FILE |
					LANDLOCK_ACCESS_FS_WRITE_FILE);

  //
  // Directories set when building, in the environment, and in the parameters...
  //

  sandbox_allow_dirs(&sb, CUPS_DATADIR, "");
  sandbox_allow_dirs(&sb, BANNERTOPDF_DATADIR, "");

  for (i = 0; i < (int)(sizeof(dirs) / sizeof(dirs[0])); i ++)
    sandbox_allow_dirs(&sb, getenv(dirs[i]), "");

  for (i = 0; i < (int)(sizeof(home_dirs) / sizeof(home_dirs[0])); i ++)
    sandbox_allow_dirs(&sb, getenv("HOME"), home_dirs[i]);

  if (parameters)
  {
    if (function == cfFilterBannerToPDF)
      sandbox_allow_dirs(&sb, (const char *)parameters, "");
    else if (function == cfFilterTextToPDF)
      sandbox_allow_dirs(&sb,
	((cf_filter_texttopdf_parameter_t *)parameters)->data_dir, "");
    else if (function == cfFilterUniversal)
    {
      cf_filter_universal_parameter_t *params =
	(cf_filter_universal_parameter_t *)parameters;

      sandbox_allow_dirs(&sb, params->texttopdf_params.data_dir, "");
      sandbox_allow_dirs(&sb, params->bannertopdf_template_dir, "");
    }
  }

  //
  // If the input and output are files, programs can open them again with names
  // like /dev/stdin...
  //

  snprintf(path, sizeof(path), "/proc/self/fd/%d", inputfd);
  sandbox_allow_path(&sb, path, LANDLOCK_ACCESS_FS_READ_FILE);
  snprintf(path, sizeof(path), "/proc/self/fd/%d", outputfd);
  sandbox_allow_path(&sb, path, LANDLOCK_ACCESS_FS_WRITE_FILE |
				LANDLOCK_ACCESS_FS_TRUNCATE);

  //
  // Apply the restrictions...
  //

  if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) ||
      syscall(__NR_landlock_restrict_self, sb.fd, 0))
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "Sandbox: Unable to restrict the filter function: %s",
		 strerror(errno));
  }
  else
  {
    if (log) log(ld, CF_LOGLEVEL_DEBUG,
		 "Sandbox: Restricted with Landlock (ABI version %d).", abi);
    ret = 1;
  }

 done:

  for (i = 0; i < sb.num_paths; i ++)
    free(sb.paths[i].path);

  close(sb.fd);

  return (ret);

#else
  (void)function;
  (void)parameters;
  (void)inputfd;
  (void)outputfd;
  (void)data;

  return (0);
#endif // HAVE_LINUX_LANDLOCK_H
}
