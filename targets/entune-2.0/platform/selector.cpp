#include "selector.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include <screen/screen.h>

#include "maintenance_log.h"
#include "platform_log.h"

extern char **environ;

namespace openentune {

namespace {

constexpr int kWidth = 800;
constexpr int kHeight = 480;
constexpr int kStorageRows = 8;

/* Main menu grid: 2 rows x 4 columns.  Slots 0..6 are occupied; slot 7
 * remains reserved. */
constexpr int kGridCols = 4;
constexpr int kGridRows = 2;
constexpr int kGridSlots = 8;
constexpr int kGridX = 20;
constexpr int kGridY = 104;
constexpr int kGridW = 181;
constexpr int kGridH = 164;
constexpr int kGridGapX = 12;
constexpr int kGridGapY = 10;

constexpr const char *kUsbRoot = "/fs/U0";
constexpr const char *kMaintStatus = "/tmp/selector-maint.status";
constexpr const char *kMaintLog = "/tmp/selector-maint.log";

void gridCellRect(int slot, int *x, int *y, int *w, int *h) {
  int col = slot % kGridCols;
  int row = slot / kGridCols;
  *x = kGridX + col * (kGridW + kGridGapX);
  *y = kGridY + row * (kGridH + kGridGapY);
  *w = kGridW;
  *h = kGridH;
}

inline uint32_t bgra(int r, int g, int b) {
  return (uint32_t)b | ((uint32_t)g << 8) | ((uint32_t)r << 16) |
         0xff000000u;
}

void fillRect(uint32_t *dst, int stridePx, int x, int y, int w, int h,
              uint32_t color) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > kWidth) w = kWidth - x;
  if (y + h > kHeight) h = kHeight - y;
  if (w <= 0 || h <= 0) return;
  for (int row = y; row < y + h; ++row) {
    uint32_t *p = dst + row * stridePx + x;
    for (int col = 0; col < w; ++col) p[col] = color;
  }
}

int textWidth(const char *s, int scale) {
  return (int)strlen(s) * OE_FONT_ADVANCE * scale;
}

bool readStatusFile(const char *path, std::string *state, int *pct,
                    std::string *msg, std::string *out) {
  FILE *f = fopen(path, "r");
  char line[512];
  if (!f) return false;
  if (!fgets(line, sizeof(line), f)) {
    fclose(f);
    return false;
  }
  fclose(f);
  {
    char *nl = strpbrk(line, "\r\n");
    if (nl) *nl = '\0';
  }
  char *p1 = strchr(line, '|');
  if (!p1) return false;
  *p1++ = '\0';
  char *p2 = strchr(p1, '|');
  if (!p2) return false;
  *p2++ = '\0';
  char *p3 = strchr(p2, '|');
  if (!p3) return false;
  *p3++ = '\0';
  if (state) *state = line;
  if (pct) *pct = atoi(p1);
  if (msg) *msg = p2;
  if (out) *out = p3;
  return true;
}

}  // namespace

SelectorOverlay::SelectorOverlay() = default;
SelectorOverlay::~SelectorOverlay() {
  liveClose();
  if (window_ != nullptr) {
    screen_destroy_window((screen_window_t)window_);
    window_ = nullptr;
  }
  if (context_ != nullptr) {
    screen_destroy_context((screen_context_t)context_);
    context_ = nullptr;
  }
}

bool SelectorOverlay::ensureWindow() {
  if (window_ != nullptr && bufferCount_ > 0) return true;
  screen_context_t ctx = nullptr;
  if (screen_create_context(&ctx, SCREEN_APPLICATION_CONTEXT) != 0) {
    logf("selector: screen_create_context failed: errno %d", errno);
    return false;
  }
  context_ = ctx;
  int dcount = 0;
  screen_display_t disp = nullptr;
  screen_get_context_property_iv(ctx, SCREEN_PROPERTY_DISPLAY_COUNT, &dcount);
  screen_get_context_property_pv(ctx, SCREEN_PROPERTY_DISPLAYS, (void **)&disp);
  if (disp == nullptr) {
    vlogf("selector: no display found");
    return false;
  }
  screen_window_t win = nullptr;
  if (screen_create_window(&win, ctx) != 0) {
    logf("selector: screen_create_window failed: errno %d", errno);
    return false;
  }
  window_ = win;
  int size[2] = {kWidth, kHeight};
  int pos[2] = {0, 0};
  int fmt = SCREEN_FORMAT_RGBA8888;
  int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
  int zorder = 3000000;
  int vis = 0;
  screen_set_window_property_iv(win, SCREEN_PROPERTY_SIZE, size);
  screen_set_window_property_iv(win, SCREEN_PROPERTY_POSITION, pos);
  screen_set_window_property_iv(win, SCREEN_PROPERTY_FORMAT, &fmt);
  screen_set_window_property_iv(win, SCREEN_PROPERTY_USAGE, &usage);
  screen_set_window_property_iv(win, SCREEN_PROPERTY_ZORDER, &zorder);
  screen_set_window_property_pv(win, SCREEN_PROPERTY_DISPLAY, (void **)&disp);
  if (screen_create_window_buffers(win, 2) != 0) {
    logf("selector: screen_create_window_buffers failed: errno %d", errno);
    return false;
  }
  screen_buffer_t bufs[2] = {nullptr, nullptr};
  screen_get_window_property_pv(win, SCREEN_PROPERTY_RENDER_BUFFERS,
                                (void **)bufs);
  bufferCount_ = 0;
  for (int i = 0; i < 2; ++i) {
    if (bufs[i] == nullptr) continue;
    void *ptr = nullptr;
    int stride = 0;
    if (screen_get_buffer_property_pv(bufs[i], SCREEN_PROPERTY_POINTER,
                                       &ptr) != 0 ||
        screen_get_buffer_property_iv(bufs[i], SCREEN_PROPERTY_STRIDE,
                                       &stride) != 0 ||
        ptr == nullptr || stride <= 0) {
      continue;
    }
    buffers_[bufferCount_] = bufs[i];
    pointers_[bufferCount_] = (uint8_t *)ptr;
    strides_[bufferCount_] = stride;
    ++bufferCount_;
  }
  screen_set_window_property_iv(win, SCREEN_PROPERTY_VISIBLE, &vis);
  return bufferCount_ > 0;
}

void SelectorOverlay::present() {
  int rect[4] = {0, 0, kWidth, kHeight};
  if (screen_post_window((screen_window_t)window_, buffers_[bufferIndex_], 1,
                         rect, 0) != 0) {
    logf("selector: screen_post_window failed: errno %d", errno);
  } else {
    bufferIndex_ = (bufferIndex_ + 1) % bufferCount_;
  }
}

