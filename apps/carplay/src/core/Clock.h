/* cp-app: condition variables that wait on CLOCK_MONOTONIC.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef CP_APP_CORE_CLOCK_H
#define CP_APP_CORE_CLOCK_H

#include <pthread.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

void cond_init_mono(pthread_cond_t *c);
void deadline_mono(struct timespec *t, unsigned ms);

#ifdef __cplusplus
}
#endif

#endif
