/* cp-app: lockdown and the carkit service over the USB multiplexor.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Ported from the GPLv3 nbt_carplay reference (Copyright (C) 2026 Valentin
 * Radu).  The USB transport is injected as callbacks so the protocol core can
 * be host-tested and later wired to cp-app's raw usbdi backend.
 */
#ifndef CP_APP_LOCKDOWN_H
#define CP_APP_LOCKDOWN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Raw USB mux bulk transport.  xfer: dir 1 = OUT, 0 = IN; returns 0 /
 * ETIMEDOUT / error, *actual bytes moved.  out_packet is the bulk OUT
 * wMaxPacketSize (64 on a full-speed link, 512 high speed). */
struct mux_io {
    void *ctx;
    unsigned out_packet;
    int (*xfer)(void *ctx, int out, void *data, unsigned n, unsigned ms,
                unsigned *actual);
    int (*gone)(void *ctx);
};

struct stream;

/* multiplexor, pairing if needed ("Trust"), TLS session, com.apple.carkit.service (TLS): the stream for iAP2 */
int carkit_connect(const struct mux_io *io, struct stream **out);
void carkit_close(void);
int stream_write(struct stream *s, const unsigned char *b, unsigned n);
int stream_read_some(struct stream *s, unsigned char *b, unsigned n, unsigned ms); /* bytes, 0 = none, -1 */

/* What of a TCP segment's payload over the multiplexor is new: the iPhone's
 * segment starts at seq with len bytes, `expect` is the next byte we wait
 * for.  0 = all of it was had already (a repeat), -1 = it starts after
 * `expect` (bytes before it were lost), else the bytes to take, *skip of
 * them at the start were had already. */
static inline int tcp_new_part(unsigned seq, unsigned len, unsigned expect,
                               unsigned *skip) {
    const unsigned behind = expect - seq;
    *skip = 0;
    if (behind & 0x80000000u) return -1;
    if (behind >= len) return 0;
    *skip = behind;
    return (int)(len - behind);
}

#ifdef __cplusplus
}
#endif

#endif