void SelectorOverlay::drawText(int x, int y, const char *text, int scale,
                               uint32_t color) {
  if (bufferCount_ == 0) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;
  int cx = x;
  for (const char *p = text; *p != '\0'; ++p) {
    const unsigned char *g = oe_font_glyph(*p, 1);
    for (int col = 0; col < 5; ++col) {
      uint8_t bits = g[col];
      for (int row = 0; row < OE_FONT_HEIGHT; ++row) {
        if ((bits >> row) & 1) {
          for (int sy = 0; sy < scale; ++sy) {
            uint32_t *d = dst + (y + row * scale + sy) * stridePx + cx +
                          col * scale;
            for (int sx = 0; sx < scale; ++sx) d[sx] = color;
          }
        }
      }
    }
    cx += OE_FONT_ADVANCE * scale;
  }
}

void SelectorOverlay::drawTextClipped(int x, int y, int scale, int maxWidth,
                                      const char *text, uint32_t color) {
  char buf[256];
  int maxChars = maxWidth / (OE_FONT_ADVANCE * scale);
  if (maxChars < 1) return;
  int n = (int)strlen(text);
  if (n > maxChars) n = maxChars;
  if (n > (int)sizeof(buf) - 1) n = (int)sizeof(buf) - 1;
  memcpy(buf, text, (size_t)n);
  buf[n] = '\0';
  drawText(x, y, buf, scale, color);
}

void SelectorOverlay::drawLinesCentered(int x, int y, int w, int h, int scale,
                                        const char *text, uint32_t color) {
  char copy[256];
  char *lines[8];
  int n = 0;
  char *p = copy;
  size_t len = strlen(text);
  if (len >= sizeof(copy)) len = sizeof(copy) - 1;
  memcpy(copy, text, len);
  copy[len] = '\0';
  while (*p && n < 8) {
    char *nl = strchr(p, '\n');
    lines[n++] = p;
    if (nl) {
      *nl = '\0';
      p = nl + 1;
    } else {
      break;
    }
  }
  if (n == 0) return;
  int lineHeight = 8 * scale;
  int total = n * lineHeight - scale;
  int ty = y + (h - total) / 2;
  for (int i = 0; i < n; ++i) {
    int tw = textWidth(lines[i], scale);
    drawText(x + (w - tw) / 2, ty, lines[i], scale, color);
    ty += lineHeight;
  }
}

void SelectorOverlay::drawButton(uint32_t *dst, int stridePx, int x, int y,
                                 int w, int h, const char *label, int scale,
                                 bool pressed, bool enabled) {
  uint32_t bg, edge, fg;
  if (!enabled) {
    bg = bgra(24, 29, 36);
    edge = bgra(44, 52, 62);
    fg = bgra(100, 110, 122);
  } else {
    bg = pressed ? bgra(44, 112, 162) : bgra(30, 58, 88);
    edge = pressed ? bgra(120, 185, 230) : bgra(70, 115, 155);
    fg = bgra(245, 250, 255);
  }
  fillRect(dst, stridePx, x, y, w, h, edge);
  fillRect(dst, stridePx, x + 2, y + 2, w - 4, h - 4, bg);
  int tw = textWidth(label, scale);
  drawText(x + (w - tw) / 2, y + (h - 7 * scale) / 2, label, scale, fg);
}

void SelectorOverlay::drawUsageBar(uint32_t *dst, int stridePx, int x, int y,
                                   int w, int h, int pct, uint32_t fill) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  fillRect(dst, stridePx, x, y, w, h, bgra(42, 55, 72));
  fillRect(dst, stridePx, x + 2, y + 2, w - 4, h - 4, bgra(18, 28, 40));
  if (pct > 0)
    fillRect(dst, stridePx, x + 2, y + 2, ((w - 4) * pct) / 100, h - 4,
             fill);
}

void SelectorOverlay::drawMenu(const char *status) {
  if (!ensureWindow()) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;

  fillRect(dst, stridePx, 0, 0, kWidth, kHeight, bgra(10, 14, 20));
  fillRect(dst, stridePx, 0, 0, kWidth, 86, bgra(24, 92, 150));
  drawText(36, 22, "OPENENTUNE", 3, bgra(245, 248, 255));
  drawText(36, 86, status, 2, bgra(160, 200, 230));

  for (int slot = 0; slot < kGridSlots; ++slot) {
    int x, y, w, h;
    gridCellRect(slot, &x, &y, &w, &h);
    if (slot >= 7) {
      fillRect(dst, stridePx, x, y, w, h, bgra(29, 37, 48));
      fillRect(dst, stridePx, x + 2, y + 2, w - 4, h - 4,
               bgra(13, 18, 25));
      continue;
    }
    uint32_t bg = bgra(30, 54, 80);
    uint32_t edge = bgra(68, 112, 155);
    uint32_t fg = bgra(240, 245, 255);
    if (slot == 3) {
      bg = parkedMode_ ? bgra(32, 96, 72) : bg;
      edge = parkedMode_ ? bgra(70, 150, 112) : edge;
      fg = parkedMode_ ? bgra(240, 255, 245) : bgra(220, 230, 240);
    } else if (slot == 5) {
      bg = bgra(56, 25, 25);
      edge = bgra(138, 60, 60);
      fg = bgra(255, 238, 232);
    }
    fillRect(dst, stridePx, x, y, w, h, edge);
    fillRect(dst, stridePx, x + 2, y + 2, w - 4, h - 4, bg);
    const char *label;
    if (slot == 0) {
      label = "ANDROID\nAUTO";
    } else if (slot == 1) {
      label = "CARPLAY";
    } else if (slot == 2) {
      label = "TOUCH\nDIAGNOSTIC";
    } else if (slot == 3) {
      label = parkedMode_ ? "PARKED\nMODE: ON" : "PARKED\nMODE: OFF";
    } else if (slot == 4) {
      label = "SYSTEM\nINFO";
    } else if (slot == 5) {
      label = "REBOOT\nUNIT";
    } else {
      label = "BOOT\nSLOT";
    }
    drawLinesCentered(x + 8, y + 8, w - 16, h - 16, 2, label, fg);
  }
  drawText(36, 452, "DOUBLE APPS OR HOME CLOSES MENU", 2,
           bgra(150, 165, 180));

  present();
}

void SelectorOverlay::drawInfoTabs(int stridePx) {
  uint32_t *dst = (uint32_t *)pointers_[bufferIndex_];
  drawButton(dst, stridePx, 24, 392, 176, 52, "BACK", 2,
             pressedRow_ == 500);
  drawButton(dst, stridePx, 212, 392, 266, 52, "STATUS", 2,
             pressedRow_ == 501);
  drawButton(dst, stridePx, 490, 392, 286, 52, "IDENTITY", 2,
             pressedRow_ == 502);
}

