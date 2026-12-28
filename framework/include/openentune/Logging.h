/* OpenEntune common logging setup (C and C++).
 *
 * By default logs go to the program's normal stdout/stderr streams.  If
 * OPENENTUNE_LOG_FILE is set to a path, stdout/stderr (as requested by the
 * caller) are redirected in append mode to that file.
 *
 * Default log threshold is warning/error.  OPENENTUNE_LOG_LEVEL=info enables
 * informational logs; OPENENTUNE_LOG_LEVEL=verbose (or OPENENTUNE_VERBOSE=1)
 * enables verbose diagnostics.
 */
#pragma once

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum {
  OPENENTUNE_LOG_WARN = 1,
  OPENENTUNE_LOG_INFO = 2,
  OPENENTUNE_LOG_VERBOSE = 3,
};

static inline int openentune_truthy(const char *v) {
  return v != NULL && *v != '\0' && strcmp(v, "0") != 0 &&
         strcmp(v, "false") != 0 && strcmp(v, "no") != 0 &&
         strcmp(v, "off") != 0;
}

static inline int openentune_log_level(void) {
  static int initialized = 0;
  static int level = OPENENTUNE_LOG_WARN;
  if (!initialized) {
    const char *l = getenv("OPENENTUNE_LOG_LEVEL");
    if (l != NULL && *l != '\0') {
      if (strcmp(l, "verbose") == 0 || strcmp(l, "debug") == 0 ||
          strcmp(l, "trace") == 0) {
        level = OPENENTUNE_LOG_VERBOSE;
      } else if (strcmp(l, "info") == 0) {
        level = OPENENTUNE_LOG_INFO;
      } else {
        level = OPENENTUNE_LOG_WARN;
      }
    } else if (openentune_truthy(getenv("OPENENTUNE_VERBOSE"))) {
      level = OPENENTUNE_LOG_VERBOSE;
    }
    initialized = 1;
  }
  return level;
}

static inline int openentune_log_enabled(int level) {
  return level <= openentune_log_level();
}

static inline int openentune_verbose(void) {
  return openentune_log_level() >= OPENENTUNE_LOG_VERBOSE;
}

static inline void openentune_log_init(int redirect_stdout) {
  const char *path = getenv("OPENENTUNE_LOG_FILE");
  if (path == NULL || *path == '\0' || strcmp(path, "-") == 0) return;
  int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (fd < 0) return;
  (void)dup2(fd, STDERR_FILENO);
  if (redirect_stdout) (void)dup2(fd, STDOUT_FILENO);
  if (fd > STDERR_FILENO) close(fd);
}
