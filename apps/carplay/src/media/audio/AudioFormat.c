/* cp-app: AirPlay wired LPCM audio format bits.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "media/audio/AudioFormat.h"

int audio_format_lpcm(unsigned long long format, int *codec, int *rate,
                      int *channels) {
    static const int rates[5] = {8000, 16000, 24000, 32000, 44100};
    int bit;
    *codec = CP_CODEC_NONE;
    *rate = *channels = 0;
    for (bit = 0; bit < 64; ++bit)
        if ((format >> bit) & 1ULL) break;
    if (bit >= 2 && bit <= 11) {
        *codec = CP_CODEC_LPCM;
        *channels = bit % 2 ? 2 : 1;
        *rate = rates[(bit - 2) / 2];
        return 0;
    }
    if (bit == 14 || bit == 15) {
        *codec = CP_CODEC_LPCM;
        *channels = bit == 15 ? 2 : 1;
        *rate = 48000;
        return 0;
    }
    return -1;
}
