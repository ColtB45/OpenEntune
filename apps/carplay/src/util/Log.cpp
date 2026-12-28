/* cp-app: small logging helper shared by the CarPlay projection client.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "util/Log.hpp"

#include <cstdarg>
#include <cstdio>
#include <ctime>

namespace openentune {
namespace carplay {

namespace {
const char *g_tag = "cp";
}

void logInit(const char *tag) {
  if (tag != nullptr && *tag != '\0') g_tag = tag;
  std::setvbuf(stdout, nullptr, _IOFBF, 8192);
}

void cpLog(const char *fmt, ...) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  std::fprintf(stdout, "%5ld.%03ld [%s] ", (long)(ts.tv_sec % 100000),
               (long)(ts.tv_nsec / 1000000), g_tag);
  va_list ap;
  va_start(ap, fmt);
  std::vfprintf(stdout, fmt, ap);
  va_end(ap);
  std::fputc('\n', stdout);
}

}  // namespace carplay
}  // namespace openentune