void SelectorOverlay::drawInfoStatus() {
  if (!ensureWindow()) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;
  char buf[160], used[24], total[24], freeb[24];
  int pct = 0;

  fillRect(dst, stridePx, 0, 0, kWidth, kHeight, bgra(10, 14, 20));
  fillRect(dst, stridePx, 0, 0, kWidth, 86, bgra(24, 92, 150));
  drawText(36, 16, "SYSTEM INFO", 3, bgra(245, 248, 255));
  drawText(36, 58, "LIVE SYSTEM STATUS", 2, bgra(190, 220, 240));

  int xleft = 28, barx = 150, barw = 218, y = 108;
  for (int i = 0; i < 2; ++i) {
    if (cpuSample_.valid && i < cpuSample_.ncpu && cpuSample_.core[i] >= 0) {
      pct = cpuSample_.core[i];
      snprintf(buf, sizeof(buf), "CPU%d %d%%", i, pct);
    } else {
      pct = 0;
      snprintf(buf, sizeof(buf), "CPU%d --", i);
    }
    drawText(xleft, y, buf, 2, bgra(230, 239, 250));
    drawUsageBar(dst, stridePx, barx, y + 1, barw, 14, pct, bgra(54, 158, 104));
    y += 25;
    if (cpuSample_.ncpu <= 1) break;
  }
  if (cpuSample_.valid) {
    pct = cpuSample_.overall;
    snprintf(buf, sizeof(buf), "OVERALL %d%%", pct);
  } else {
    pct = 0;
    snprintf(buf, sizeof(buf), "OVERALL --");
  }
  drawText(xleft, y + 2, buf, 2, bgra(210, 228, 247));
  drawUsageBar(dst, stridePx, barx, y + 3, barw, 14, pct, bgra(64, 128, 196));

  y = 194;
  if (memSample_.valid) {
    oe_format_size(memSample_.used_bytes, used, sizeof(used));
    oe_format_size(memSample_.total_bytes, total, sizeof(total));
    oe_format_size(memSample_.free_bytes, freeb, sizeof(freeb));
    pct = memSample_.total_bytes
              ? (int)((memSample_.used_bytes * 100ULL) /
                      memSample_.total_bytes)
              : 0;
    snprintf(buf, sizeof(buf), "MEM %s/%s", used, total);
    drawTextClipped(xleft, y, 2, 330, buf, bgra(230, 239, 250));
    drawUsageBar(dst, stridePx, barx, y + 22, barw, 14, pct,
                 bgra(164, 126, 48));
    snprintf(buf, sizeof(buf), "FREE %s", freeb);
    drawText(xleft, y + 42, buf, 2, bgra(178, 208, 235));
  } else {
    drawText(xleft, y, "MEM UNAVAILABLE", 2, bgra(190, 200, 214));
  }

  y = 276;
  if (bootLoaded_ && bootInfo_.active_known) {
    snprintf(buf, sizeof(buf), "ACTIVE SLOT: %s", bootInfo_.active);
    drawText(xleft, y, buf, 2, bgra(230, 239, 250));
    snprintf(buf, sizeof(buf), "NEXT SLOT: %s",
             bootInfo_.next_known ? bootInfo_.next : "UNKNOWN");
    drawText(xleft, y + 24, buf, 2, bgra(178, 208, 235));
    snprintf(buf, sizeof(buf), "COUNTER: %u", bootInfo_.counter);
    drawText(xleft, y + 48, buf, 2, bgra(178, 208, 235));
  } else {
    drawText(xleft, y, "ACTIVE SLOT: UNKNOWN", 2, bgra(230, 190, 120));
    drawText(xleft, y + 24, "NEXT SLOT: UNKNOWN", 2, bgra(178, 208, 235));
  }

  drawText(384, 106, "STORAGE USED/FREE", 2, bgra(190, 220, 240));
  if (storageSample_.count > kStorageRows) {
    drawButton(dst, stridePx, 708, 102, 30, 24, "<", 2, pressedRow_ == 503);
    drawButton(dst, stridePx, 742, 102, 30, 24, ">", 2, pressedRow_ == 504);
  }
  if (storageSample_.count <= 0) {
    drawText(384, 136, "UNAVAILABLE", 2, bgra(190, 200, 214));
  } else {
    int start = storagePage_ * kStorageRows;
    y = 136;
    for (int row = 0; row < kStorageRows; ++row) {
      int i = start + row;
      if (i >= storageSample_.count) break;
      struct oe_storage_entry *e = &storageSample_.entries[i];
      char us[24], fs[24];
      oe_format_size(e->used_bytes, us, sizeof(us));
      oe_format_size(e->free_bytes, fs, sizeof(fs));
      snprintf(buf, sizeof(buf), "%s %s/%s", e->label, us, fs);
      if (strlen(buf) > 31) buf[31] = '\0';
      drawText(384, y, buf, 2, bgra(220, 233, 248));
      y += 22;
    }
  }
  drawInfoTabs(stridePx);
  present();
}

void SelectorOverlay::drawInfoIdentity() {
  if (!ensureWindow()) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;
  char lines[10][256];

  snprintf(lines[0], sizeof(lines[0]), "DIST: %s", info_.dist);
  snprintf(lines[1], sizeof(lines[1]), "PART: %s", info_.part);
  snprintf(lines[2], sizeof(lines[2]), "MODEL: %s", info_.model);
  snprintf(lines[3], sizeof(lines[3]), "PLATFORM: %s", info_.platform);
  snprintf(lines[4], sizeof(lines[4]), "VEHICLE: %s", info_.vehicle);
  snprintf(lines[5], sizeof(lines[5]), "SERIAL: %s", info_.serial);
  snprintf(lines[6], sizeof(lines[6]), "MAIN FW: %s", info_.main_fw);
  snprintf(lines[7], sizeof(lines[7]), "J5 FW: %s", info_.j5_fw);
  snprintf(lines[8], sizeof(lines[8]), "NAV FW: %s", info_.nav_fw);
  snprintf(lines[9], sizeof(lines[9]), "OS: %s %s %s", info_.os_sys,
           info_.os_release, info_.os_version);

  fillRect(dst, stridePx, 0, 0, kWidth, kHeight, bgra(10, 14, 20));
  fillRect(dst, stridePx, 0, 0, kWidth, 86, bgra(24, 92, 150));
  drawText(36, 16, "SYSTEM INFO", 3, bgra(245, 248, 255));
  drawText(36, 58, "UNIT IDENTITY AND FIRMWARE", 2, bgra(190, 220, 240));

  int y = 102;
  for (int i = 0; i < 10; ++i) {
    drawTextClipped(36, y, 2, 728, lines[i], bgra(232, 240, 250));
    y += 25;
  }
  drawInfoTabs(stridePx);
  present();
}

void SelectorOverlay::drawSystemInfo() {
  if (!ensureWindow()) return;
  if (!infoLoaded_) {
    oe_read_system_info(&info_);
    infoLoaded_ = true;
  }
  if (infoPage_ == 0)
    drawInfoStatus();
  else
    drawInfoIdentity();
}

