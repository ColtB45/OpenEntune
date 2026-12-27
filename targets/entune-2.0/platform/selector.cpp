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
constexpr int kRowHeight = 64;
constexpr int kRowsY[4] = {132, 200, 268, 336};
constexpr const char *kRows[3] = {
    "ANDROID AUTO", "CARPLAY", "TOUCH DIAGNOSTIC"};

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
  for (int row = y; row < y + h; ++row) {
    uint32_t *p = dst + row * stridePx + x;
    for (int col = 0; col < w; ++col) p[col] = color;
  }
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
    logf("selector: no display found");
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

void SelectorOverlay::draw(const std::string &status) {
  if (!ensureWindow()) return;
  int idx = bufferIndex_;
  uint32_t *dst = (uint32_t *)pointers_[idx];
  int stridePx = strides_[idx] / 4;

  fillRect(dst, stridePx, 0, 0, kWidth, kHeight, bgra(10, 14, 20));
  fillRect(dst, stridePx, 0, 0, kWidth, 86, bgra(24, 92, 150));
  drawText(36, 22, "OPENENTUNE", 3, bgra(245, 248, 255));
  drawText(36, 86, status.c_str(), 2, bgra(160, 200, 230));

  for (int row = 0; row < 4; ++row) {
    int y = kRowsY[row];
    bool enabled = row != 1;
    uint32_t bg = enabled ? bgra(32, 48, 68) : bgra(28, 30, 34);
    uint32_t fg = enabled ? bgra(240, 245, 255) : bgra(120, 126, 136);
    if (row == 3) {
      bg = parkedMode_ ? bgra(32, 96, 72) : bg;
      fg = parkedMode_ ? bgra(240, 255, 245) : bgra(220, 230, 240);
    }
    fillRect(dst, stridePx, 70, y, 660, kRowHeight - 12, bg);
    if (row < 3) {
      drawText(110, y + 16, kRows[row], 3, fg);
    } else {
      drawText(110, y + 16, parkedMode_ ? "PARKED MODE: ON" : "PARKED MODE: OFF",
               3, fg);
    }
  }
  drawText(36, 440, "PARKED MODE APPLIES ON NEXT CONNECTION", 2,
           bgra(150, 165, 180));

  int rect[4] = {0, 0, kWidth, kHeight};
  if (screen_post_window((screen_window_t)window_, buffers_[idx], 1, rect,
                         0) != 0) {
    logf("selector: screen_post_window failed: errno %d", errno);
  } else {
    bufferIndex_ = (idx + 1) % bufferCount_;
  }
}

void SelectorOverlay::show(const std::string &status, bool parkedMode) {
  std::lock_guard<std::mutex> lock(mutex_);
  snprintf(status_, sizeof(status_), "%s", status.c_str());
  parkedMode_ = parkedMode;
  if (!ensureWindow()) return;
  visible_ = true;
  pressedRow_ = -1;
  /* Map the window before posting the contents.  Posting while hidden and
   * only then setting VISIBLE can leave the overlay blank on this Screen
   * server. */
  int vis = 1;
  screen_set_window_property_iv((screen_window_t)window_,
                                SCREEN_PROPERTY_VISIBLE, &vis);
  draw(status_);
  logf("selector: shown (parked mode %s)", parkedMode_ ? "on" : "off");
}

void SelectorOverlay::hide() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!visible_ && window_ == nullptr) return;
  visible_ = false;
  pressedRow_ = -1;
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
  logf("selector: hidden");
}

int SelectorOverlay::handleTouch(int x, int y, int action) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!visible_) return -1;
  int row = -1;
  for (int i = 0; i < 4; ++i) {
    if (y >= kRowsY[i] && y < kRowsY[i] + kRowHeight) {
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
      return pressed;
    }
  }
  return -1;
}

}  // namespace openentune
