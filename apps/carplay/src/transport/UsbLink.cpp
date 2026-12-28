/* cp-app: persistent wired CarPlay USB/NCM transport.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "transport/UsbLink.hpp"

#include <cstdio>
#include <cstring>

#include "core/Compat.h"
#include "net/Net.h"
#include "util/Log.hpp"

namespace openentune {
namespace carplay {

UsbLink::~UsbLink() { close(); }

bool UsbLink::open(unsigned waitSeconds) {
  close();
  closing_.store(false);
  std::memset(&usb_, 0, sizeof(usb_));
  lastOpenResult_ = usb_open(&usb_, waitSeconds);
  if (lastOpenResult_ != 0) {
    cpLog("usb: could not start wired CarPlay transport (result %d)",
          lastOpenResult_);
    usb_close(&usb_);
    std::memset(&usb_, 0, sizeof(usb_));
    return false;
  }
  opened_.store(true);
  cpLog("usb: CarPlay link ready: mux if=%u out_packet=%u, NCM if=%u/%u, MAC %s",
        usb_.mux_ifc, usb_.mux_out.packet, usb_.ncm_ctrl, usb_.ncm_data,
        macString().c_str());
  return true;
}

bool UsbLink::startNcm() {
  if (!opened_.load()) return false;
  if (net_init() != 0) {
    cpLog("ncm: net_init failed");
    return false;
  }
  if (ncm_start(usb_.mac, usb_.ncm_out.packet, &UsbLink::ncmSendThunk, this) !=
      0) {
    cpLog("ncm: start failed");
    return false;
  }
  rxBuf_.resize(65536 + 2048);
  ncmRx_ = std::thread([this]() { ncmReceiveLoop(); });
  return true;
}

void UsbLink::close() {
  closing_.store(true);
  if (ncmRx_.joinable()) ncmRx_.join();
  if (opened_.load() || usb_.conn != nullptr) {
    usb_close(&usb_);
    std::memset(&usb_, 0, sizeof(usb_));
  }
  opened_.store(false);
}

mux_io UsbLink::muxIo() {
  mux_io io{};
  io.ctx = this;
  io.out_packet = usb_.mux_out.packet;
  io.xfer = &UsbLink::muxXferThunk;
  io.gone = &UsbLink::goneThunk;
  return io;
}

bool UsbLink::gone() const { return usb_gone() != 0; }

std::string UsbLink::macString() const {
  char b[24];
  std::snprintf(b, sizeof(b), "%02x:%02x:%02x:%02x:%02x:%02x",
                usb_.mac[0], usb_.mac[1], usb_.mac[2], usb_.mac[3],
                usb_.mac[4], usb_.mac[5]);
  return b;
}

int UsbLink::muxXferThunk(void *ctx, int out, void *data, unsigned n,
                          unsigned ms, unsigned *actual) {
  return static_cast<UsbLink *>(ctx)->muxXfer(out, data, n, ms, actual);
}

int UsbLink::goneThunk(void *ctx) {
  return static_cast<UsbLink *>(ctx)->gone() ? 1 : 0;
}

int UsbLink::muxXfer(int out, void *data, unsigned n, unsigned ms,
                     unsigned *actual) {
  return usb_xfer(out ? &usb_.mux_out : &usb_.mux_in, data, n, ms, actual);
}

int UsbLink::ncmSendThunk(void *ctx, const unsigned char *block, unsigned n) {
  return static_cast<UsbLink *>(ctx)->ncmSend(block, n);
}

int UsbLink::ncmSend(const unsigned char *block, unsigned n) {
  unsigned actual = 0;
  const int rc = usb_xfer(&usb_.ncm_out, const_cast<unsigned char *>(block), n,
                          1000, &actual);
  if (rc != 0 || actual != n) {
    cpLog("ncm: send of %u bytes failed: rc=%d status=0x%08x sent=%u", n, rc,
          usb_.ncm_out.status, actual);
    return -1;
  }
  return 0;
}

void UsbLink::ncmReceiveLoop() {
  unsigned long long reads = 0, empty = 0, bytes = 0;
  unsigned lastStatus = 0, logged = 0;
  long long nextStats = ms_now() + 10000;
  cpLog("ncm: receive thread started (read size %u)", usb_.ntb_in + 2048);
  while (!closing_.load() && !g_stop && !usb_gone()) {
    unsigned actual = 0;
    const int rc = usb_xfer(&usb_.ncm_in, rxBuf_.data(), usb_.ntb_in + 2048,
                            1000, &actual);
    if (actual > 0) {
      if (reads == 0)
        cpLog("ncm: first transfer in (%u bytes)", actual);
      ++reads;
      bytes += actual;
      ncm_input(rxBuf_.data(), actual);
    } else {
      ++empty;
      if (usb_.ncm_in.status != lastStatus && logged < 8) {
        ++logged;
        cpLog("ncm: read ended without data: rc=%d status=0x%08x", rc,
              usb_.ncm_in.status);
      }
      lastStatus = usb_.ncm_in.status;
      if (rc != 0 && rc != ETIMEDOUT) sleep_ms(100);
    }
    if (ms_now() >= nextStats) {
      unsigned long long fin = 0, fout = 0;
      nextStats = ms_now() + 10000;
      ncm_counts(&fin, &fout);
      cpLog("ncm: %llu transfers in (%llu bytes), %llu empty, frames %llu in / %llu out",
            reads, bytes, empty, fin, fout);
    }
  }
  cpLog("ncm: receive thread stopped (reads=%llu bytes=%llu empty=%llu)", reads,
        bytes, empty);
}

}  // namespace carplay
}  // namespace openentune
