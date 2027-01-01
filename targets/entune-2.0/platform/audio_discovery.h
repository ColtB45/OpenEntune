#pragma once

#include <stddef.h>

struct OeAudioDevice {
  int card;
  int dev;
  char source[48];
};

/* Runtime ALSA endpoint discovery.  The stock MME SQL output device is
 * preferred when present and valid; otherwise /dev/snd is enumerated by
 * capability/card order.  Returns 0 on a discovered endpoint, -1 on failure. */
int oe_audio_discover_playback(OeAudioDevice *out, char *why, size_t whysz);
int oe_audio_discover_capture(OeAudioDevice *out, char *why, size_t whysz);
