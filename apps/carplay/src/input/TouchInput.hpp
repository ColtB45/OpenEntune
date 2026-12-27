/* cp-app: platform touch/focus events -> AirPlay touch HID reports.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

namespace openentune {
namespace carplay {

class PlatformBridge;

class TouchInput {
 public:
  explicit TouchInput(PlatformBridge &platform);
  ~TouchInput();

  TouchInput(const TouchInput &) = delete;
  TouchInput &operator=(const TouchInput &) = delete;

  void bind();
  void unbind();
  void onTouch(int x, int y, int action);
  void onFocus(bool projected);

 private:
  PlatformBridge &platform_;
  bool touching_ = false;
};

}  // namespace carplay
}  // namespace openentune
