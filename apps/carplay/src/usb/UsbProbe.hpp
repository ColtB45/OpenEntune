/* cp-app: Phase 1 wired CarPlay USB/NCM probe using raw QNX usbdi.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <string>

namespace openentune {
namespace carplay {

struct UsbProbeOptions {
  unsigned waitSeconds = 60;
  bool requestCarplay = false;
  bool setupNcm = false;
  unsigned ncmSeconds = 3;
  std::string outDir = "/map/carplay-probe";
};

int runUsbProbe(const UsbProbeOptions &opts);

}  // namespace carplay
}  // namespace openentune
