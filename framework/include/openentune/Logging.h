/* OpenEntune common logging setup (C and C++).
 *
 * By default logs go to the program's normal stdout/stderr streams.  If
 * OPENENTUNE_LOG_FILE is set to a path, stdout/stderr (as requested by the
 * caller) are redirected in append mode to that file.  OPENENTUNE_VERBOSE=1
 * enables verbose diagnostics; verbose logging is off by default.
 */
#pragma once

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static inline int openentune_verbose(void) {
  static int initialized = 0;
  static int enabled = 0;
  if (!initialized) {
    const char *v = getenv("OPENENTUNE_VERBOSE");
    if (v != NULL && *v != '\0' && strcmp(v, "0") != 0 &&
        strcmp(v, "false") != 0 && strcmp(v, "no") != 0 &&
        strcmp(v, "off") != 0) {
      enabled = 1;
    }
    initialized = 1;
  }
  return enabled;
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
