#pragma once

#include <chrono>
#include <mutex>
#include <string>

#include "boot_slot_info.h"
#include "oe_font.h"
#include "slot_backup.h"
#include "system_info.h"
#include "system_status.h"

namespace openentune {

// Lightweight fullscreen app selector shown on double-APPS.  Drawn directly
// into a QNX Screen overlay above projection (z-order 3000000).  System Info
// has LIVE STATUS and IDENTITY pages; BOOT SLOT manages the /prog1<->
// /prog2 boot record and passive-slot restore.  Uninstall is intentionally
// absent here because openentuned runs from the persistent payload itself.
class SelectorOverlay {
 public:
  SelectorOverlay();
  ~SelectorOverlay();
  SelectorOverlay(const SelectorOverlay &) = delete;
  SelectorOverlay &operator=(const SelectorOverlay &) = delete;

  bool isVisible() const { return visible_; }
  bool isBusy() const { return busy_; }
  void show(const std::string &status, bool parkedMode);
  void hide();

  // action: 0 down, 1 up, 2 move.  Returns selected row on a completed tap:
  //   0 = Android Auto, 1 = CarPlay, 2 = Touch Diagnostic,
  //   3 = toggle parked mode, 5 = Reboot confirmed, 7 = Terminal,
  //   -1 = none/internal.
  int handleTouch(int x, int y, int action);

  // Periodic work: live status refresh and background maintenance polling.
  void tick();

 private:
  enum Mode {
    ModeMenu = 0,
    ModeSystemInfo,
    ModeRebootConfirm,
    ModeBootManager,
    ModeBootRestoreSelect,
    ModeBootConfirm,
    ModeMaintProgress,
    ModeMaintResult,
    ModeMessage
  };

  bool ensureWindow();
  void present();
  void drawMenu(const char *status);
  void drawSystemInfo();
  void drawInfoStatus();
  void drawInfoIdentity();
  void drawInfoTabs(int stridePx);
  void drawRebootConfirm();
  void drawBootManager();
  void drawRestoreSelect();
  void drawBootConfirm();
  void drawMaintProgress();
  void drawMaintResult();
  void drawMessage();
  void drawText(int x, int y, const char *text, int scale, uint32_t color);
  void drawTextClipped(int x, int y, int scale, int maxWidth,
                       const char *text, uint32_t color);
  void drawLinesCentered(int x, int y, int w, int h, int scale,
                         const char *text, uint32_t color);
  void drawButton(uint32_t *dst, int stridePx, int x, int y, int w, int h,
                  const char *label, int scale, bool pressed,
                  bool enabled = true);
  void drawUsageBar(uint32_t *dst, int stridePx, int x, int y, int w, int h,
                    int pct, uint32_t fill);

  bool resolveHelper();
  bool reloadBootInfo();
  bool usbReady();
  bool backupAvailable(int slot);
  void liveClose();
  void liveEnter();
  bool liveTick();
  void openBootManager();
  void openConfirmBoot(int kind, int slot);
  void openRestoreSelect();
  void startBootAction();
  bool startHelper(const char *cmd, const char *a1, const char *a2);
  void pollMaint();
  void finishMaint(int status);
  void showMessage(const std::string &msg, Mode returnMode);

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

  /* System Info live page */
  int infoPage_ = 0;
  int storagePage_ = 0;
  struct oe_cpu_state cpuState_ {};
  bool cpuOpen_ = false;
  struct oe_cpu_sample cpuSample_ {};
  struct oe_mem_sample memSample_ {};
  struct oe_storage_sample storageSample_ {};
  std::chrono::steady_clock::time_point lastLive_;

  /* Boot slot and maintenance */
  std::string helperPath_;
  struct oe_boot_slot_info bootInfo_ {};
  bool bootLoaded_ = false;
  int restoreSlot_ = 0;
  int confirmKind_ = 0;
  int confirmSlot_ = 0;
  Mode confirmReturn_ = ModeBootManager;
  std::string cfTitle_, cfSub_, cfL1_, cfL2_, cfL3_, cfL4_, cfStart_;
  uint32_t cfAccent_ = 0;
  std::string message_;
  Mode messageReturn_ = ModeMenu;
  int maintPid_ = -1;
  int maintOp_ = 0;
  int maintPct_ = 0;
  bool busy_ = false;
  std::chrono::steady_clock::time_point maintLastPoll_;
  std::string maintMsg_, maintDetail_, maintState_;
  std::string maintResultOp_, maintResultState_, maintResultMsg_,
      maintResultDetail_;
  char savedStatus_[128] = {0};
  bool haveSavedStatus_ = false;
};

}  // namespace openentune
