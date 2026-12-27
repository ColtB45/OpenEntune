/* cp-app: Phase 1 wired CarPlay USB/NCM probe using raw QNX usbdi.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Mirrors the proven nbt-aacp probe flow, but uses Entune 2.0's raw usbdi
 * directly so the existing aa-app libusb shim stays untouched:
 *   - read descriptors without selecting configuration 1
 *   - optionally send vendor IN 0xc0/0x52 wValue=0 wIndex=4 wLength=1
 *   - wait for re-enumeration, select the mux+NCM config, reconnect usbdi
 *   - attach mux/NCM interfaces separately, open pipes, set NCM NTB16/input
 *
 * It never kills or restarts stock processes.  If a stock handler holds an
 * interface, attach reports EBUSY and the probe logs it for bench analysis.
 */
#include "usb/UsbProbe.hpp"

#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/usbdi.h>
#include <unistd.h>
#include <vector>

#include "util/Log.hpp"

namespace openentune {
namespace carplay {

namespace {

constexpr uint16_t kAppleVendor = 0x05ac;
constexpr unsigned kMaxInstances = 64;
constexpr unsigned kMaxConfigs = 16;
constexpr unsigned kMaxInterfaces = 16;
constexpr unsigned kMaxAlt = 4;
constexpr unsigned kNcmDefaultIn = 16384;
constexpr unsigned kFullSpeedReadLimit = 4096;

long long monoMs() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

uint16_t get16le(const uint8_t *p) {
  return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

uint32_t get32le(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

void put32le(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

const char *ifaceName(unsigned c, unsigned s, unsigned p) {
  if (c == 0xff && s == 0xfe && p == 0x02) return "Apple USB multiplexor";
  if (c == 0xff && s == 0xfd && p == 0x01) return "Apple USB Ethernet";
  if (c == 0xff && s == 0xf0) return "iAP";
  if (c == 0x02 && s == 0x0d) return "CDC NCM control";
  if (c == 0x0a) return "CDC data";
  if (c == 0x06) return "PTP (still image)";
  if (c == 0x01) return "audio";
  if (c == 0x03) return "HID";
  return "";
}

struct BulkPipe {
  struct usbd_pipe *pipe = nullptr;
  struct usbd_urb *urb = nullptr;
  uint8_t *buf = nullptr;
  unsigned size = 0;
  unsigned ep = 0;
  unsigned packet = 0;
  bool in = false;
  bool interrupt = false;
  bool pending = false;
  bool done = false;
  uint32_t status = 0;
  uint32_t actual = 0;
  pthread_mutex_t mtx;
  pthread_cond_t cv;

  BulkPipe() {
    pthread_mutex_init(&mtx, nullptr);
    pthread_cond_init(&cv, nullptr);
  }
  ~BulkPipe() {
    close();
    pthread_cond_destroy(&cv);
    pthread_mutex_destroy(&mtx);
  }
  BulkPipe(const BulkPipe &) = delete;
  BulkPipe &operator=(const BulkPipe &) = delete;

  static void doneCb(struct usbd_urb *urb, struct usbd_pipe *pipe,
                     void *arg) {
    (void)pipe;
    BulkPipe *p = static_cast<BulkPipe *>(arg);
    uint32_t st = 0, len = 0;
    usbd_urb_status(urb, &st, &len);
    pthread_mutex_lock(&p->mtx);
    p->status = st;
    p->actual = len;
    p->done = true;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->mtx);
  }

  bool waitDone(unsigned ms) {
    struct timeval now;
    struct timespec ts;
    gettimeofday(&now, nullptr);
    ts.tv_sec = now.tv_sec + (time_t)(ms / 1000);
    ts.tv_nsec = (long)now.tv_usec * 1000L + (long)(ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
      ts.tv_sec++;
      ts.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&mtx);
    while (!done) {
      int rc = pthread_cond_timedwait(&cv, &mtx, &ts);
      if (rc == ETIMEDOUT) break;
    }
    bool ok = done;
    pthread_mutex_unlock(&mtx);
    return ok;
  }

  bool start(const void *data, unsigned n, unsigned timeoutMs) {
    if (pipe == nullptr || urb == nullptr || buf == nullptr) return false;
    if (pending) return false;
    if (n > size) n = size;
    if (!in && data != nullptr && n > 0) std::memcpy(buf, data, n);
    pthread_mutex_lock(&mtx);
    done = false;
    status = actual = 0;
    pthread_mutex_unlock(&mtx);
    int rc;
    if (interrupt) {
      rc = usbd_setup_interrupt(urb, in ? (URB_DIR_IN | URB_SHORT_XFER_OK)
                                        : (URB_DIR_OUT | URB_SHORT_XFER_OK),
                                buf, n);
    } else {
      rc = usbd_setup_bulk(urb, in ? (URB_DIR_IN | URB_SHORT_XFER_OK)
                                   : (URB_DIR_OUT | URB_SHORT_XFER_OK),
                           buf, n);
    }
    if (rc < 0) return false;
    rc = usbd_io(urb, pipe, &BulkPipe::doneCb, this, timeoutMs);
    if (rc < 0) return false;
    pending = true;
    return true;
  }

  // Wait for completion; if the stack did not complete, abort the pipe and
  // wait so the URB/buffer are never freed while io-usb still owns them.
  bool finish(unsigned ms, uint32_t *st, uint32_t *len, bool *timedOut) {
    bool doneOk = waitDone(ms);
    if (!doneOk && pending) {
      usbd_abort_pipe(pipe);
      doneOk = waitDone(2000);
      if (!doneOk) {
        cpLog("usb: bulk transfer still owned by io-usb after abort; exiting");
        _exit(3);
      }
      if (timedOut) *timedOut = true;
    } else if (timedOut) {
      *timedOut = false;
    }
    pending = false;
    pthread_mutex_lock(&mtx);
    if (st) *st = status;
    if (len) *len = actual;
    pthread_mutex_unlock(&mtx);
    return doneOk;
  }

  void close() {
    if (pending && pipe != nullptr) {
      usbd_abort_pipe(pipe);
      if (!waitDone(2000)) {
        cpLog("usb: pending bulk transfer still owned by io-usb; exiting");
        _exit(3);
      }
      pending = false;
    }
    if (urb != nullptr) {
      usbd_free_urb(urb);
      urb = nullptr;
    }
    if (buf != nullptr) {
      usbd_free(buf);
      buf = nullptr;
    }
    if (pipe != nullptr) {
      usbd_close_pipe(pipe);
      pipe = nullptr;
    }
  }
};

class UsbProbe {
 public:
  explicit UsbProbe(const UsbProbeOptions &opts) : opts_(opts) {}
  ~UsbProbe() { cleanup(); }

  int run() {
    if (!connectStack()) return 1;
    cpLog("waiting up to %u s for Apple device", opts_.waitSeconds);
    if (!waitForMore(0, opts_.waitSeconds)) {
      cpLog("no Apple device seen");
      cleanup();
      return 2;
    }
    settle(2000, 15);

    usbd_device_instance_t used{};
    struct usbd_device *dev = attachAny(0, ~0u, ~0u, &used);
    if (dev == nullptr) {
      cpLog("could not attach to any Apple interface (stock handler EBUSY?)");
      cleanup();
      return 1;
    }
    describe(dev);

    CarplayInfo info{};
    findCarplay(dev, &info);
    if (!opts_.requestCarplay && !opts_.setupNcm) {
      detachDevice(dev);
      cleanup();
      cpLog("read-only descriptor probe done");
      return 0;
    }

    if (!info.found) {
      if (!opts_.requestCarplay) {
        cpLog("no CarPlay configuration present; pass --carplay to send 0x52");
        detachDevice(dev);
        cleanup();
        return 1;
      }
      unsigned before = instanceCount();
      int rc = carplayRequest(dev);
      detachDevice(dev);
      dev = nullptr;
      cpLog("0x52 returned rc=%d; waiting up to 15 s for re-enumeration", rc);
      if (!waitForMore(before, 15)) {
        cpLog("device did not re-enumerate after 0x52");
        cleanup();
        return 1;
      }
      if (instanceCount() > before + 1) settle(2000, 10);
      dev = attachAny(before, ~0u, ~0u, &used);
      if (dev == nullptr) {
        cpLog("could not attach to re-enumerated Apple device");
        cleanup();
        return 1;
      }
      describe(dev);
      findCarplay(dev, &info);
    }

    if (!info.found) {
      cpLog("no configuration with USB multiplexor + CDC-NCM");
      detachDevice(dev);
      cleanup();
      return 1;
    }
    cpLog("CarPlay config %u: mux=%u ncm_ctrl=%u ncm_data=%u", info.cfg,
          info.mux, info.ncmCtrl, info.ncmData);

    if (!opts_.setupNcm) {
      detachDevice(dev);
      cleanup();
      cpLog("USB probe done (NCM setup not requested)");
      return 0;
    }

    if (used.config != info.cfg) {
      int rc = usbd_select_config(dev, (uint8_t)info.cfg);
      cpLog("select_config %u: rc=%d (%s)", info.cfg, rc,
            rc == EOK ? "OK" : std::strerror(rc));
      detachDevice(dev);
      dev = nullptr;
      bool reported = false;
      for (int tries = 0; tries < 4; ++tries) {
        disconnectStack();
        if (!connectStack()) {
          cleanup();
          return 1;
        }
        if (waitReported(info, 1000)) {
          reported = true;
          break;
        }
      }
      if (!reported) {
        cpLog("configuration %u interfaces not reported after reconnect",
              info.cfg);
        cleanup();
        return 1;
      }
    } else {
      detachDevice(dev);
      dev = nullptr;
    }

    if (!setupNcmInterfaces(info)) {
      cleanup();
      return 1;
    }
    cleanup();
    cpLog("USB/NCM probe done");
    return 0;
  }

 private:
  struct Inst {
    usbd_device_instance_t inst{};
    bool removed = false;
  };
  struct CarplayInfo {
    bool found = false;
    unsigned cfg = 0;
    unsigned mux = 0;
    unsigned ncmCtrl = 0;
    unsigned ncmData = 0;
  };

  static UsbProbe *g_active;

  static void insertCb(struct usbd_connection *c, usbd_device_instance_t *d) {
    (void)c;
    if (g_active != nullptr) g_active->onInsert(d);
  }
  static void removeCb(struct usbd_connection *c, usbd_device_instance_t *d) {
    (void)c;
    if (g_active != nullptr) g_active->onRemove(d);
  }

  void onInsert(usbd_device_instance_t *d) {
    std::lock_guard<std::mutex> lock(m_);
    cpLog("inserted %04x:%04x path=%u dev=%u gen=%u cfg=%u if=%u alt=%u",
          (unsigned)d->ident.vendor, (unsigned)d->ident.device,
          (unsigned)d->path, (unsigned)d->devno, (unsigned)d->generation,
          (unsigned)d->config, (unsigned)d->iface, (unsigned)d->alternate);
    if (inst_.size() < kMaxInstances) {
      Inst x;
      x.inst = *d;
      x.removed = false;
      inst_.push_back(x);
    }
    changedMs_ = monoMs();
  }

  void onRemove(usbd_device_instance_t *d) {
    std::lock_guard<std::mutex> lock(m_);
    cpLog("removed %04x:%04x path=%u dev=%u cfg=%u if=%u",
          (unsigned)d->ident.vendor, (unsigned)d->ident.device,
          (unsigned)d->path, (unsigned)d->devno, (unsigned)d->config,
          (unsigned)d->iface);
    bool exact = false;
    for (auto &x : inst_) {
      if (x.inst.path == d->path && x.inst.devno == d->devno &&
          x.inst.config == d->config && x.inst.iface == d->iface) {
        x.removed = true;
        exact = true;
      }
    }
    if (!exact) {
      for (auto &x : inst_) {
        if (x.inst.path == d->path && x.inst.devno == d->devno) {
          x.removed = true;
        }
      }
    }
    changedMs_ = monoMs();
  }

  bool connectStack() {
    if (conn_ != nullptr) disconnectStack();
    {
      std::lock_guard<std::mutex> lock(m_);
      inst_.clear();
      changedMs_ = monoMs();
    }
    g_active = this;
    usbd_connect_parm_t parm{};
    usbd_funcs_t funcs{};
    static usbd_device_ident_t ident;
    ident.vendor = kAppleVendor;
    ident.device = ident.dclass = ident.subclass = ident.protocol =
        USBD_CONNECT_WILDCARD;
    funcs.nentries = _USBDI_NFUNCS;
    funcs.insertion = &UsbProbe::insertCb;
    funcs.removal = &UsbProbe::removeCb;
    parm.path = "/dev/io-usb/io-usb";
    parm.vusb = USB_VERSION;
    parm.vusbd = USBD_VERSION;
    parm.ident = &ident;
    parm.funcs = &funcs;
    parm.connect_wait = 1;
    int rc = usbd_connect(&parm, &conn_);
    if (rc != EOK) {
      cpLog("usbd_connect failed: rc=%d (%s)", rc, std::strerror(rc));
      conn_ = nullptr;
      g_active = nullptr;
      return false;
    }
    return true;
  }

  void disconnectStack() {
    if (conn_ != nullptr) {
      usbd_disconnect(conn_);
      conn_ = nullptr;
    }
    g_active = nullptr;
  }

  unsigned instanceCount() {
    std::lock_guard<std::mutex> lock(m_);
    return (unsigned)inst_.size();
  }

  bool waitForMore(unsigned after, unsigned seconds) {
    long long end = monoMs() + (long long)seconds * 1000;
    while (monoMs() < end) {
      if (instanceCount() > after) {
        if (seconds > 0) sleep(1);
        return true;
      }
      usleep(100000);
    }
    return false;
  }

  void settle(unsigned quietMs, unsigned maxSeconds) {
    long long end = monoMs() + (long long)maxSeconds * 1000;
    for (;;) {
      long long changed;
      {
        std::lock_guard<std::mutex> lock(m_);
        changed = changedMs_;
      }
      if (monoMs() - changed >= (long long)quietMs) return;
      if (monoMs() >= end) {
        cpLog("device kept reconnecting for %u s", maxSeconds);
        return;
      }
      usleep(100000);
    }
  }

  bool waitReported(const CarplayInfo &info, unsigned ms) {
    long long end = monoMs() + ms;
    for (;;) {
      unsigned have = 0;
      {
        std::lock_guard<std::mutex> lock(m_);
        for (const auto &x : inst_) {
          if (x.removed || x.inst.config != info.cfg) continue;
          if (x.inst.iface == info.mux) have |= 1;
          if (x.inst.iface == info.ncmCtrl) have |= 2;
          if (x.inst.iface == info.ncmData) have |= 4;
        }
      }
      if (have == 7) return true;
      if (monoMs() >= end) return false;
      usleep(20000);
    }
  }

  struct usbd_device *attachAny(unsigned first, unsigned cfg, unsigned ifc,
                                usbd_device_instance_t *used) {
    unsigned n = instanceCount();
    for (unsigned i = first; i < n; ++i) {
      usbd_device_instance_t inst{};
      bool removed = true;
      {
        std::lock_guard<std::mutex> lock(m_);
        if (i < inst_.size()) {
          inst = inst_[i].inst;
          removed = inst_[i].removed;
        }
      }
      if (removed) continue;
      if (cfg != ~0u && inst.config != cfg) continue;
      if (ifc != ~0u && inst.iface != ifc) continue;
      struct usbd_device *dev = nullptr;
      int rc = usbd_attach(conn_, &inst, 0, &dev);
      if (rc != EOK) {
        if (rc == EBUSY) {
          cpLog("attach cfg=%u if=%u: EBUSY (held by another driver)",
                (unsigned)inst.config, (unsigned)inst.iface);
        } else {
          cpLog("attach cfg=%u if=%u: rc=%d (%s)", (unsigned)inst.config,
                (unsigned)inst.iface, rc, std::strerror(rc));
        }
        continue;
      }
      if (used != nullptr) *used = inst;
      {
        std::lock_guard<std::mutex> lock(devLock_);
        attached_.push_back(dev);
      }
      cpLog("attached cfg=%u if=%u dev=%p", (unsigned)inst.config,
            (unsigned)inst.iface, (void *)dev);
      return dev;
    }
    return nullptr;
  }

  void detachDevice(struct usbd_device *dev) {
    if (dev == nullptr) return;
    {
      std::lock_guard<std::mutex> lock(devLock_);
      for (auto it = attached_.begin(); it != attached_.end(); ++it) {
        if (*it == dev) {
          attached_.erase(it);
          break;
        }
      }
    }
    usbd_detach(dev);
  }

  void detachAll() {
    std::vector<struct usbd_device *> copy;
    {
      std::lock_guard<std::mutex> lock(devLock_);
      copy.swap(attached_);
    }
    for (auto it = copy.rbegin(); it != copy.rend(); ++it) {
      usbd_detach(*it);
    }
  }

  void cleanup() {
    detachAll();
    disconnectStack();
  }

  const char *text(struct usbd_device *dev, unsigned index) {
    if (index == 0) return "";
    char *s = usbd_string(dev, (uint8_t)index, 0);
    return s != nullptr ? s : "";
  }

  void describe(struct usbd_device *dev) {
    struct usbd_desc_node *dn = nullptr;
    usbd_device_descriptor_t *d = usbd_device_descriptor(dev, &dn);
    if (d == nullptr) {
      cpLog("no device descriptor");
      return;
    }
    cpLog("device %04x:%04x \"%s\" \"%s\" USB %x.%02x configs=%u",
          (unsigned)d->idVendor, (unsigned)d->idProduct,
          text(dev, d->iManufacturer), text(dev, d->iProduct),
          (unsigned)(d->bcdUSB >> 8), (unsigned)(d->bcdUSB & 0xff),
          (unsigned)d->bNumConfigurations);
    for (unsigned cfg = 1; cfg <= kMaxConfigs; ++cfg) {
      struct usbd_desc_node *cn = nullptr;
      usbd_configuration_descriptor_t *c =
          usbd_configuration_descriptor(dev, (uint8_t)cfg, &cn);
      if (c == nullptr) continue;
      cpLog("  cfg %u \"%s\": interfaces=%u power=%umA", (unsigned)cfg,
            text(dev, c->iConfiguration), (unsigned)c->bNumInterfaces,
            (unsigned)c->MaxPower * 2);
      for (unsigned ifc = 0; ifc < kMaxInterfaces; ++ifc) {
        for (unsigned alt = 0; alt < kMaxAlt; ++alt) {
          struct usbd_desc_node *in = nullptr;
          usbd_interface_descriptor_t *i = usbd_interface_descriptor(
              dev, (uint8_t)cfg, (uint8_t)ifc, (uint8_t)alt, &in);
          if (i == nullptr) continue;
          char eps[256];
          size_t at = 0;
          eps[0] = 0;
          for (int k = 0;; ++k) {
            struct usbd_desc_node *en = nullptr;
            usbd_descriptors_t *e = usbd_parse_descriptors(
                dev, in, USB_DESC_ENDPOINT, k, &en);
            if (e == nullptr) break;
            const char *kind = (e->endpoint.bmAttributes & 3) == 2 ? "bulk"
                               : (e->endpoint.bmAttributes & 3) == 3 ? "int"
                               : (e->endpoint.bmAttributes & 3) == 1 ? "iso"
                                                                     : "ctl";
            int w = std::snprintf(eps + at, sizeof(eps) - at, " %02x(%s %u)",
                                  (unsigned)e->endpoint.bEndpointAddress, kind,
                                  (unsigned)(e->endpoint.wMaxPacketSize & 0x7ff));
            if (w < 0 || (size_t)w >= sizeof(eps) - at) break;
            at += (size_t)w;
          }
          cpLog("    if %u alt %u: %02x/%02x/%02x %s \"%s\"%s",
                (unsigned)i->bInterfaceNumber, (unsigned)i->bAlternateSetting,
                (unsigned)i->bInterfaceClass, (unsigned)i->bInterfaceSubClass,
                (unsigned)i->bInterfaceProtocol,
                ifaceName(i->bInterfaceClass, i->bInterfaceSubClass,
                          i->bInterfaceProtocol),
                text(dev, i->iInterface), eps);
        }
      }
    }
  }

  bool findCarplay(struct usbd_device *dev, CarplayInfo *out) {
    CarplayInfo best{};
    for (unsigned cfg = 1; cfg <= kMaxConfigs; ++cfg) {
      struct usbd_desc_node *cn = nullptr;
      if (usbd_configuration_descriptor(dev, (uint8_t)cfg, &cn) == nullptr)
        continue;
      unsigned mux = 99, ctrl = 99, data = 99;
      for (unsigned ifc = 0; ifc < kMaxInterfaces; ++ifc) {
        struct usbd_desc_node *in = nullptr;
        usbd_interface_descriptor_t *i = usbd_interface_descriptor(
            dev, (uint8_t)cfg, (uint8_t)ifc, 0, &in);
        if (i == nullptr) continue;
        if (i->bInterfaceClass == 0xff && i->bInterfaceSubClass == 0xfe &&
            i->bInterfaceProtocol == 0x02)
          mux = ifc;
        if (i->bInterfaceClass == 0x02 && i->bInterfaceSubClass == 0x0d &&
            ctrl == 99)
          ctrl = ifc;
        if (i->bInterfaceClass == 0x0a && ctrl != 99 && data == 99 &&
            ifc == ctrl + 1)
          data = ifc;
      }
      if (mux != 99 && ctrl != 99 && data != 99) {
        cpLog("found mux+NCM config %u (mux=%u ctrl=%u data=%u)", cfg, mux,
              ctrl, data);
        best.found = true;
        best.cfg = cfg;
        best.mux = mux;
        best.ncmCtrl = ctrl;
        best.ncmData = data;
      }
    }
    if (out != nullptr) *out = best;
    return best.found;
  }

  int controlRequest(struct usbd_device *dev, bool in, uint8_t request,
                     uint8_t rtype, uint16_t value, uint16_t index,
                     uint8_t *data, unsigned len) {
    struct usbd_desc_node *node = nullptr;
    usbd_descriptors_t *d =
        usbd_parse_descriptors(dev, 0, USB_DESC_DEVICE, 0, &node);
    struct usbd_pipe *pipe = nullptr;
    struct usbd_urb *urb = usbd_alloc_urb(nullptr);
    uint8_t *buf = static_cast<uint8_t *>(usbd_alloc(len ? len : 1));
    if (d == nullptr || urb == nullptr || buf == nullptr ||
        usbd_open_pipe(dev, d, &pipe) != EOK) {
      if (urb != nullptr) usbd_free_urb(urb);
      if (buf != nullptr) usbd_free(buf);
      if (pipe != nullptr) usbd_close_pipe(pipe);
      return -1;
    }
    if (buf != nullptr) std::memset(buf, 0, len ? len : 1);
    if (!in && len > 0 && data != nullptr) std::memcpy(buf, data, len);
    int rc = usbd_setup_vendor(
        urb, in ? (URB_DIR_IN | URB_SHORT_XFER_OK)
                : (URB_DIR_OUT | URB_SHORT_XFER_OK),
        request, rtype, value, index, buf, len);
    uint32_t st = 0, actual = 0;
    if (rc == EOK) {
      rc = usbd_io(urb, pipe, nullptr, nullptr, 1000);
      usbd_urb_status(urb, &st, &actual);
    }
    if (rc == EOK && in && data != nullptr && actual <= len) {
      std::memcpy(data, buf, actual);
    }
    int result = (rc == EOK) ? (int)actual : -1;
    if (rc != EOK) {
      cpLog("control req 0x%02x rtype=0x%02x failed rc=%d st=0x%08x", request,
            rtype, rc, (unsigned)st);
    }
    usbd_close_pipe(pipe);
    usbd_free_urb(urb);
    usbd_free(buf);
    return result;
  }

  int carplayRequest(struct usbd_device *dev) {
    uint8_t b = 0;
    int rc = controlRequest(dev, true, 0x52, 0xc0, 0, 4, &b, 1);
    cpLog("vendor 0xc0/0x52 value=0 index=4 len=1 -> rc=%d byte=0x%02x", rc,
          (unsigned)b);
    return rc;
  }

  bool readMac(struct usbd_device *dev, const CarplayInfo &info,
               uint8_t mac[6]) {
    struct usbd_desc_node *ifcNode = nullptr;
    if (usbd_interface_descriptor(dev, (uint8_t)info.cfg,
                                  (uint8_t)info.ncmCtrl, 0,
                                  &ifcNode) == nullptr)
      return false;
    for (int k = 0;; ++k) {
      struct usbd_desc_node *node = nullptr;
      usbd_descriptors_t *d =
          usbd_parse_descriptors(dev, ifcNode, 0x24, k, &node);
      if (d == nullptr) break;
      const uint8_t *b = reinterpret_cast<const uint8_t *>(d);
      if (b[0] < 4 || b[2] != 0x0f || b[3] == 0) continue;
      char *s = usbd_string(dev, b[3], 0);
      if (s == nullptr || std::strlen(s) < 12) continue;
      cpLog("NCM iMACAddress string: %s", s);
      for (int i = 0; i < 6; ++i) {
        unsigned v = 0;
        if (std::sscanf(s + 2 * i, "%2x", &v) != 1) return false;
        mac[i] = (uint8_t)v;
      }
      return true;
    }
    cpLog("no CDC Ethernet iMACAddress descriptor found");
    return false;
  }

  bool openBulkPair(struct usbd_device *dev, const CarplayInfo &info,
                    unsigned ifc, unsigned alt, BulkPipe &inPipe,
                    BulkPipe &outPipe, unsigned size) {
    struct usbd_desc_node *inNode = nullptr;
    if (usbd_interface_descriptor(dev, (uint8_t)info.cfg, (uint8_t)ifc,
                                  (uint8_t)alt, &inNode) == nullptr) {
      cpLog("interface %u alt %u descriptor missing", ifc, alt);
      return false;
    }
    usbd_descriptors_t *bin = nullptr, *bout = nullptr;
    for (int k = 0;; ++k) {
      struct usbd_desc_node *en = nullptr;
      usbd_descriptors_t *e =
          usbd_parse_descriptors(dev, inNode, USB_DESC_ENDPOINT, k, &en);
      if (e == nullptr) break;
      if ((e->endpoint.bmAttributes & 3) != 2) continue;
      if (e->endpoint.bEndpointAddress & 0x80)
        bin = e;
      else
        bout = e;
    }
    if (bin == nullptr || bout == nullptr) {
      cpLog("interface %u alt %u has no bulk IN/OUT pair", ifc, alt);
      return false;
    }
    BulkPipe *pipes[2] = {&inPipe, &outPipe};
    usbd_descriptors_t *eps[2] = {bin, bout};
    for (int i = 0; i < 2; ++i) {
      BulkPipe &p = *pipes[i];
      p.in = (i == 0);
      p.ep = eps[i]->endpoint.bEndpointAddress;
      p.packet = eps[i]->endpoint.wMaxPacketSize & 0x7ff;
      p.size = size;
      p.buf = static_cast<uint8_t *>(usbd_alloc(size));
      p.urb = usbd_alloc_urb(nullptr);
      int rc = usbd_open_pipe(dev, eps[i], &p.pipe);
      if (rc != EOK || p.buf == nullptr || p.urb == nullptr) {
        cpLog("open bulk ep=%02x failed rc=%d", (unsigned)p.ep, rc);
        return false;
      }
      cpLog("opened %s ep=%02x packet=%u size=%u", p.in ? "IN" : "OUT",
            (unsigned)p.ep, p.packet, p.size);
    }
    return true;
  }

  bool openNcmControlInterrupt(struct usbd_device *dev,
                               const CarplayInfo &info, BulkPipe &intPipe) {
    struct usbd_desc_node *inNode = nullptr;
    if (usbd_interface_descriptor(dev, (uint8_t)info.cfg,
                                  (uint8_t)info.ncmCtrl, 0,
                                  &inNode) == nullptr)
      return false;
    usbd_descriptors_t *e = nullptr;
    for (int k = 0;; ++k) {
      struct usbd_desc_node *en = nullptr;
      e = usbd_parse_descriptors(dev, inNode, USB_DESC_ENDPOINT, k, &en);
      if (e == nullptr) break;
      if ((e->endpoint.bmAttributes & 3) == 3 &&
          (e->endpoint.bEndpointAddress & 0x80))
        break;
    }
    if (e == nullptr) {
      cpLog("NCM control interrupt endpoint not present");
      return false;
    }
    intPipe.in = true;
    intPipe.interrupt = true;
    intPipe.ep = e->endpoint.bEndpointAddress;
    intPipe.packet = e->endpoint.wMaxPacketSize & 0x7ff;
    intPipe.size = 64;
    intPipe.buf = static_cast<uint8_t *>(usbd_alloc(64));
    intPipe.urb = usbd_alloc_urb(nullptr);
    int rc = usbd_open_pipe(dev, e, &intPipe.pipe);
    if (rc != EOK || intPipe.buf == nullptr || intPipe.urb == nullptr) {
      cpLog("open NCM interrupt ep=%02x failed rc=%d",
            (unsigned)intPipe.ep, rc);
      return false;
    }
    cpLog("opened NCM notifications ep=%02x packet=%u",
          (unsigned)intPipe.ep, intPipe.packet);
    return true;
  }

  bool setupNcmInterfaces(const CarplayInfo &info) {
    usbd_device_instance_t used{};
    struct usbd_device *mux =
        attachAny(0, info.cfg, info.mux, &used);
    if (mux == nullptr) {
      cpLog("multiplexor interface %u not attachable", info.mux);
      return false;
    }
    BulkPipe muxIn, muxOut;
    if (!openBulkPair(mux, info, info.mux, 0, muxIn, muxOut, 16384)) {
      return false;
    }
    cpLog("mux pipes open (bulk transfers left to Phase 2)");

    struct usbd_device *ncmCtrl =
        attachAny(0, info.cfg, info.ncmCtrl, &used);
    if (ncmCtrl == nullptr) {
      cpLog("NCM control interface %u not attachable", info.ncmCtrl);
      return false;
    }
    BulkPipe ncmInt;
    openNcmControlInterrupt(ncmCtrl, info, ncmInt);

    struct usbd_device *ncmData =
        attachAny(0, info.cfg, info.ncmData, &used);
    if (ncmData == nullptr) {
      cpLog("NCM data interface %u not attachable", info.ncmData);
      return false;
    }
    int rc = usbd_select_interface(ncmData, (uint8_t)info.ncmData, 1);
    cpLog("select NCM data interface %u alt 1: rc=%d (%s)", info.ncmData, rc,
          rc == EOK ? "OK" : std::strerror(rc));
    if (rc != EOK) return false;

    uint8_t mac[6] = {0, 0, 0, 0, 0, 0};
    bool haveMac = readMac(mux, info, mac);
    cpLog("NCM MAC %02x:%02x:%02x:%02x:%02x:%02x%s",
          (unsigned)mac[0], (unsigned)mac[1], (unsigned)mac[2],
          (unsigned)mac[3], (unsigned)mac[4], (unsigned)mac[5],
          haveMac ? "" : " (not read; local MAC fallback)");

    uint8_t params[28];
    std::memset(params, 0, sizeof(params));
    int n = controlRequest(ncmCtrl, true, 0x80, 0xa1, 0,
                           (uint16_t)info.ncmCtrl, params,
                           (unsigned)sizeof(params));
    unsigned ntbIn = kNcmDefaultIn;
    unsigned formats = 0;
    if (n >= 28) {
      formats = get16le(params + 2);
      unsigned inMax = get32le(params + 4);
      cpLog("NCM params formats=0x%04x in_max=%u out_max=%u align=%u",
            formats, inMax, get32le(params + 16), (unsigned)get16le(params + 12));
      if (inMax != 0 && inMax < ntbIn) ntbIn = inMax;
    } else {
      cpLog("GET_NTB_PARAMETERS returned %d bytes", n);
    }
    if (n >= 28 && (formats & 2)) {
      int r = controlRequest(ncmCtrl, false, 0x84, 0x21, 0,
                             (uint16_t)info.ncmCtrl, nullptr, 0);
      cpLog("SET_NTB_FORMAT(0) (16-bit): rc=%d", r);
    }
    uint8_t v[4];
    put32le(v, ntbIn);
    int r = controlRequest(ncmCtrl, false, 0x86, 0x21, 0,
                           (uint16_t)info.ncmCtrl, v, 4);
    cpLog("SET_NTB_INPUT_SIZE(%u): rc=%d", ntbIn, r);

    BulkPipe ncmIn, ncmOut;
    if (!openBulkPair(ncmData, info, info.ncmData, 1, ncmIn, ncmOut,
                      ntbIn + 2048)) {
      return false;
    }
    unsigned readSize = ncmIn.size;
    if (ncmIn.packet != 0 && ncmIn.packet < 512 &&
        readSize > kFullSpeedReadLimit)
      readSize = kFullSpeedReadLimit;
    cpLog("NCM pipes open; read cap=%u%s", readSize,
          readSize != ncmIn.size ? " (full-speed workaround)" : "");

    if (opts_.ncmSeconds > 0) {
      cpLog("NCM bulk read smoke for %u s (no traffic injection)", opts_.ncmSeconds);
      long long end = monoMs() + (long long)opts_.ncmSeconds * 1000;
      unsigned reads = 0, bytes = 0, timeouts = 0;
      while (monoMs() < end) {
        if (!ncmIn.start(nullptr, readSize, 1000)) {
          cpLog("NCM read submit failed");
          break;
        }
        uint32_t st = 0, len = 0;
        bool timedOut = false;
        bool done = ncmIn.finish(1500, &st, &len, &timedOut);
        if (!done) {
          cpLog("NCM read wait failed");
          break;
        }
        if (timedOut || (st & USBD_STATUS_TIMEOUT)) {
          ++timeouts;
          continue;
        }
        if (len > 0) {
          ++reads;
          bytes += len;
          if (reads == 1) {
            cpLog("NCM first read: %u bytes status=0x%08x", len, (unsigned)st);
          }
        }
      }
      cpLog("NCM smoke: reads=%u bytes=%u timeouts=%u", reads, bytes,
            timeouts);
    }
    return true;
  }

  UsbProbeOptions opts_;
  std::mutex m_;
  std::mutex devLock_;
  std::vector<Inst> inst_;
  std::vector<struct usbd_device *> attached_;
  struct usbd_connection *conn_ = nullptr;
  long long changedMs_ = 0;
};

UsbProbe *UsbProbe::g_active = nullptr;

}  // namespace

int runUsbProbe(const UsbProbeOptions &opts) {
  UsbProbe probe(opts);
  return probe.run();
}

}  // namespace carplay
}  // namespace openentune
