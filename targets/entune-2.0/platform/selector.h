#pragma once

#include <mutex>
#include <string>

namespace openentune {

// Lightweight fullscreen app selector shown on double-APPS.  Drawn directly
// into a QNX Screen overlay above projection (z-order 3000000) using a small
// embedded 5x7 uppercase font.  Touch input is routed here by the daemon
// while the menu is open; selecting Android Auto closes the menu, selecting
// Touch Diagnostic asks the daemon to launch the diagnostic overlay, and the
// fourth row toggles the platform parked-mode setting.
class SelectorOverlay {
 public:
  SelectorOverlay();
  ~SelectorOverlay();
  SelectorOverlay(const SelectorOverlay &) = delete;
  SelectorOverlay &operator=(const SelectorOverlay &) = delete;

  bool isVisible() const { return visible_; }
  void show(const std::string &status, bool parkedMode);
  void hide();

  // action: 0 down, 1 up, 2 move.  Returns selected row on a completed tap:
  //   0 = Android Auto, 1 = CarPlay, 2 = Touch Diagnostic,
  //   3 = toggle parked mode, -1 = none.
  int handleTouch(int x, int y, int action);

 private:
  bool ensureWindow();
  void draw(const std::string &status);
  void drawText(int x, int y, const char *text, int scale, uint32_t color);

  void *context_ = nullptr;
  void *window_ = nullptr;
  void *buffers_[2] = {nullptr, nullptr};
  uint8_t *pointers_[2] = {nullptr, nullptr};
  int strides_[2] = {0, 0};
  int bufferCount_ = 0;
  int bufferIndex_ = 0;
  bool visible_ = false;
  bool parkedMode_ = false;
  int pressedRow_ = -1;
  char status_[128] = {0};
  std::mutex mutex_;
};

}  // namespace openentune
