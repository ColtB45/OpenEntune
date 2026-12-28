/* cp-app: opt-in per-stage CPU profiling (CP_PROFILE=1).
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace openentune {
namespace carplay {

inline bool cpProfileEnabled() {
  const char *v = getenv("CP_PROFILE");
  if (v == nullptr || *v == '\0') return false;
  return strcmp(v, "0") != 0 && strcmp(v, "false") != 0 &&
         strcmp(v, "no") != 0 && strcmp(v, "off") != 0;
}

inline uint64_t cpThreadCpuNs() {
  struct timespec ts;
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return 0;
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

inline double cpNsToMs(uint64_t ns) { return (double)ns / 1e6; }

inline void cpProfileFlush() { fflush(stdout); }

}  // namespace carplay
}  // namespace openentune
