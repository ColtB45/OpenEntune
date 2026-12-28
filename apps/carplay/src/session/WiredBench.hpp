/* cp-app: headless wired CarPlay transport/protocol bench (no openentuned IPC).
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

namespace openentune {
namespace carplay {

struct WiredBenchOptions {
  unsigned waitSeconds = 30;
  unsigned runSeconds = 90;
};

int runWiredBench(const WiredBenchOptions &opts);

}  // namespace carplay
}  // namespace openentune
