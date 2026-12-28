/* cp-app: Entune 2.0 MFi authentication chip driver (/dev/i2c2 + GPIO2 bit30).
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "mfi/MfiChip.h"

#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "core/Compat.h"
#include "crypto/Crypto.h"

static const char *kI2cPath = "/dev/i2c2";

static const uint32_t kDcmdI2cSend = 0x80100505u;
static const uint32_t kDcmdI2cSendRecv = 0xc0140507u;
static const uint32_t kI2cAddrFmt7Bit = 2u;
static const uint8_t kMfiAddress = 0x10;

static const uint8_t kRegDeviceVersion = 0x00;
static const uint8_t kRegErrorCode = 0x05;
static const uint8_t kRegAuthCtrl = 0x10;
static const uint8_t kRegSigLen = 0x11;
static const uint8_t kRegSigData = 0x12;
static const uint8_t kRegChallengeLen = 0x20;
static const uint8_t kRegChallengeData = 0x21;
static const uint8_t kRegCertLen = 0x30;
static const uint8_t kRegCertData = 0x31;

static const uint32_t kGpio2PhysBase = 0x48055000u;
static const uint32_t kGpio2DataOut = 0x13cu;
static const uint32_t kGpio2ClearDataOut = 0x190u;
static const uint32_t kGpio2SetDataOut = 0x194u;
static const uint32_t kMfiPowerBit = (1u << 30);

struct SendBuf {
    uint32_t addr;
    uint32_t fmt;
    uint32_t len;
    uint32_t stop;
    uint8_t data[2048];
};

struct SendRecvBuf {
    uint32_t addr;
    uint32_t fmt;
    uint32_t send_len;
    uint32_t recv_len;
    uint32_t stop;
    uint8_t data[2048];
};

static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;
static int g_fd = -1;
static volatile uint8_t *g_gpio;
static unsigned char g_cert[1280];
static unsigned g_certn;
static unsigned char g_version[4];
static int g_nocheck;
static int g_last_fit = -1;

static void sleep_ms_local(unsigned ms) {
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000);
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

static uint16_t be16(const unsigned char *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static int power_on_locked(void) {
    void *p;
    if (g_gpio) return 0;
    p = mmap_device_memory(0, 4096, PROT_READ | PROT_WRITE | PROT_NOCACHE, 0,
                           kGpio2PhysBase);
    if (p == MAP_FAILED) {
        say("mfi: mmap GPIO2 failed: %s", strerror(errno));
        return -1;
    }
    g_gpio = (volatile uint8_t *)p;
    {
        volatile uint32_t *clear =
            (volatile uint32_t *)(g_gpio + kGpio2ClearDataOut);
        volatile uint32_t *set =
            (volatile uint32_t *)(g_gpio + kGpio2SetDataOut);
        *clear = kMfiPowerBit;
        __sync_synchronize();
        sleep_ms_local(50);
        *set = kMfiPowerBit;
        __sync_synchronize();
        sleep_ms_local(30);
    }
    return 0;
}

static void power_off_locked(void) {
    if (!g_gpio) return;
    {
        volatile uint32_t *clear =
            (volatile uint32_t *)(g_gpio + kGpio2ClearDataOut);
        *clear = kMfiPowerBit;
        __sync_synchronize();
        sleep_ms_local(10);
    }
    munmap_device_memory((void *)g_gpio, 4096);
    g_gpio = 0;
}

static int i2c_write_locked(uint8_t reg, const unsigned char *data,
                            size_t len) {
    struct SendBuf b;
    int info = 0, rc;
    if (g_fd < 0 || len + 1 > sizeof(b.data)) return -1;
    memset(&b, 0, sizeof(b));
    b.addr = kMfiAddress;
    b.fmt = kI2cAddrFmt7Bit;
    b.len = (uint32_t)(len + 1);
    b.stop = 1;
    b.data[0] = reg;
    if (len) memcpy(&b.data[1], data, len);
    rc = devctl(g_fd, (int)kDcmdI2cSend, &b, 16 + len + 1, &info);
    return rc == EOK ? 0 : -1;
}

static int i2c_read_locked(uint8_t reg, unsigned char *out, size_t len) {
    struct SendRecvBuf b;
    int info = 0, rc;
    if (g_fd < 0 || len == 0 || len > sizeof(b.data)) return -1;
    memset(&b, 0, sizeof(b));
    b.addr = kMfiAddress;
    b.fmt = kI2cAddrFmt7Bit;
    b.send_len = 1;
    b.recv_len = (uint32_t)len;
    b.stop = 1;
    b.data[0] = reg;
    rc = devctl(g_fd, (int)kDcmdI2cSendRecv, &b, 20 + len, &info);
    if (rc != EOK) return -1;
    memcpy(out, b.data, len);
    return 0;
}

static int write_retry_locked(uint8_t reg, const unsigned char *data,
                              size_t len, int attempts) {
    int i;
    for (i = 0; i < attempts; ++i) {
        if (i2c_write_locked(reg, data, len) == 0) return 0;
        sleep_ms_local(20);
    }
    return -1;
}

static int read_retry_locked(uint8_t reg, unsigned char *out, size_t len,
                             int attempts) {
    int i;
    for (i = 0; i < attempts; ++i) {
        if (i2c_read_locked(reg, out, len) == 0) return 0;
        sleep_ms_local(20);
    }
    return -1;
}

static int open_locked(void) {
    int tries;
    if (g_fd >= 0) return 0;
    if (power_on_locked()) return -1;
    g_fd = open(kI2cPath, O_RDWR);
    if (g_fd < 0) {
        say("mfi: open %s failed: %s", kI2cPath, strerror(errno));
        power_off_locked();
        return -1;
    }
    for (tries = 0; tries < 3; ++tries) {
        if (read_retry_locked(kRegDeviceVersion, g_version, 4, 5) == 0 &&
            g_version[0] != 0xff)
            break;
    }
    if (tries == 3) {
        say("mfi: version read failed");
        close(g_fd);
        g_fd = -1;
        power_off_locked();
        return -1;
    }
    sayv("mfi: chip version 0x%02x, firmware 0x%02x, protocol %u.%u", g_version[0],
        g_version[1], g_version[2], g_version[3]);
    return 0;
}

int acp_open(void) {
    int r;
    pthread_mutex_lock(&g_m);
    r = open_locked();
    pthread_mutex_unlock(&g_m);
    return r;
}

int acp_major(void) {
    int major;
    pthread_mutex_lock(&g_m);
    if (g_fd < 0) open_locked();
    major = g_version[2] ? g_version[2] : 2;
    pthread_mutex_unlock(&g_m);
    return major;
}

static int read_cert_locked(void) {
    unsigned char lb[2];
    unsigned total, got = 0, h = 2166136261u, i;
    if (g_certn) return 0;
    if (read_retry_locked(kRegCertLen, lb, sizeof(lb), 5)) {
        say("mfi: certificate length read failed");
        return -1;
    }
    total = be16(lb);
    if (!total || total > sizeof(g_cert) || total == 0xffff) {
        say("mfi: invalid certificate length %u", total);
        return -1;
    }
    while (got < total) {
        size_t chunk = total - got;
        uint8_t reg = (uint8_t)(kRegCertData + got / 128);
        if (chunk > 128) chunk = 128;
        if (read_retry_locked(reg, g_cert + got, chunk, 5)) {
            say("mfi: certificate page 0x%02x failed at %u", reg, got);
            return -1;
        }
        got += (unsigned)chunk;
    }
    for (i = 0; i < total; ++i) h = (h ^ g_cert[i]) * 16777619u;
    g_certn = total;
    sayv("mfi: certificate %u bytes, check %08x", g_certn, h);
    return 0;
}

int acp_cert(const unsigned char **cert, unsigned *n) {
    int r = -1;
    pthread_mutex_lock(&g_m);
    if (open_locked()) goto out;
    if (read_cert_locked()) goto out;
    *cert = g_cert;
    *n = g_certn;
    r = 0;
out:
    pthread_mutex_unlock(&g_m);
    return r;
}

static int sign_once_locked(const unsigned char *challenge, unsigned clen,
                            unsigned char *sig, unsigned *slen,
                            unsigned *reads) {
    unsigned char lb[2], b[1], status = 0;
    unsigned i, n;
    long long t0 = ms_now();
    lb[0] = (unsigned char)(clen >> 8);
    lb[1] = (unsigned char)clen;
    if (write_retry_locked(kRegChallengeLen, lb, 2, 5) ||
        write_retry_locked(kRegChallengeData, challenge, clen, 5)) {
        say("mfi: challenge write failed");
        return -1;
    }
    b[0] = 1;
    if (write_retry_locked(kRegAuthCtrl, b, 1, 5)) {
        say("mfi: auth start failed");
        return -1;
    }
    for (i = 0; i < 1000; ++i) {
        sleep_ms_local(5);
        if (i2c_read_locked(kRegAuthCtrl, b, 1) == 0) {
            status = b[0];
            if ((status & 0x70) == 0x10 || (status & 0x80)) break;
        }
    }
    if (reads) *reads += i + 1;
    if ((status & 0x70) != 0x10) {
        unsigned char err = 0;
        say("mfi: signing ended status=0x%02x after %lld ms", status,
            ms_now() - t0);
        if (read_retry_locked(kRegErrorCode, &err, 1, 1) == 0)
            say("mfi: error code 0x%02x", err);
        return -1;
    }
    if (read_retry_locked(kRegSigLen, lb, 2, 5)) return -1;
    n = be16(lb);
    if (!n || n > 128) {
        say("mfi: invalid signature length %u", n);
        return -1;
    }
    if (read_retry_locked(kRegSigData, sig, n, 5)) return -1;
    *slen = n;
    return 0;
}

int acp_sign(const unsigned char *challenge, unsigned clen,
             unsigned char *sig, unsigned *slen) {
    unsigned char prev[128];
    unsigned prevn = 0, reads = 0, tries;
    long long t0 = ms_now();
    int r = -1, fit = -1;
    if (!challenge || clen == 0 || clen > 128) return -1;
    pthread_mutex_lock(&g_m);
    if (open_locked()) goto out;
    if (!g_certn && read_cert_locked()) goto out;
    for (tries = 1; tries <= 3; ++tries) {
        if (sign_once_locked(challenge, clen, sig, slen, &reads)) {
            r = -1;
            break;
        }
        r = 0;
        fit = g_nocheck ? -1
                        : acp_signature_fits(g_cert, g_certn, challenge, clen,
                                             sig, *slen);
        if (fit) break;
        if (*slen == prevn && !memcmp(prev, sig, prevn)) {
            g_nocheck = 1;
            say("mfi: same signature twice does not fit the certificate; "
                "verification disabled");
            break;
        }
        say("mfi: signature %u does not fit the certificate: signing again",
            tries);
        memcpy(prev, sig, *slen);
        prevn = *slen;
    }
    if (!r)
        sayv("mfi: signed %u bytes in %lld ms, %u status reads, %s", clen,
            ms_now() - t0, reads,
            fit > 0 ? "verified against certificate"
                    : fit < 0 ? "not verified" : "does NOT fit certificate");
out:
    g_last_fit = fit;
    pthread_mutex_unlock(&g_m);
    return r;
}

int mfi_last_fit(void) { return g_last_fit; }

void mfi_shutdown(void) {
    pthread_mutex_lock(&g_m);
    if (g_fd >= 0) {
        close(g_fd);
        g_fd = -1;
    }
    power_off_locked();
    pthread_mutex_unlock(&g_m);
}
