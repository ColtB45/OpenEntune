#include "platform_log.h"

#include "openentune/Logging.h"

#include <pthread.h>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

static pthread_mutex_t g_logMutex = PTHREAD_MUTEX_INITIALIZER;

static void logWrite(const char *fmt, va_list ap) {
  /* Never let a congested serial console block key/touch threads. */
  static bool nonblockInit = []() {
    int flags = fcntl(STDERR_FILENO, F_GETFL, 0);
    if (flags >= 0) {
      fcntl(STDERR_FILENO, F_SETFL, flags | O_NONBLOCK);
    }
    return true;
  }();
  (void)nonblockInit;
  char buffer[1024];
  vsnprintf(buffer, sizeof(buffer), fmt, ap);

  char line[1100];
  int n = snprintf(line, sizeof(line), "[openentune] %s\n", buffer);
  pthread_mutex_lock(&g_logMutex);
  if (n > 0) {
    (void)!::write(STDERR_FILENO, line, (size_t)n);
  }
  pthread_mutex_unlock(&g_logMutex);
}

void logf(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  logWrite(fmt, ap);
  va_end(ap);
}

void logi(const char *fmt, ...) {
  if (!openentune_log_enabled(OPENENTUNE_LOG_INFO)) return;
  va_list ap;
  va_start(ap, fmt);
  logWrite(fmt, ap);
  va_end(ap);
}

void vlogf(const char *fmt, ...) {
  if (!openentune_verbose()) return;
  va_list ap;
  va_start(ap, fmt);
  logWrite(fmt, ap);
  va_end(ap);
}
