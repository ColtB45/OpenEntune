/* cp-app: AirPlay wired LPCM audio format bits.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef CP_APP_AUDIO_FORMAT_H
#define CP_APP_AUDIO_FORMAT_H

#ifdef __cplusplus
extern "C" {
#endif

enum { CP_CODEC_NONE = 0, CP_CODEC_LPCM = 1 };

/* Decode the AirPlay audioFormat bit mask into codec/rate/channels.
 * Wired CarPlay uses LPCM only.  0 = accepted, -1 = unsupported. */
int audio_format_lpcm(unsigned long long format, int *codec, int *rate,
                      int *channels);

#ifdef __cplusplus
}
#endif

#endif
