/* Minimal stand-in for Android's <log/log.h> so AOSP libavc builds on QNX. */
#ifndef LIBAVC_QNX_COMPAT_LOG_H
#define LIBAVC_QNX_COMPAT_LOG_H

#include <stdio.h>

#define ALOGV(...) ((void)0)
#define ALOGD(...) ((void)0)
#define ALOGI(...) ((void)0)
#define ALOGW(...) ((void)0)
#define ALOGE(...) ((void)0)

#endif