void SelectorOverlay::drawBootManager() {
  if (!ensureWindow()) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;
  char buf[200];

  fillRect(dst, stridePx, 0, 0, kWidth, kHeight, bgra(10, 14, 20));
  fillRect(dst, stridePx, 0, 0, kWidth, 86, bgra(24, 92, 150));
  drawText(36, 16, "BOOT SLOT MANAGER", 3, bgra(245, 248, 255));
  drawText(36, 58, "ACTIVE, NEXT AND BOOT COUNTER", 2, bgra(190, 220, 240));

  if (bootLoaded_ && bootInfo_.next_known) {
    snprintf(buf, sizeof(buf), "ACTIVE: %s",
             bootInfo_.active_known ? bootInfo_.active : "UNKNOWN");
    drawText(36, 112, buf, 2, bgra(230, 239, 250));
    snprintf(buf, sizeof(buf), "NEXT: %s%s", bootInfo_.next,
             bootInfo_.pending ? "  (PENDING REBOOT)" : "");
    drawTextClipped(36, 140, 2, 728, buf, bgra(210, 228, 247));
    snprintf(buf, sizeof(buf), "COUNTER: %u", bootInfo_.counter);
    drawText(36, 168, buf, 2, bgra(178, 208, 235));
  } else {
    drawText(36, 112, "BOOT RECORD UNAVAILABLE", 2, bgra(230, 190, 120));
    drawText(36, 140, "CHECK HELPER AND BOOT RECORD.", 2,
             bgra(178, 208, 235));
  }
  drawTextClipped(36, 194, 1, 728, "USB DRIVE REQUIRED FOR ALL CHANGES",
                  bgra(150, 168, 188));

  drawButton(dst, stridePx, 24, 222, 240, 58, "TOGGLE NEXT", 2,
             pressedRow_ == 600);
  drawButton(dst, stridePx, 280, 222, 240, 58, "BACK UP PROG1", 2,
             pressedRow_ == 601);
  drawButton(dst, stridePx, 536, 222, 240, 58, "BACK UP PROG2", 2,
             pressedRow_ == 602);
  drawButton(dst, stridePx, 24, 296, 380, 58, "RESTORE PASSIVE SLOT", 2,
             pressedRow_ == 603);
  drawButton(dst, stridePx, 420, 296, 356, 58, "BACK", 2,
             pressedRow_ == 604);
  present();
}

void SelectorOverlay::drawRestoreSelect() {
  if (!ensureWindow()) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;
  char buf[200];
  bool p1 = backupAvailable(1);
  bool p2 = backupAvailable(2);

  fillRect(dst, stridePx, 0, 0, kWidth, kHeight, bgra(10, 14, 20));
  fillRect(dst, stridePx, 0, 0, kWidth, 86, bgra(90, 68, 18));
  drawText(36, 16, "RESTORE PASSIVE SLOT", 3, bgra(255, 245, 235));
  drawText(36, 58, "CHOOSE A SLOT BACKUP", 2, bgra(245, 225, 195));

  snprintf(buf, sizeof(buf), "ACTIVE: %s   PASSIVE: %s",
           bootInfo_.active_known ? bootInfo_.active : "UNKNOWN",
           bootInfo_.active_known
               ? (strcmp(bootInfo_.active, "prog1") == 0 ? "prog2" : "prog1")
               : "UNKNOWN");
  drawTextClipped(36, 112, 2, 728, buf, bgra(230, 239, 250));
  drawText(36, 144, "OVERWRITES ONLY THE PASSIVE SLOT.", 2,
           bgra(178, 208, 235));
  drawText(50, 188, p1 ? "PROG1 BACKUP: AVAILABLE"
                       : "PROG1 BACKUP: NOT FOUND",
           2, p1 ? bgra(160, 225, 180) : bgra(180, 160, 140));
  drawText(420, 188, p2 ? "PROG2 BACKUP: AVAILABLE"
                        : "PROG2 BACKUP: NOT FOUND",
           2, p2 ? bgra(160, 225, 180) : bgra(180, 160, 140));
  drawButton(dst, stridePx, 36, 228, 348, 74, "PROG1 BACKUP", 2,
             pressedRow_ == 606, p1);
  drawButton(dst, stridePx, 416, 228, 348, 74, "PROG2 BACKUP", 2,
             pressedRow_ == 607, p2);
  drawButton(dst, stridePx, 240, 380, 320, 60, "BACK", 2,
             pressedRow_ == 605);
  present();
}

void SelectorOverlay::drawBootConfirm() {
  if (!ensureWindow()) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;

  fillRect(dst, stridePx, 0, 0, kWidth, kHeight, bgra(10, 14, 20));
  fillRect(dst, stridePx, 0, 0, kWidth, 86, cfAccent_);
  drawTextClipped(36, 16, 3, 728, cfTitle_.c_str(), bgra(255, 245, 235));
  drawTextClipped(36, 58, 2, 728, cfSub_.c_str(), bgra(240, 220, 200));
  drawTextClipped(48, 126, 2, 704, cfL1_.c_str(), bgra(230, 238, 248));
  drawTextClipped(48, 156, 2, 704, cfL2_.c_str(), bgra(175, 205, 230));
  drawTextClipped(48, 198, 2, 704, cfL3_.c_str(), bgra(175, 205, 230));
  drawTextClipped(48, 228, 2, 704, cfL4_.c_str(), bgra(175, 205, 230));
  drawButton(dst, stridePx, 40, 370, 340, 68, "CANCEL", 3,
             pressedRow_ == 200);
  drawButton(dst, stridePx, 420, 370, 340, 68, cfStart_.c_str(), 3,
             pressedRow_ == 201);
  present();
}

void SelectorOverlay::drawMaintProgress() {
  if (!ensureWindow()) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;
  const char *title = "MAINTENANCE";
  const char *sub = "DO NOT POWER OFF OR UNPLUG USB";
  char pctbuf[16];
  int pct = maintPct_;
  if (maintOp_ == 1) {
    title = "UPDATE NEXT BOOT SLOT";
    sub = "WAIT FOR QSPI COMMIT - DO NOT POWER OFF";
  } else if (maintOp_ == 2) {
    title = "BACK UP BOOT SLOT";
  } else if (maintOp_ == 3) {
    title = "RESTORE PASSIVE SLOT";
  }
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;

  fillRect(dst, stridePx, 0, 0, kWidth, kHeight, bgra(10, 14, 20));
  fillRect(dst, stridePx, 0, 0, kWidth, 86, bgra(78, 62, 20));
  drawText(36, 16, title, 3, bgra(255, 245, 235));
  drawTextClipped(36, 58, 2, 728, sub, bgra(240, 220, 190));
  drawTextClipped(48, 106, 2, 704,
                  maintMsg_.empty() ? "STARTING..." : maintMsg_.c_str(),
                  bgra(235, 242, 250));
  snprintf(pctbuf, sizeof(pctbuf), "%d%%", pct);
  drawText(340, 144, pctbuf, 4, bgra(250, 252, 255));
  fillRect(dst, stridePx, 50, 202, 700, 34, bgra(42, 55, 72));
  fillRect(dst, stridePx, 52, 204, 696, 30, bgra(18, 28, 40));
  if (pct > 0)
    fillRect(dst, stridePx, 52, 204, (696 * pct) / 100, 30,
             bgra(54, 158, 104));
  drawTextClipped(48, 254, 2, 704,
                  maintDetail_.empty() ? "USB BACKUP FOLDER"
                                       : maintDetail_.c_str(),
                  bgra(178, 208, 235));
  drawTextClipped(48, 344, 2, 704, "OPERATION RUNS IN THE BACKGROUND.",
                  bgra(165, 182, 200));
  drawTextClipped(48, 372, 2, 704,
                  "PLEASE KEEP POWER AND USB CONNECTED.",
                  bgra(238, 190, 96));
  drawTextClipped(48, 414, 2, 704,
                  "RESULT IS LOGGED IN THE USB BACKUP FOLDER.",
                  bgra(150, 168, 188));
  present();
}

