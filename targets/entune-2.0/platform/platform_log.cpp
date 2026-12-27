#include "platform_log.h"

#include <pthread.h>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

void logf(const char *fmt, ...) {
  static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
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
  va_list ap;

  va_start(ap, fmt);
  vsnprintf(buffer, sizeof(buffer), fmt, ap);
  va_end(ap);

  char line[1100];
  int n = snprintf(line, sizeof(line), "[openentune] %s\n", buffer);
  pthread_mutex_lock(&mutex);
  if (n > 0) {
    (void)!::write(STDERR_FILENO, line, (size_t)n);
  }
  pthread_mutex_unlock(&mutex);
}
