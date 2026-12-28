#include "selector.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <screen/screen.h>

#include "platform_log.h"

namespace openentune {

namespace {

constexpr int kWidth = 800;
constexpr int kHeight = 480;

/* Main menu grid: 2 rows x 4 columns of large square buttons.  Slots 0..5
 * are occupied; slots 6 and 7 (bottom-right) are reserved for expansion. */
constexpr int kGridCols = 4;
constexpr int kGridRows = 2;
constexpr int kGridSlots = 8;
constexpr int kGridX = 20;
constexpr int kGridY = 104;
constexpr int kGridW = 181;
constexpr int kGridH = 164;
constexpr int kGridGapX = 12;
constexpr int kGridGapY = 10;

void gridCellRect(int slot, int *x, int *y, int *w, int *h) {
  int col = slot % kGridCols;
  int row = slot / kGridCols;
  *x = kGridX + col * (kGridW + kGridGapX);
  *y = kGridY + row * (kGridH + kGridGapY);
  *w = kGridW;
  *h = kGridH;
}

struct Glyph {
  char c;
  uint8_t col[5];
};

const Glyph kGlyphs[] = {
    {'A', {0x7E, 0x11, 0x11, 0x11, 0x7E}},
    {'B', {0x7F, 0x49, 0x49, 0x49, 0x36}},
    {'C', {0x3E, 0x41, 0x41, 0x41, 0x22}},
    {'D', {0x7F, 0x41, 0x41, 0x22, 0x1C}},
    {'E', {0x7F, 0x49, 0x49, 0x49, 0x41}},
    {'F', {0x7F, 0x09, 0x09, 0x09, 0x01}},
    {'G', {0x3E, 0x41, 0x49, 0x49, 0x7A}},
    {'H', {0x7F, 0x08, 0x08, 0x08, 0x7F}},
    {'I', {0x00, 0x41, 0x7F, 0x41, 0x00}},
    {'J', {0x20, 0x40, 0x41, 0x3F, 0x01}},
    {'K', {0x7F, 0x08, 0x14, 0x22, 0x41}},
    {'L', {0x7F, 0x40, 0x40, 0x40, 0x40}},
    {'M', {0x7F, 0x02, 0x0C, 0x02, 0x7F}},
    {'N', {0x7F, 0x04, 0x08, 0x10, 0x7F}},
    {'O', {0x3E, 0x41, 0x41, 0x41, 0x3E}},
    {'P', {0x7F, 0x09, 0x09, 0x09, 0x06}},
    {'Q', {0x3E, 0x41, 0x51, 0x21, 0x5E}},
    {'R', {0x7F, 0x09, 0x19, 0x29, 0x46}},
    {'S', {0x46, 0x49, 0x49, 0x49, 0x31}},
    {'T', {0x01, 0x01, 0x7F, 0x01, 0x01}},
    {'U', {0x3F, 0x40, 0x40, 0x40, 0x3F}},
    {'V', {0x1F, 0x20, 0x40, 0x20, 0x1F}},
    {'W', {0x3F, 0x40, 0x38, 0x40, 0x3F}},
    {'X', {0x63, 0x14, 0x08, 0x14, 0x63}},
    {'Y', {0x07, 0x08, 0x70, 0x08, 0x07}},
    {'Z', {0x61, 0x51, 0x49, 0x45, 0x43}},
    {'0', {0x3E, 0x51, 0x49, 0x45, 0x3E}},
    {'1', {0x00, 0x42, 0x7F, 0x40, 0x00}},
    {'2', {0x42, 0x61, 0x51, 0x49, 0x46}},
    {'3', {0x21, 0x41, 0x45, 0x4B, 0x31}},
    {'4', {0x18, 0x14, 0x12, 0x7F, 0x10}},
    {'5', {0x27, 0x45, 0x45, 0x45, 0x39}},
    {'6', {0x3C, 0x4A, 0x49, 0x49, 0x30}},
    {'7', {0x01, 0x71, 0x09, 0x05, 0x03}},
    {'8', {0x36, 0x49, 0x49, 0x49, 0x36}},
    {'9', {0x06, 0x49, 0x49, 0x29, 0x1E}},
    {'(', {0x00, 0x1C, 0x22, 0x41, 0x00}},
    {')', {0x00, 0x41, 0x22, 0x1C, 0x00}},
    {':', {0x00, 0x36, 0x36, 0x00, 0x00}},
    {'-', {0x08, 0x08, 0x08, 0x08, 0x08}},
    {'.', {0x00, 0x60, 0x60, 0x00, 0x00}},
    {'/', {0x20, 0x10, 0x08, 0x04, 0x02}},
    {'?', {0x02, 0x01, 0x51, 0x09, 0x06}},
    {'_', {0x40, 0x40, 0x40, 0x40, 0x40}},
};

const uint8_t *glyphFor(char c) {
  if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
  for (const auto &g : kGlyphs) {
    if (g.c == c) return g.col;
  }
  return nullptr;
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
  return (int)strlen(s) * 6 * scale;
}

}  // namespace

SelectorOverlay::SelectorOverlay() = default;
SelectorOverlay::~SelectorOverlay() {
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
    const uint8_t *g = glyphFor(*p);
    for (int col = 0; col < 5; ++col) {
      uint8_t bits = g != nullptr ? g[col] : 0;
      for (int row = 0; row < 7; ++row) {
        if ((bits >> row) & 1) {
          for (int sy = 0; sy < scale; ++sy) {
            uint32_t *d = dst + (y + row * scale + sy) * stridePx + cx +
                          col * scale;
            for (int sx = 0; sx < scale; ++sx) d[sx] = color;
          }
        }
      }
    }
    cx += 6 * scale;
  }
}