void SelectorOverlay::drawMaintResult() {
  if (!ensureWindow()) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;
  const char *title = "OPERATION FAILED";
  uint32_t accent = bgra(112, 34, 34);

  if (maintResultState_ == "DONE") {
    if (maintResultOp_ == "toggle")
      title = "NEXT BOOT SLOT UPDATED";
    else if (maintResultOp_ == "backup")
      title = "SLOT BACKUP COMPLETE";
    else
      title = "PASSIVE SLOT RESTORED";
    accent = bgra(22, 92, 60);
  }
  fillRect(dst, stridePx, 0, 0, kWidth, kHeight, bgra(10, 14, 20));
  fillRect(dst, stridePx, 0, 0, kWidth, 86, accent);
  drawText(36, 16, title, 3, bgra(255, 248, 244));
  drawText(36, 58, "OPENENTUNE MAINTENANCE", 2, bgra(220, 235, 245));
  drawTextClipped(48, 120, 2, 704, maintResultMsg_.c_str(),
                  bgra(238, 244, 252));
  if (!maintResultDetail_.empty())
    drawTextClipped(48, 160, 1, 704, maintResultDetail_.c_str(),
                    bgra(180, 198, 218));
  drawText(48, 208, "OPERATION LOG:", 2, bgra(150, 178, 204));
  drawTextClipped(48, 234, 1, 704,
                  "<USB_BACKUP_FOLDER>/LOGS/MAINTENANCE.LOG",
                  bgra(210, 229, 247));
  if (maintResultState_ == "DONE")
    drawTextClipped(48, 282, 2, 704,
                    "DETAILS RECORDED FOR UART RECOVERY.",
                    bgra(150, 215, 170));
  else
    drawTextClipped(48, 282, 2, 704, "CHECK OPERATION LOG AND STATUS.",
                    bgra(240, 150, 150));
  drawButton(dst, stridePx, 240, 380, 320, 64, "OK", 3,
             pressedRow_ == 700);
  present();
}

void SelectorOverlay::drawMessage() {
  if (!ensureWindow()) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;
  fillRect(dst, stridePx, 0, 0, kWidth, kHeight, bgra(10, 14, 20));
  fillRect(dst, stridePx, 0, 0, kWidth, 86, bgra(28, 60, 92));
  drawText(36, 16, "OPENENTUNE", 3, bgra(245, 248, 255));
  drawText(36, 58, "MAINTENANCE MESSAGE", 2, bgra(190, 220, 240));
  drawTextClipped(48, 140, 2, 704, message_.c_str(), bgra(235, 242, 250));
  drawButton(dst, stridePx, 240, 380, 320, 64, "OK", 3,
             pressedRow_ == 700);
  present();
}

void SelectorOverlay::drawRebootConfirm() {
  if (!ensureWindow()) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;

  fillRect(dst, stridePx, 0, 0, kWidth, kHeight, bgra(10, 14, 20));
  fillRect(dst, stridePx, 0, 0, kWidth, 86, bgra(100, 36, 36));
  drawText(36, 16, "REBOOT UNIT?", 3, bgra(255, 245, 240));
  drawText(36, 58, "RESTART THE HEAD UNIT", 2, bgra(240, 205, 195));
  drawText(48, 126, "REBOOT THE HEAD UNIT NOW?", 2, bgra(235, 242, 250));
  drawText(48, 158, "ACTIVE PHONE SESSIONS WILL CLOSE.", 2,
           bgra(175, 200, 222));
  drawText(48, 190, "THE UNIT WILL RESTART AUTOMATICALLY.", 2,
           bgra(175, 200, 222));
  drawText(48, 222, "SELECT CANCEL TO RETURN TO THE MENU.", 2,
           bgra(175, 200, 222));
  drawButton(dst, stridePx, 40, 340, 340, 64, "CANCEL", 3,
             pressedRow_ == 0);
  drawButton(dst, stridePx, 420, 340, 340, 64, "REBOOT", 3,
             pressedRow_ == 1);
  present();
}

bool SelectorOverlay::resolveHelper() {
  char path[360];
  if (oe_find_bootslot_helper(nullptr, path, sizeof(path)) != 0) {
    helperPath_.clear();
    return false;
  }
  helperPath_ = path;
  return true;
}

bool SelectorOverlay::reloadBootInfo() {
  memset(&bootInfo_, 0, sizeof(bootInfo_));
  bootLoaded_ = false;
  if (!resolveHelper()) return false;
  if (oe_boot_slot_query(helperPath_.c_str(), &bootInfo_) == 0)
    bootLoaded_ = true;
  return bootLoaded_;
}

bool SelectorOverlay::usbReady() {
  char folder[256];
  return oe_backup_folder_ready(kUsbRoot, folder, sizeof(folder)) == 0;
}

bool SelectorOverlay::backupAvailable(int slot) {
  struct oe_slot_backup_info bi;
  return oe_slot_backup_read_info(kUsbRoot, slot == 1 ? "prog1" : "prog2",
                                  &bi) == 0;
}

void SelectorOverlay::liveClose() {
  if (cpuOpen_) oe_cpu_state_close(&cpuState_);
  cpuOpen_ = false;
}

void SelectorOverlay::liveEnter() {
  liveClose();
  memset(&cpuSample_, 0, sizeof(cpuSample_));
  for (int i = 0; i < OE_MAX_CPUS; ++i) cpuSample_.core[i] = -1;
  memset(&memSample_, 0, sizeof(memSample_));
  memset(&storageSample_, 0, sizeof(storageSample_));
  storagePage_ = 0;
  cpuOpen_ = (oe_cpu_state_init(&cpuState_) == 0);
  cpuSample_.ncpu = cpuOpen_ ? cpuState_.ncpu : 1;
  if (cpuSample_.ncpu < 1) cpuSample_.ncpu = 1;
  oe_read_memory(&memSample_);
  oe_read_storage(&storageSample_);
  lastLive_ = std::chrono::steady_clock::now();
}

