#pragma once

#include <mutex>
#include <string>

#include "system_info.h"

namespace openentune {

// Lightweight fullscreen app selector shown on double-APPS.  Drawn directly
// into a QNX Screen overlay above projection (z-order 3000000) using a small
// embedded 5x7 uppercase font.  Touch input is routed here by the daemon
// while the menu is open; selecting Android Auto closes the menu, selecting
// Touch Diagnostic asks the daemon to launch the diagnostic overlay, the
// fourth row toggles the platform parked-mode setting, System Info opens an
// internal info sub-screen, and Reboot opens a confirmation sub-screen and
// returns row 5 when confirmed.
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
  //   3 = toggle parked mode, 5 = Reboot confirmed, -1 = none/internal.
  int handleTouch(int x, int y, int action);

 private:
  enum Mode { ModeMenu = 0, ModeSystemInfo, ModeRebootConfirm };

  bool ensureWindow();
  void present();
  void drawMenu(const char *status);
  void drawSystemInfo();
  void drawRebootConfirm();
  void drawText(int x, int y, const char *text, int scale, uint32_t color);
  void drawTextClipped(int x, int y, int scale, int maxWidth,
                       const char *text, uint32_t color);
  void drawLinesCentered(int x, int y, int w, int h, int scale,
                         const char *text, uint32_t color);
  void drawButton(uint32_t *dst, int stridePx, int x, int y, int w, int h,
                  const char *label, int scale, bool pressed);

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
  Mode mode_ = ModeMenu;
  struct oe_system_info info_ {};
  bool infoLoaded_ = false;
  char status_[128] = {0};
  std::mutex mutex_;
};

}  // namespace openentune
