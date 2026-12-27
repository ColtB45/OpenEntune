/* cp-app: Phase 1 MFi authentication-chip probe on /dev/i2c2.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <string>

namespace openentune {
namespace carplay {

struct MfiProbeOptions {
  std::string outDir = "/map/carplay-probe";
  bool doSign = true;
};

int runMfiProbe(const MfiProbeOptions &opts);

}  // namespace carplay
}  // namespace openentune