bool SelectorOverlay::liveTick() {
  auto now = std::chrono::steady_clock::now();
  if (now - lastLive_ < std::chrono::seconds(1)) return false;
  if (cpuOpen_) {
    struct oe_cpu_sample s;
    if (oe_cpu_sample(&cpuState_, &s) == 0) cpuSample_ = s;
  } else {
    memset(&cpuSample_, 0, sizeof(cpuSample_));
    for (int i = 0; i < OE_MAX_CPUS; ++i) cpuSample_.core[i] = -1;
  }
  oe_read_memory(&memSample_);
  oe_read_storage(&storageSample_);
  if (storagePage_ * kStorageRows >= storageSample_.count) storagePage_ = 0;
  lastLive_ = now;
  return true;
}

void SelectorOverlay::openBootManager() {
  reloadBootInfo();
  mode_ = ModeBootManager;
  pressedRow_ = -1;
  drawBootManager();
}

void SelectorOverlay::showMessage(const std::string &msg, Mode returnMode) {
  message_ = msg;
  messageReturn_ = returnMode;
  pressedRow_ = -1;
  mode_ = ModeMessage;
  drawMessage();
}

void SelectorOverlay::openRestoreSelect() {
  if (!bootLoaded_ && !reloadBootInfo()) {
    showMessage("BOOT RECORD UNAVAILABLE. CHECK HELPER.", ModeBootManager);
    return;
  }
  if (!bootInfo_.active_known) {
    showMessage("ACTIVE SLOT UNKNOWN. NO PASSIVE WRITE WILL BE ATTEMPTED.",
                ModeBootManager);
    return;
  }
  pressedRow_ = -1;
  mode_ = ModeBootRestoreSelect;
  drawRestoreSelect();
}

void SelectorOverlay::openConfirmBoot(int kind, int slot) {
  char src[400], info[400], dest[64], buf[200];
  confirmKind_ = kind;
  confirmSlot_ = slot;
  confirmReturn_ = ModeBootManager;
  cfL1_.clear();
  cfL2_.clear();
  cfL3_.clear();
  cfL4_.clear();
  if (kind == 1) {
    if (!bootInfo_.next_known) {
      showMessage("NEXT BOOT SLOT UNKNOWN. CHECK BOOT RECORD.", ModeBootManager);
      return;
    }
    const char *next = bootInfo_.next;
    const char *target = strcmp(next, "prog1") == 0 ? "prog2" : "prog1";
    cfTitle_ = "TOGGLE NEXT BOOT SLOT?";
    cfSub_ = "REBOOT LATER TO USE THE NEW SLOT";
    cfAccent_ = bgra(90, 68, 18);
    cfStart_ = "TOGGLE";
    cfL1_ = std::string("CURRENT NEXT: ") + next;
    cfL2_ = std::string("NEW NEXT: ") + target;
    cfL3_ = strcmp(target, "prog2") == 0
                ? "PROG2 MAY BE STOCK AND NOT RUN OPENENTUNE."
                : "PROG1 BOOTS OPENENTUNE WHEN ITS HOOK IS PRESENT.";
    cfL4_ = "QSPI COMMIT TAKES A FEW SECONDS.";
  } else if (kind == 2) {
    const char *slotstr = slot == 1 ? "prog1" : "prog2";
    if (oe_slot_backup_paths(kUsbRoot, slotstr, src, sizeof(src), info,
                             sizeof(info)) != 0) {
      showMessage("USB DRIVE REQUIRED. CANNOT RESOLVE BACKUP FOLDER.",
                  ModeBootManager);
      return;
    }
    snprintf(buf, sizeof(buf), "BACK UP %s SLOT?",
             slot == 1 ? "PROG1" : "PROG2");
    cfTitle_ = buf;
    cfSub_ = "WRITES TO THE USB BACKUP FOLDER";
    cfAccent_ = bgra(28, 68, 112);
    cfStart_ = "BACK UP";
    cfL1_ = std::string("SOURCE: /PROG") + (slot == 1 ? "1" : "2") +
            "/SECONDARY.IFS";
    cfL2_ = std::string("DEST: ") + src;
    cfL3_ = "COPY IS CHECKSUMMED BEFORE BACKUP FINISHES.";
    cfL4_ = "DO NOT UNPLUG USB DURING COPY.";
  } else if (kind == 3) {
    if (!bootInfo_.active_known) {
      showMessage("ACTIVE SLOT UNKNOWN. NO PASSIVE WRITE WILL BE ATTEMPTED.",
                  ModeBootManager);
      return;
    }
    int passive = strcmp(bootInfo_.active, "prog1") == 0 ? 2 : 1;
    const char *slotstr = slot == 1 ? "prog1" : "prog2";
    if (oe_slot_backup_paths(kUsbRoot, slotstr, src, sizeof(src), info,
                             sizeof(info)) != 0) {
      showMessage("USB DRIVE REQUIRED. CANNOT RESOLVE BACKUP FOLDER.",
                  ModeBootManager);
      return;
    }
    snprintf(dest, sizeof(dest), "/PROG%d/SECONDARY.IFS", passive);
    snprintf(buf, sizeof(buf), "RESTORE %s BACKUP?",
             slot == 1 ? "PROG1" : "PROG2");
    cfTitle_ = buf;
    cfSub_ = "OVERWRITES THE PASSIVE BOOT SLOT";
    cfAccent_ = bgra(90, 68, 18);
    cfStart_ = "RESTORE";
    cfL1_ = std::string("SOURCE: ") + src;
    cfL2_ = std::string("DEST: ") + dest;
    cfL3_ = "CHECKSUM IS VERIFIED BEFORE REPLACING PASSIVE.";
    cfL4_ = "DO NOT POWER OFF DURING RESTORE.";
  }
  pressedRow_ = -1;
  mode_ = ModeBootConfirm;
  drawBootConfirm();
}

