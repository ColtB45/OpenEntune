/* cp-app: MFi authentication-chip probe on /dev/i2c2.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This is the Entune 2.0 MFi path only: OMAP5 GPIO2 bit 30 powers the chip
 * and /dev/i2c2 carries the register transfers to 7-bit address 0x10.
 * /dev/i2c4 is never touched.  The chip is powered off on every exit path.
 */
#include "mfi/MfiProbe.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <devctl.h>

#include "crypto/Crypto.h"
#include "util/Log.hpp"

namespace openentune {
namespace carplay {

namespace {

constexpr const char *kI2cPath = "/dev/i2c2";

// QNX 6.5 hw/i2c.h values used by the OMAP35xx/OMAP4 I2C resource manager.
constexpr uint32_t kDcmdI2cSend = 0x80100505u;
constexpr uint32_t kDcmdI2cRecv = 0xc0140506u;
constexpr uint32_t kDcmdI2cSendRecv = 0xc0140507u;
constexpr uint32_t kI2cAddrFmt7Bit = 2u;
constexpr uint8_t kMfiAddress = 0x10;

constexpr uint8_t kRegDeviceVersion = 0x00;
constexpr uint8_t kRegFwVersion = 0x01;
constexpr uint8_t kRegProtoMajor = 0x02;
constexpr uint8_t kRegProtoMinor = 0x03;
constexpr uint8_t kRegErrorCode = 0x05;
constexpr uint8_t kRegAuthCtrl = 0x10;
constexpr uint8_t kRegSigLen = 0x11;
constexpr uint8_t kRegSigData = 0x12;
constexpr uint8_t kRegChallengeLen = 0x20;
constexpr uint8_t kRegChallengeData = 0x21;
constexpr uint8_t kRegCertLen = 0x30;
constexpr uint8_t kRegCertData = 0x31;

constexpr uint32_t kGpio2PhysBase = 0x48055000u;
constexpr uint32_t kGpio2DataOut = 0x13cu;
constexpr uint32_t kGpio2ClearDataOut = 0x190u;
constexpr uint32_t kGpio2SetDataOut = 0x194u;
constexpr uint32_t kMfiPowerBit = (1u << 30);

struct I2cAddr {
  uint32_t addr;
  uint32_t fmt;
};

struct I2cSend {
  I2cAddr slave;
  uint32_t len;
  uint32_t stop;
};

struct I2cSendRecv {
  I2cAddr slave;
  uint32_t send_len;
  uint32_t recv_len;
  uint32_t stop;
};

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

void sleepMs(unsigned ms) {
  struct timespec ts;
  ts.tv_sec = (time_t)(ms / 1000);
  ts.tv_nsec = (long)(ms % 1000) * 1000000L;
  while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
  }
}

bool writeFile(const std::string &path, const uint8_t *data, size_t len) {
  FILE *f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) {
    cpLog("mfi: fopen(%s): %s", path.c_str(), std::strerror(errno));
    return false;
  }
  bool ok = (len == 0) || (std::fwrite(data, 1, len, f) == len);
  if (std::fclose(f) != 0) ok = false;
  if (!ok) {
    cpLog("mfi: write %s failed: %s", path.c_str(), std::strerror(errno));
  }
  return ok;
}

uint16_t be16(const uint8_t *p) {
  return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

class MfiProbe {
 public:
  explicit MfiProbe(const MfiProbeOptions &opts) : opts_(opts) {}
  ~MfiProbe() { close(); }

  int run() {
    if (!prepareOutDir()) return 1;
    if (!powerOn()) return 1;
    if (!openI2c()) return 1;

    uint8_t version[4] = {0xff, 0xff, 0xff, 0xff};
    bool gotVersion = false;
    for (int tries = 0; tries < 3; ++tries) {
      if (readRetry(kRegDeviceVersion, version, sizeof(version), 5) &&
          version[0] != 0xff) {
        gotVersion = true;
        break;
      }
    }
    if (!gotVersion) {
      cpLog("mfi: version read failed");
      return 1;
    }
    cpLog("mfi: version 0x%02x, firmware 0x%02x, protocol %u.%u",
          version[0], version[1], version[2], version[3]);

    uint8_t cert[1280];
    size_t certLen = 0;
    if (!readCertificate(cert, sizeof(cert), &certLen)) return 1;
    cpLog("mfi: certificate %zu bytes, first=%02x %02x %02x %02x", certLen,
          cert[0], cert[1], cert[2], cert[3]);
    writeFile(opts_.outDir + "/mfi-cert.der", cert, certLen);

    uint8_t challenge[20];
    readRandom(challenge, sizeof(challenge));
    if (!writeFile(opts_.outDir + "/mfi-challenge.bin", challenge,
                   sizeof(challenge))) {
      return 1;
    }

    size_t sigLen = 0;
    uint8_t sig[128];
    if (opts_.doSign && !signChallenge(challenge, sizeof(challenge), sig,
                                       sizeof(sig), &sigLen)) {
      return 1;
    }
    int verified = -1;
    if (sigLen > 0) {
      cpLog("mfi: signature %zu bytes", sigLen);
      writeFile(opts_.outDir + "/mfi-signature.bin", sig, sigLen);
      verified = acp_signature_fits(cert, (unsigned)certLen, challenge,
                                    (unsigned)sizeof(challenge), sig,
                                    (unsigned)sigLen);
      cpLog("mfi: signature %s certificate",
            verified > 0   ? "fits"
            : verified == 0 ? "does NOT fit"
                            : "could not be checked against");
    }

    char summary[512];
    int n = std::snprintf(
        summary, sizeof(summary),
        "device_version=0x%02x\nfirmware=0x%02x\nprotocol=%u.%u\n"
        "cert_bytes=%zu\nsignature_bytes=%zu\nchallenge_bytes=%zu\n"
        "signature_verified=%d\n",
        version[0], version[1], version[2], version[3], certLen, sigLen,
        sizeof(challenge), verified);
    if (n > 0) {
      writeFile(opts_.outDir + "/mfi-summary.txt", (const uint8_t *)summary,
                (size_t)n);
    }
    cpLog("mfi: done; artifacts in %s", opts_.outDir.c_str());
    return 0;
  }

 private:
  bool prepareOutDir() {
    if (::mkdir(opts_.outDir.c_str(), 0755) != 0 && errno != EEXIST) {
      cpLog("mfi: mkdir(%s): %s", opts_.outDir.c_str(), std::strerror(errno));
      return false;
    }
    return true;
  }

  bool powerOn() {
    void *p = ::mmap_device_memory(nullptr, 4096,
                                   PROT_READ | PROT_WRITE | PROT_NOCACHE, 0,
                                   kGpio2PhysBase);
    if (p == MAP_FAILED) {
      cpLog("mfi: mmap_device_memory(0x%08x) failed: %s", kGpio2PhysBase,
            std::strerror(errno));
      return false;
    }
    gpio_ = static_cast<volatile uint8_t *>(p);
    volatile uint32_t *clear =
        reinterpret_cast<volatile uint32_t *>(gpio_ + kGpio2ClearDataOut);
    volatile uint32_t *set =
        reinterpret_cast<volatile uint32_t *>(gpio_ + kGpio2SetDataOut);
    volatile uint32_t *out =
        reinterpret_cast<volatile uint32_t *>(gpio_ + kGpio2DataOut);
    *clear = kMfiPowerBit;
    __sync_synchronize();
    sleepMs(50);
    *set = kMfiPowerBit;
    __sync_synchronize();
    sleepMs(30);
    __sync_synchronize();
    cpLog("mfi: GPIO2 bit30 on (DATAOUT=0x%08x)", (unsigned)*out);
    return true;
  }

  void powerOff() {
    if (gpio_ != nullptr) {
      volatile uint32_t *clear =
          reinterpret_cast<volatile uint32_t *>(gpio_ + kGpio2ClearDataOut);
      volatile uint32_t *out =
          reinterpret_cast<volatile uint32_t *>(gpio_ + kGpio2DataOut);
      *clear = kMfiPowerBit;
      __sync_synchronize();
      sleepMs(10);
      __sync_synchronize();
      cpLog("mfi: GPIO2 bit30 off (DATAOUT=0x%08x)", (unsigned)*out);
      ::munmap_device_memory((void *)gpio_, 4096);
      gpio_ = nullptr;
    }
  }

  bool openI2c() {
    fd_ = ::open(kI2cPath, O_RDWR);
    if (fd_ < 0) {
      cpLog("mfi: open %s: %s", kI2cPath, std::strerror(errno));
      return false;
    }
    return true;
  }

  void close() {
    if (fd_ >= 0) {
      ::close(fd_);
      fd_ = -1;
    }
    powerOff();
  }

  bool i2cWrite(uint8_t reg, const uint8_t *data, size_t len) {
    if (len + 1 > sizeof(SendBuf::data)) return false;
    SendBuf b;
    std::memset(&b, 0, sizeof(b));
    b.addr = kMfiAddress;
    b.fmt = kI2cAddrFmt7Bit;
    b.len = (uint32_t)(len + 1);
    b.stop = 1;
    b.data[0] = reg;
    if (len > 0) std::memcpy(&b.data[1], data, len);
    int info = 0;
    int rc = ::devctl(fd_, (int)kDcmdI2cSend, &b, 16 + len + 1, &info);
    return rc == EOK;
  }

  bool i2cRead(uint8_t reg, uint8_t *out, size_t len) {
    if (len == 0 || len > sizeof(SendRecvBuf::data)) return false;
    SendRecvBuf b;
    std::memset(&b, 0, sizeof(b));
    b.addr = kMfiAddress;
    b.fmt = kI2cAddrFmt7Bit;
    b.send_len = 1;
    b.recv_len = (uint32_t)len;
    b.stop = 1;
    b.data[0] = reg;
    int info = 0;
    int rc = ::devctl(fd_, (int)kDcmdI2cSendRecv, &b, 20 + len, &info);
    if (rc != EOK) return false;
    std::memcpy(out, b.data, len);
    return true;
  }

  bool writeRetry(uint8_t reg, const uint8_t *data, size_t len,
                  int attempts) {
    for (int i = 0; i < attempts; ++i) {
      if (i2cWrite(reg, data, len)) return true;
      sleepMs(20);
    }
    return false;
  }

  bool readRetry(uint8_t reg, uint8_t *out, size_t len, int attempts) {
    for (int i = 0; i < attempts; ++i) {
      if (i2cRead(reg, out, len)) return true;
      sleepMs(20);
    }
    return false;
  }

  bool readCertificate(uint8_t *out, size_t cap, size_t *outLen) {
    uint8_t lb[2];
    if (!readRetry(kRegCertLen, lb, sizeof(lb), 5)) {
      cpLog("mfi: cert length read failed");
      return false;
    }
    unsigned total = be16(lb);
    if (total == 0 || total > cap || total == 0xffff) {
      cpLog("mfi: invalid certificate length %u", total);
      return false;
    }
    size_t got = 0;
    while (got < total) {
      size_t chunk = total - got;
      if (chunk > 128) chunk = 128;
      uint8_t reg = (uint8_t)(kRegCertData + got / 128);
      if (!readRetry(reg, out + got, chunk, 5)) {
        cpLog("mfi: cert page 0x%02x failed at %zu", reg, got);
        return false;
      }
      got += chunk;
    }
    *outLen = got;
    return true;
  }

  bool signChallenge(const uint8_t *challenge, size_t clen, uint8_t *sig,
                     size_t cap, size_t *sigLen) {
    if (clen == 0 || clen > 128) return false;
    uint8_t lb[2] = {(uint8_t)(clen >> 8), (uint8_t)clen};
    if (!writeRetry(kRegChallengeLen, lb, sizeof(lb), 5) ||
        !writeRetry(kRegChallengeData, challenge, clen, 5)) {
      cpLog("mfi: challenge write failed");
      return false;
    }
    uint8_t start = 1;
    if (!writeRetry(kRegAuthCtrl, &start, 1, 5)) {
      cpLog("mfi: auth start failed");
      return false;
    }
    uint8_t status = 0;
    int reads = 0;
    for (int i = 0; i < 250; ++i) {
      sleepMs(20);
      uint8_t b = 0;
      if (readRetry(kRegAuthCtrl, &b, 1, 1)) {
        status = b;
        ++reads;
        if ((status & 0x70) == 0x10 || (status & 0x80)) break;
      }
    }
    if ((status & 0x70) != 0x10) {
      uint8_t err = 0;
      if (readRetry(kRegErrorCode, &err, 1, 1)) {
        cpLog("mfi: signing ended status=0x%02x error=0x%02x after %d polls",
              status, err, reads);
      } else {
        cpLog("mfi: signing ended status=0x%02x after %d polls", status,
              reads);
      }
      return false;
    }
    uint8_t sl[2];
    if (!readRetry(kRegSigLen, sl, sizeof(sl), 5)) {
      cpLog("mfi: signature length read failed");
      return false;
    }
    unsigned n = be16(sl);
    if (n == 0 || n > cap || n > 128) {
      cpLog("mfi: invalid signature length %u", n);
      return false;
    }
    if (!readRetry(kRegSigData, sig, n, 5)) {
      cpLog("mfi: signature read failed");
      return false;
    }
    *sigLen = n;
    return true;
  }

  void readRandom(uint8_t *out, size_t len) {
    int fd = ::open("/dev/urandom", O_RDONLY);
    size_t got = 0;
    if (fd >= 0) {
      while (got < len) {
        ssize_t n = ::read(fd, out + got, len - got);
        if (n <= 0) break;
        got += (size_t)n;
      }
      ::close(fd);
    }
    for (; got < len; ++got) out[got] = (uint8_t)(0x13 + got);
  }

  MfiProbeOptions opts_;
  int fd_ = -1;
  volatile uint8_t *gpio_ = nullptr;
};

}  // namespace

int runMfiProbe(const MfiProbeOptions &opts) {
  MfiProbe probe(opts);
  return probe.run();
}

}  // namespace carplay
}  // namespace openentune
