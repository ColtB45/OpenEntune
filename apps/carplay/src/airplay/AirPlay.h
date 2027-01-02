/* cp-app: wired AirPlay receiver for CarPlay.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Ported from the GPLv3 nbt_carplay reference (Copyright (C) 2026 Valentin
 * Radu), trimmed to the wired CarPlay flow (LPCM audio, H.264 screen, mic,
 * touch screen, event channel).  Media sockets/decryption live in the app's
 * media/ and input/ modules behind the hooks below.
 */
#ifndef CP_APP_AIRPLAY_H
#define CP_APP_AIRPLAY_H

#include "bplist/Bplist.h"
#include "net/Net.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AIRPLAY_PORT 7000
#define AIRPLAY_SOURCE_VERSION "950.7.1"

#define AIRPLAY_HID_MEDIA 0x2a2a2a2cu
#define AIRPLAY_HID_PHONE 0x2a2a2a2du
#define AIRPLAY_HID_TOUCH 0x2a2a2a2eu
#define AIRPLAY_OEM_ICON_LABEL "Exit"

struct airplay_hooks {
    void *ctx;
    /* Open a data/control port for stream type 110 (screen), 100/101 (audio).
     * For audio, *data_port and *control_port are returned. */
    int (*stream_open)(void *ctx, int type, const char *audio_type,
                       unsigned long long format, unsigned long long connection,
                       const unsigned char key[32], unsigned short *data_port,
                       unsigned short *control_port);
    void (*stream_control)(void *ctx, int type, unsigned short control_port);
    void (*stream_close)(void *ctx, int type); /* -1: all */
    /* Start/stop sending platform microphone PCM to the iPhone. */
    int (*mic_start)(void *ctx, const struct net_addr *to,
                     const unsigned char key[32], int codec, int rate,
                     int channels, int payload_type, int frames_per_packet);
    void (*mic_stop)(void *ctx);
    /* iPhone pressed the head unit's CarPlay OEM "Return to Car" icon
     * (inbound AirPlay event command type "requestUI"). */
    void (*host_ui_request)(void *ctx);
};

struct airplay_request {
    char method[16], path[128], protocol[16];
    unsigned cseq;
    int has_cseq;
    const unsigned char *body;
    unsigned body_n;
};

struct airplay_response {
    int status;
    const char *type;
    unsigned char *body;
    unsigned body_n;
};

/* identity / pairing state (persistent under g_opt.state_dir) */
int airplay_identity(void);
const char *airplay_public_hex(void);
const char *airplay_pairing_id(void);
unsigned long long airplay_features(void);

/* HTTP/plist helpers (exported for host tests). */
int airplay_parse_request(const unsigned char *buf, unsigned n,
                          struct airplay_request *r);
unsigned char *airplay_build_response(const struct airplay_request *q,
                                      const struct airplay_response *a,
                                      unsigned *n);
struct bp *airplay_build_info_plist(void);
/* Decode and dispatch an inbound AirPlay command plist (event/control
 * POST /command).  Exported for host tests. */
void airplay_handle_command_plist(const unsigned char *body, unsigned n);

/* TLV8 helpers used by pair-setup / pair-verify. */
int airplay_tlv_get(const unsigned char *b, unsigned n, unsigned type,
                    unsigned char *out, unsigned size);
void airplay_tlv_put(unsigned char *b, unsigned *at, unsigned type,
                     const unsigned char *v, unsigned n);

int airplay_start(unsigned short port, const struct airplay_hooks *hooks);
void airplay_stop(void);

int airplay_connected(void);
int airplay_active(void);

/* Event-channel commands, callable from any thread. */
void airplay_hid(unsigned uid, const unsigned char *report, unsigned n);
void airplay_touch(int x, int y, int down);
void airplay_key_frame(void);
void airplay_request_ui(const char *url);
void airplay_siri(void);

#ifdef __cplusplus
}
#endif

#endif