bool SelectorOverlay::startHelper(const char *cmd, const char *a1,
                                  const char *a2) {
  if (!usbReady()) {
    showMessage("USB DRIVE REQUIRED FOR BOOT SLOT CHANGES.", ModeBootManager);
    return false;
  }
  if (!resolveHelper()) {
    showMessage("ENTUNE-BOOTSLOT HELPER NOT FOUND.", ModeBootManager);
    return false;
  }
  unlink(kMaintStatus);
  const char *args[8];
  int n = 0;
  args[n++] = helperPath_.c_str();
  args[n++] = cmd;
  if (a1) args[n++] = a1;
  if (a2) args[n++] = a2;
  args[n++] = kUsbRoot;
  args[n++] = kMaintStatus;
  args[n] = nullptr;
  char *argv[8];
  for (int i = 0; i < n; ++i) argv[i] = const_cast<char *>(args[i]);
  argv[n] = nullptr;

  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, kMaintLog,
                                   O_WRONLY | O_CREAT | O_TRUNC, 0644);
  posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, kMaintLog,
                                   O_WRONLY | O_CREAT | O_TRUNC, 0644);
  posix_spawn_file_actions_addopen(&fa, STDIN_FILENO, "/dev/null", O_RDONLY,
                                   0);
  pid_t pid = -1;
  int rc = posix_spawn(&pid, helperPath_.c_str(), &fa, nullptr, argv, environ);
  posix_spawn_file_actions_destroy(&fa);
  if (rc != 0 || pid <= 0) {
    logf("selector: posix_spawn entune-bootslot failed: %d", rc);
    showMessage("COULD NOT START MAINTENANCE HELPER.", ModeBootManager);
    return false;
  }
  maintPid_ = (int)pid;
  busy_ = true;
  maintPct_ = 0;
  maintMsg_ = "STARTING OPERATION...";
  maintDetail_.clear();
  maintState_.clear();
  maintLastPoll_ = std::chrono::steady_clock::now() -
                   std::chrono::milliseconds(500);
  mode_ = ModeMaintProgress;
  pressedRow_ = -1;
  drawMaintProgress();
  return true;
}

void SelectorOverlay::startBootAction() {
  if (confirmKind_ == 1) {
    maintOp_ = 1;
    maintResultOp_ = "toggle";
    startHelper("op-toggle", nullptr, nullptr);
  } else if (confirmKind_ == 2) {
    char slot[8];
    snprintf(slot, sizeof(slot), "prog%d", confirmSlot_);
    maintOp_ = 2;
    maintResultOp_ = "backup";
    startHelper("backup", slot, nullptr);
  } else if (confirmKind_ == 3) {
    char slot[8], target[8];
    snprintf(slot, sizeof(slot), "prog%d", confirmSlot_);
    snprintf(target, sizeof(target), "%s",
             strcmp(bootInfo_.active, "prog1") == 0 ? "prog2" : "prog1");
    maintOp_ = 3;
    maintResultOp_ = "restore";
    startHelper("restore", slot, target);
  }
}

void SelectorOverlay::pollMaint() {
  std::string state, msg, out;
  int pct = 0;
  if (readStatusFile(kMaintStatus, &state, &pct, &msg, &out)) {
    maintState_ = state;
    maintPct_ = pct;
    maintMsg_ = msg;
    maintDetail_ = out;
  }
}

void SelectorOverlay::finishMaint(int status) {
  std::string state, msg, out;
  int pct = 0;
  bool okexit = WIFEXITED(status) && WEXITSTATUS(status) == 0;
  bool have = readStatusFile(kMaintStatus, &state, &pct, &msg, &out);
  if (!have) {
    state.clear();
    msg.clear();
    out.clear();
  }
  if (state == "DONE" && okexit) {
    maintResultState_ = "DONE";
    maintResultMsg_ = msg;
  } else {
    maintResultState_ = "FAIL";
    if (!msg.empty() && state != "RUNNING") {
      maintResultMsg_ = msg;
    } else if (WIFEXITED(status)) {
      char buf[80];
      snprintf(buf, sizeof(buf), "OPERATION FAILED (EXIT %d)",
               WEXITSTATUS(status));
      maintResultMsg_ = buf;
    } else {
      maintResultMsg_ = "OPERATION STOPPED UNEXPECTEDLY";
    }
  }
  maintResultDetail_ = !out.empty() ? out : maintDetail_;
  maintPid_ = -1;
  busy_ = false;
  reloadBootInfo();
  logf("selector: maintenance %s %s (%s)", maintResultOp_.c_str(),
       maintResultState_.c_str(), maintResultMsg_.c_str());
  pressedRow_ = -1;
  mode_ = ModeMaintResult;
  drawMaintResult();
}

void SelectorOverlay::tick() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!visible_) return;
  if (mode_ == ModeSystemInfo && infoPage_ == 0) {
    if (liveTick()) drawInfoStatus();
  } else if (mode_ == ModeMaintProgress) {
    auto now = std::chrono::steady_clock::now();
    bool redraw = false;
    if (now - maintLastPoll_ >= std::chrono::milliseconds(200)) {
      int oldpct = maintPct_;
      std::string oldmsg = maintMsg_;
      pollMaint();
      if (oldpct != maintPct_ || oldmsg != maintMsg_) redraw = true;
      maintLastPoll_ = now;
    }
    if (maintPid_ > 0) {
      int status = 0;
      pid_t r = waitpid((pid_t)maintPid_, &status, WNOHANG);
      if (r == (pid_t)maintPid_) {
        finishMaint(status);
        return;
      }
    }
    if (redraw && mode_ == ModeMaintProgress) drawMaintProgress();
  }
}

void SelectorOverlay::show(const std::string &status, bool parkedMode) {
  std::lock_guard<std::mutex> lock(mutex_);
  snprintf(status_, sizeof(status_), "%s", status.c_str());
  parkedMode_ = parkedMode;
  mode_ = ModeMenu;
  pressedRow_ = -1;
  if (maintPid_ > 0) {
    /* A worker from an earlier overlay should have completed; do not
     * pretend it is gone if it has not. */
    busy_ = true;
  }
  if (!ensureWindow()) return;
  visible_ = true;
  int vis = 1;
  screen_set_window_property_iv((screen_window_t)window_,
                                SCREEN_PROPERTY_VISIBLE, &vis);
  drawMenu(status_);
  vlogf("selector: shown (parked mode %s)", parkedMode_ ? "on" : "off");
}

void SelectorOverlay::hide() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!visible_ && window_ == nullptr) return;
  visible_ = false;
  pressedRow_ = -1;
  mode_ = ModeMenu;
  liveClose();
  if (window_ != nullptr) {
    screen_destroy_window((screen_window_t)window_);
    window_ = nullptr;
  }
  if (context_ != nullptr) {
    screen_destroy_context((screen_context_t)context_);
    context_ = nullptr;
  }
  for (int i = 0; i < 2; ++i) {
    buffers_[i] = nullptr;
    pointers_[i] = nullptr;
    strides_[i] = 0;
  }
  bufferCount_ = 0;
  bufferIndex_ = 0;
  vlogf("selector: hidden");
}

