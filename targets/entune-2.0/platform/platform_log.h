#pragma once

#include <cstdarg>

// Shared tagged logging for the Entune 2.0 platform daemon.  All platform
// objects (ACUA, audio, microphone) use this; the video decoder keeps its
// own [video] tag.
void logf(const char *fmt, ...);
void logi(const char *fmt, ...);
void vlogf(const char *fmt, ...);
