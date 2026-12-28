/* cp-app: platform touch/focus events -> AirPlay touch HID reports.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "input/TouchInput.hpp"

#include "airplay/AirPlay.h"
#include "platform/PlatformBridge.hpp"
#include "util/Log.hpp"

namespace openentune {
namespace carplay {

TouchInput::TouchInput(PlatformBridge &platform) : platform_(platform) {}
TouchInput::~TouchInput() { unbind(); }

void TouchInput::bind() {
  platform_.setTouchCallback(
      [this](int x, int y, int action) { onTouch(x, y, action); });
  platform_.setFocusCallback([this](bool projected) {
    onFocus(projected);
    if (focusHandler_) focusHandler_(projected);
  });
}

void TouchInput::unbind() {
  if (touching_) {
    airplay_touch(0, 0, 0);
    touching_ = false;
  }
}

void TouchInput::onTouch(int x, int y, int action) {
  // Platform action: 0 down, 1 up, 2 move.  AirPlay HID touch report.
  const bool down = action != 1;
  if (action != 2) cpLog("touch: x=%d y=%d action=%d", x, y, action);
  if (down || touching_) airplay_touch(x, y, down ? 1 : 0);
  touching_ = down;
}

void TouchInput::onFocus(bool projected) {
  if (!projected && touching_) {
    airplay_touch(0, 0, 0);
    touching_ = false;
  } else if (projected) {
    // Returning from native focus: ask for a fresh key frame.
    airplay_key_frame();
  }
}

}  // namespace carplay
}  // namespace openentune