int SelectorOverlay::handleTouch(int x, int y, int action) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!visible_) return -1;

  if (mode_ == ModeMessage) {
    bool onOk = x >= 240 && x < 560 && y >= 380 && y < 444;
    if (action == 0) {
      pressedRow_ = onOk ? 700 : -1;
      return -1;
    }
    if (action == 1) {
      int p = pressedRow_;
      pressedRow_ = -1;
      if (p == 700 && onOk) {
        mode_ = messageReturn_;
        if (mode_ == ModeBootManager)
          drawBootManager();
        else if (mode_ == ModeBootRestoreSelect)
          drawRestoreSelect();
        else
          drawMenu(status_);
      }
    }
    return -1;
  }

  if (mode_ == ModeMaintProgress) return -1;

  if (mode_ == ModeMaintResult) {
    bool onOk = x >= 240 && x < 560 && y >= 380 && y < 444;
    if (action == 0) {
      pressedRow_ = onOk ? 700 : -1;
      return -1;
    }
    if (action == 1) {
      int p = pressedRow_;
      pressedRow_ = -1;
      if (p == 700 && onOk) {
        mode_ = ModeBootManager;
        drawBootManager();
      }
    }
    return -1;
  }

  if (mode_ == ModeSystemInfo) {
    int hit = -1;
    if (x >= 24 && x < 200 && y >= 392 && y < 444) hit = 500;
    else if (x >= 212 && x < 478 && y >= 392 && y < 444) hit = 501;
    else if (x >= 490 && x < 776 && y >= 392 && y < 444) hit = 502;
    else if (infoPage_ == 0 && storageSample_.count > kStorageRows &&
             y >= 102 && y < 126) {
      if (x >= 708 && x < 738) hit = 503;
      else if (x >= 742 && x < 772) hit = 504;
    }
    if (action == 0) {
      pressedRow_ = hit;
      return -1;
    }
    if (action == 1) {
      int p = pressedRow_;
      pressedRow_ = -1;
      if (p >= 0 && p == hit) {
        if (hit == 500) {
          liveClose();
          mode_ = ModeMenu;
          drawMenu(status_);
        } else if (hit == 501) {
          if (infoPage_ != 0) {
            infoPage_ = 0;
            liveEnter();
            reloadBootInfo();
          }
          drawInfoStatus();
        } else if (hit == 502) {
          if (infoPage_ != 1) {
            infoPage_ = 1;
            liveClose();
          }
          drawInfoIdentity();
        } else if (hit == 503) {
          if (storagePage_ > 0) storagePage_--;
          drawInfoStatus();
        } else if (hit == 504) {
          int maxpage = (storageSample_.count - 1) / kStorageRows;
          if (storagePage_ < maxpage) storagePage_++;
          drawInfoStatus();
        }
      }
      return -1;
    }
    return -1;
  }

  if (mode_ == ModeBootManager) {
    int hit = -1;
    if (x >= 24 && x < 264 && y >= 222 && y < 280) hit = 600;
    else if (x >= 280 && x < 520 && y >= 222 && y < 280) hit = 601;
    else if (x >= 536 && x < 776 && y >= 222 && y < 280) hit = 602;
    else if (x >= 24 && x < 404 && y >= 296 && y < 354) hit = 603;
    else if (x >= 420 && x < 776 && y >= 296 && y < 354) hit = 604;
    if (action == 0) {
      pressedRow_ = hit;
      return -1;
    }
    if (action == 1) {
      int p = pressedRow_;
      pressedRow_ = -1;
      if (p >= 0 && p == hit) {
        if (hit == 600) openConfirmBoot(1, 0);
        else if (hit == 601) openConfirmBoot(2, 1);
        else if (hit == 602) openConfirmBoot(2, 2);
        else if (hit == 603) openRestoreSelect();
        else if (hit == 604) {
          mode_ = ModeMenu;
          drawMenu(status_);
        }
      }
      return -1;
    }
    return -1;
  }

  if (mode_ == ModeBootRestoreSelect) {
    int hit = -1;
    if (x >= 36 && x < 384 && y >= 228 && y < 302) hit = 606;
    else if (x >= 416 && x < 764 && y >= 228 && y < 302) hit = 607;
    else if (x >= 240 && x < 560 && y >= 380 && y < 440) hit = 605;
    if (action == 0) {
      pressedRow_ = hit;
      return -1;
    }
    if (action == 1) {
      int p = pressedRow_;
      pressedRow_ = -1;
      if (p >= 0 && p == hit) {
        if (hit == 605) {
          mode_ = ModeBootManager;
          drawBootManager();
        } else if (hit == 606 || hit == 607) {
          int slot = hit == 606 ? 1 : 2;
          if (backupAvailable(slot))
            openConfirmBoot(3, slot);
          else
            showMessage(slot == 1
                            ? "NO VALID PROG1 BACKUP ON USB."
                            : "NO VALID PROG2 BACKUP ON USB.",
                        ModeBootRestoreSelect);
        }
      }
      return -1;
    }
    return -1;
  }

  if (mode_ == ModeBootConfirm) {
    int btn = -1;
    if (x >= 40 && x < 380 && y >= 370 && y < 438) btn = 200;
    else if (x >= 420 && x < 760 && y >= 370 && y < 438) btn = 201;
    if (action == 0) {
      pressedRow_ = btn;
      return -1;
    }
    if (action == 1) {
      int p = pressedRow_;
      pressedRow_ = -1;
      if (p >= 0 && p == btn) {
        if (btn == 200) {
          mode_ = confirmReturn_;
          if (mode_ == ModeBootManager)
            drawBootManager();
          else if (mode_ == ModeBootRestoreSelect)
            drawRestoreSelect();
          else
            drawMenu(status_);
        } else if (btn == 201) {
          startBootAction();
        }
      }
      return -1;
    }
    return -1;
  }

  if (mode_ == ModeRebootConfirm) {
    int btn = -1;
    if (x >= 40 && x < 380 && y >= 340 && y < 404) btn = 0;
    else if (x >= 420 && x < 760 && y >= 340 && y < 404) btn = 1;
    if (action == 0) {
      pressedRow_ = btn;
      return -1;
    }
    if (action == 1) {
      int pressed = pressedRow_;
      pressedRow_ = -1;
      if (pressed >= 0 && pressed == btn) {
        if (btn == 0) {
          mode_ = ModeMenu;
          drawMenu(status_);
        } else if (btn == 1) {
          mode_ = ModeMenu;
          return 5;
        }
      }
    }
    return -1;
  }

  int row = -1;
  for (int i = 0; i < 7; ++i) {
    int bx, by, bw, bh;
    gridCellRect(i, &bx, &by, &bw, &bh);
    if (x >= bx && x < bx + bw && y >= by && y < by + bh) {
      row = i;
      break;
    }
  }
  if (action == 0) {
    pressedRow_ = row;
    return -1;
  }
  if (action == 1) {
    int pressed = pressedRow_;
    pressedRow_ = -1;
    if (pressed >= 0 && pressed == row) {
      if (row == 4) {
        oe_read_system_info(&info_);
        infoLoaded_ = true;
        infoPage_ = 0;
        liveEnter();
        reloadBootInfo();
        mode_ = ModeSystemInfo;
        drawInfoStatus();
        return -1;
      }
      if (row == 5) {
        mode_ = ModeRebootConfirm;
        drawRebootConfirm();
        return -1;
      }
      if (row == 6) {
        openBootManager();
        return -1;
      }
      return row;
    }
  }
  return -1;
}

}  // namespace openentune