void SelectorOverlay::drawTextClipped(int x, int y, int scale, int maxWidth,
                                      const char *text, uint32_t color) {
  char buf[256];
  int maxChars = maxWidth / (6 * scale);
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
                                 bool pressed) {
  uint32_t bg = pressed ? bgra(44, 112, 162) : bgra(30, 58, 88);
  uint32_t edge = pressed ? bgra(120, 185, 230) : bgra(70, 115, 155);
  uint32_t fg = bgra(245, 250, 255);
  fillRect(dst, stridePx, x, y, w, h, edge);
  fillRect(dst, stridePx, x + 2, y + 2, w - 4, h - 4, bg);
  int tw = textWidth(label, scale);
  drawText(x + (w - tw) / 2, y + (h - 7 * scale) / 2, label, scale, fg);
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
    if (slot >= 6) {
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
    } else {
      label = "REBOOT\nUNIT";
    }
    drawLinesCentered(x + 8, y + 8, w - 16, h - 16, 2, label, fg);
  }
  drawText(36, 452, "DOUBLE APPS OR HOME CLOSES MENU", 2,
           bgra(150, 165, 180));

  present();
}

void SelectorOverlay::drawSystemInfo() {
  if (!ensureWindow()) return;
  if (!infoLoaded_) {
    oe_read_system_info(&info_);
    infoLoaded_ = true;
  }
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
  drawButton(dst, stridePx, 240, 368, 320, 58, "BACK", 3, pressedRow_ == 1);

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

  drawButton(dst, stridePx, 40, 340, 340, 64, "CANCEL", 3, pressedRow_ == 0);
  drawButton(dst, stridePx, 420, 340, 340, 64, "REBOOT", 3,
             pressedRow_ == 1);

  present();
}

void SelectorOverlay::show(const std::string &status, bool parkedMode) {
  std::lock_guard<std::mutex> lock(mutex_);
  snprintf(status_, sizeof(status_), "%s", status.c_str());
  parkedMode_ = parkedMode;
  mode_ = ModeMenu;
  if (!ensureWindow()) return;
  visible_ = true;
  pressedRow_ = -1;
  /* Map the window before posting the contents.  Posting while hidden and
   * only then setting VISIBLE can leave the overlay blank on this Screen
   * server. */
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
  /* Setting SCREEN_PROPERTY_VISIBLE=0 did not reliably remove this overlay
   * from the panel composition.  Destroy the window/context instead; show()
   * recreates it lazily. */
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

  if (mode_ == ModeSystemInfo) {
    bool onBack = x >= 240 && x < 560 && y >= 368 && y < 426;
    if (action == 0) {
      pressedRow_ = onBack ? 1 : -1;
      return -1;
    }
    if (action == 1) {
      int pressed = pressedRow_;
      pressedRow_ = -1;
      if (pressed == 1 && onBack) {
        mode_ = ModeMenu;
        drawMenu(status_);
      }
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
  for (int i = 0; i < 6; ++i) {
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
        mode_ = ModeSystemInfo;
        drawSystemInfo();
        return -1;
      }
      if (row == 5) {
        mode_ = ModeRebootConfirm;
        drawRebootConfirm();
        return -1;
      }
      return row;
    }
  }
  return -1;
}

}  // namespace openentune
