/* entune-term: full-screen terminal with USB HID keyboard input.
 *
 * Launched by openentuned's double-APPS selector (or manually from /map).
 * The target image has no USB HID input driver, so this app talks directly to
 * io-usb through libusbdi: it finds a HID boot-protocol keyboard, requests
 * boot protocol, and reads the interrupt-IN report.  Key events are mapped to
 * VT100/xterm bytes and written to a PTY running /proc/boot/ksh.
 *
 * The UI uses QNX Screen and a classic VGA/console 8x16 bitmap font
 * (96x26 character grid), with a simple VT100/ANSI subset: cursor movement,
 * erase, scroll regions, SGR colours, scrollback, and basic terminal modes.
 *
 * The right-edge scrollbar is touch-interactive via openentuned's platform
 * touch service.  Exit: Ctrl-Alt-Q.  Scrollback: PageUp/PageDown (full page).
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/usbdi.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include <nbutil.h>
#include <unix.h>
#include <screen/screen.h>

#include "oe_draw.h"
#include "oe_term_font.h"

extern char **environ;

static int g_log_fd = -1;

static void term_log(const char *fmt, ...)
{
    char buf[768];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n > (int)sizeof(buf) - 1) n = (int)sizeof(buf) - 1;
    (void)!write(STDERR_FILENO, buf, (size_t)n);
    if (g_log_fd < 0)
        g_log_fd = open("/tmp/entune-term.log",
                        O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (g_log_fd >= 0) (void)!write(g_log_fd, buf, (size_t)n);
}

#define SCR_W 800
#define SCR_H 480
#define TERM_COLS 96
#define TERM_ROWS 26
#define SB_LINES 256
#define CELL_W OE_TERM_FONT_WIDTH
#define CELL_H OE_TERM_FONT_HEIGHT
#define TERM_X 16
#define TERM_Y 35
#define HEADER_H 32
#define FOOTER_Y 454
#define SCROLLBAR_X 787
#define SCROLLBAR_W 10
#define SCROLLBAR_HIT_X 776
#define SCROLLBAR_MIN_THUMB 24

#define KBD_QUEUE 256
#define KBD_ZORDER 2500000

struct tcell {
    unsigned char ch;
    unsigned char fg;
    unsigned char bg;
    unsigned char attr; /* bit 0 bold, bit 1 reverse */
};

struct trow {
    struct tcell cell[TERM_COLS];
};

static struct trow t_rows[TERM_ROWS];
static struct trow t_sb[SB_LINES];
static int t_sb_start;
static int t_sb_count;
static int t_cx, t_cy;
static int t_fg = 7, t_bg = 0, t_attr;
static int t_wrap;
static int t_scroll_top, t_scroll_bot;
static int t_cursor_visible = 1;
static int t_saved_cx, t_saved_cy, t_saved_fg = 7, t_saved_bg, t_saved_attr;
static int t_scroll_offset;
static int t_shell_exited;
static int t_caps;
static volatile int g_dirty = 1;

/* ANSI parser state */
enum {
    PS_GROUND = 0,
    PS_ESC,
    PS_CSI,
    PS_OSC,
    PS_OSC_ESC,
    PS_CHARSET
};
static int t_ps = PS_GROUND;
static char t_csi[96];
static int t_csi_len;

/* ---- colours ------------------------------------------------------- */

static uint32_t bgra(int r, int g, int b)
{
    return (uint32_t)b | ((uint32_t)g << 8) | ((uint32_t)r << 16) |
           0xff000000u;
}

static uint32_t palette_color(int idx)
{
    static const uint32_t pal[16] = {
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
    };
    (void)pal;
    switch (idx & 15) {
    case 0: return bgra(8, 12, 18);
    case 1: return bgra(205, 80, 80);
    case 2: return bgra(80, 190, 100);
    case 3: return bgra(220, 190, 80);
    case 4: return bgra(90, 140, 230);
    case 5: return bgra(190, 110, 210);
    case 6: return bgra(80, 190, 200);
    case 7: return bgra(220, 225, 230);
    case 8: return bgra(90, 100, 112);
    case 9: return bgra(255, 120, 120);
    case 10: return bgra(130, 240, 140);
    case 11: return bgra(255, 235, 130);
    case 12: return bgra(140, 180, 255);
    case 13: return bgra(230, 150, 255);
    case 14: return bgra(130, 235, 245);
    default: return bgra(255, 255, 255);
    }
}

/* ---- terminal emulator -------------------------------------------- */

static struct tcell blank_cell(void)
{
    struct tcell c;
    c.ch = ' ';
    c.fg = 7;
    c.bg = 0;
    c.attr = 0;
    return c;
}

static void clear_row(struct trow *r)
{
    int x;
    struct tcell b = blank_cell();
    for (x = 0; x < TERM_COLS; ++x) r->cell[x] = b;
}

static void term_reset(void)
{
    int y;
    for (y = 0; y < TERM_ROWS; ++y) clear_row(&t_rows[y]);
    for (y = 0; y < SB_LINES; ++y) clear_row(&t_sb[y]);
    t_sb_start = 0;
    t_sb_count = 0;
    t_cx = t_cy = 0;
    t_fg = 7;
    t_bg = 0;
    t_attr = 0;
    t_wrap = 0;
    t_scroll_top = 0;
    t_scroll_bot = TERM_ROWS - 1;
    t_cursor_visible = 1;
    t_saved_cx = t_saved_cy = 0;
    t_saved_fg = 7;
    t_saved_bg = 0;
    t_saved_attr = 0;
    t_scroll_offset = 0;
    t_ps = PS_GROUND;
    t_csi_len = 0;
}

static struct trow *sb_at(int chronological)
{
    int idx;
    if (chronological < 0 || chronological >= t_sb_count) return NULL;
    idx = (t_sb_start - t_sb_count + chronological) % SB_LINES;
    if (idx < 0) idx += SB_LINES;
    return &t_sb[idx];
}

static void push_scrollback(const struct trow *r)
{
    t_sb[t_sb_start] = *r;
    t_sb_start = (t_sb_start + 1) % SB_LINES;
    if (t_sb_count < SB_LINES) t_sb_count++;
}

static void scroll_region_up(int top, int bot, int n)
{
    int y, k;
    if (top < 0) top = 0;
    if (bot >= TERM_ROWS) bot = TERM_ROWS - 1;
    if (top > bot || n <= 0) return;
    if (n > bot - top + 1) n = bot - top + 1;
    for (k = 0; k < n; ++k) {
        if (top == 0 && bot == TERM_ROWS - 1)
            push_scrollback(&t_rows[0]);
        for (y = top; y < bot; ++y)
            t_rows[y] = t_rows[y + 1];
        clear_row(&t_rows[bot]);
    }
}

static void scroll_region_down(int top, int bot, int n)
{
    int y, k;
    if (top < 0) top = 0;
    if (bot >= TERM_ROWS) bot = TERM_ROWS - 1;
    if (top > bot || n <= 0) return;
    if (n > bot - top + 1) n = bot - top + 1;
    for (k = 0; k < n; ++k) {
        for (y = bot; y > top; --y)
            t_rows[y] = t_rows[y - 1];
        clear_row(&t_rows[top]);
    }
}

static void newline(void)
{
    t_wrap = 0;
    t_cx = 0;
    if (t_cy == t_scroll_bot) {
        scroll_region_up(t_scroll_top, t_scroll_bot, 1);
        t_cy = t_scroll_bot;
    } else if (t_cy < TERM_ROWS - 1) {
        t_cy++;
    }
}

static void put_char(unsigned char c)
{
    struct tcell cell;
    if (t_wrap) {
        t_cx = 0;
        newline();
    }
    cell = blank_cell();
    cell.ch = c;
    cell.fg = (unsigned char)(t_fg & 15);
    cell.bg = (unsigned char)(t_bg & 15);
    cell.attr = (unsigned char)((t_attr & 1) | ((t_attr & 2) ? 2 : 0));
    t_rows[t_cy].cell[t_cx] = cell;
    if (t_cx >= TERM_COLS - 1) {
        t_cx = TERM_COLS - 1;
        t_wrap = 1;
    } else {
        t_cx++;
    }
}

static void erase_cells(int y, int from, int to)
{
    int x;
    struct tcell b = blank_cell();
    b.fg = (unsigned char)(t_fg & 15);
    b.bg = (unsigned char)(t_bg & 15);
    if (y < 0 || y >= TERM_ROWS) return;
    if (from < 0) from = 0;
    if (to >= TERM_COLS) to = TERM_COLS - 1;
    for (x = from; x <= to; ++x) t_rows[y].cell[x] = b;
}

static int csi_params(int *p, int maxp)
{
    int n = 0, val = 0, have = 0, i;
    for (i = 0; i < t_csi_len; ++i) {
        char c = t_csi[i];
        if (c == '?' || c == '>' || c == '!') continue;
        if (c >= '0' && c <= '9') {
            val = val * 10 + (c - '0');
            have = 1;
        } else if (c == ';') {
            if (n < maxp) p[n++] = have ? val : 0;
            val = 0;
            have = 0;
        } else {
            break;
        }
    }
    if (n < maxp) p[n++] = have ? val : 0;
    return n;
}

static int csi_private(void)
{
    int i;
    for (i = 0; i < t_csi_len; ++i)
        if (t_csi[i] == '?') return 1;
    return 0;
}

static void sgr(int *p, int n)
{
    int i, j;
    if (n <= 0) {
        t_fg = 7;
        t_bg = 0;
        t_attr = 0;
        return;
    }
    for (i = 0; i < n; ++i) {
        int v = p[i];
        if (v == 0) {
            t_fg = 7;
            t_bg = 0;
            t_attr = 0;
        } else if (v == 1) {
            t_attr |= 1;
        } else if (v == 22) {
            t_attr &= ~1;
        } else if (v == 7) {
            t_attr |= 2;
        } else if (v == 27) {
            t_attr &= ~2;
        } else if (v >= 30 && v <= 37) {
            t_fg = v - 30;
        } else if (v == 39) {
            t_fg = 7;
        } else if (v >= 40 && v <= 47) {
            t_bg = v - 40;
        } else if (v == 49) {
            t_bg = 0;
        } else if (v >= 90 && v <= 97) {
            t_fg = v - 90 + 8;
        } else if (v >= 100 && v <= 107) {
            t_bg = v - 100 + 8;
        } else if (v == 38 || v == 48) {
            int *dst = (v == 38) ? &t_fg : &t_bg;
            if (i + 1 < n && p[i + 1] == 5 && i + 2 < n) {
                *dst = p[i + 2] & 15;
                i += 2;
            } else if (i + 1 < n && p[i + 1] == 2 && i + 4 < n) {
                /* approximate true-colour with the nearest palette slot */
                int r = p[i + 2], g = p[i + 3], b = p[i + 4];
                int idx = 0;
                if (r > 180 && g > 180 && b > 180) idx = 15;
                else if (r > 150 && g < 130 && b < 130) idx = 9;
                else if (g > 150 && r < 130 && b < 130) idx = 10;
                else if (b > 150 && r < 130 && g < 130) idx = 12;
                else if (r > 150 && g > 150) idx = 11;
                else if (r > 150 && b > 150) idx = 13;
                else if (g > 150 && b > 150) idx = 14;
                else if (r + g + b > 280) idx = 7;
                *dst = idx;
                i += 4;
            }
            (void)j;
        }
    }
}

static void csi_exec(char final)
{
    int p[12];
    int n = csi_params(p, 12);
    int priv = csi_private();
    int a = n > 0 ? p[0] : 0;
    int b = n > 1 ? p[1] : 0;
    int i, y;

    if (final == 'm') {
        sgr(p, n);
        return;
    }
    if (priv) {
        if (final == 'h' || final == 'l') {
            if (a == 25) {
                t_cursor_visible = (final == 'h');
            } else if (a == 1049 || a == 47 || a == 1047) {
                term_reset();
            }
        }
        return;
    }
    switch (final) {
    case 'A':
        t_cy -= a ? a : 1;
        if (t_cy < t_scroll_top) t_cy = t_scroll_top;
        t_wrap = 0;
        break;
    case 'B':
    case 'e':
        t_cy += a ? a : 1;
        if (t_cy > t_scroll_bot) t_cy = t_scroll_bot;
        t_wrap = 0;
        break;
    case 'C':
    case 'a':
        t_cx += a ? a : 1;
        if (t_cx > TERM_COLS - 1) t_cx = TERM_COLS - 1;
        t_wrap = 0;
        break;
    case 'D':
        t_cx -= a ? a : 1;
        if (t_cx < 0) t_cx = 0;
        t_wrap = 0;
        break;
    case 'E':
        t_cy += a ? a : 1;
        if (t_cy > t_scroll_bot) t_cy = t_scroll_bot;
        t_cx = 0;
        t_wrap = 0;
        break;
    case 'F':
        t_cy -= a ? a : 1;
        if (t_cy < t_scroll_top) t_cy = t_scroll_top;
        t_cx = 0;
        t_wrap = 0;
        break;
    case 'G':
    case '`':
        t_cx = (a ? a : 1) - 1;
        if (t_cx < 0) t_cx = 0;
        if (t_cx > TERM_COLS - 1) t_cx = TERM_COLS - 1;
        t_wrap = 0;
        break;
    case 'd':
        t_cy = (a ? a : 1) - 1;
        if (t_cy < 0) t_cy = 0;
        if (t_cy > TERM_ROWS - 1) t_cy = TERM_ROWS - 1;
        t_wrap = 0;
        break;
    case 'H':
    case 'f': {
        int row = (a ? a : 1) - 1;
        int col = (b ? b : 1) - 1;
        if (row < 0) row = 0;
        if (row > TERM_ROWS - 1) row = TERM_ROWS - 1;
        if (col < 0) col = 0;
        if (col > TERM_COLS - 1) col = TERM_COLS - 1;
        t_cy = row;
        t_cx = col;
        t_wrap = 0;
        break;
    }
    case 'J':
        if (a == 0) {
            erase_cells(t_cy, t_cx, TERM_COLS - 1);
            for (y = t_cy + 1; y < TERM_ROWS; ++y)
                erase_cells(y, 0, TERM_COLS - 1);
        } else if (a == 1) {
            for (y = 0; y < t_cy; ++y)
                erase_cells(y, 0, TERM_COLS - 1);
            erase_cells(t_cy, 0, t_cx);
        } else {
            for (y = 0; y < TERM_ROWS; ++y)
                erase_cells(y, 0, TERM_COLS - 1);
            if (a == 3) t_sb_count = 0, t_sb_start = 0;
        }
        break;
    case 'K':
        if (a == 0) erase_cells(t_cy, t_cx, TERM_COLS - 1);
        else if (a == 1) erase_cells(t_cy, 0, t_cx);
        else erase_cells(t_cy, 0, TERM_COLS - 1);
        break;
    case 'L':
        if (t_cy >= t_scroll_top && t_cy <= t_scroll_bot)
            scroll_region_down(t_cy, t_scroll_bot, a ? a : 1);
        break;
    case 'M':
        if (t_cy >= t_scroll_top && t_cy <= t_scroll_bot)
            scroll_region_up(t_cy, t_scroll_bot, a ? a : 1);
        break;
    case 'P': {
        int cnt = a ? a : 1;
        if (cnt > TERM_COLS - t_cx) cnt = TERM_COLS - t_cx;
        for (i = t_cx; i < TERM_COLS; ++i) {
            if (i + cnt < TERM_COLS)
                t_rows[t_cy].cell[i] = t_rows[t_cy].cell[i + cnt];
            else
                t_rows[t_cy].cell[i] = blank_cell();
        }
        break;
    }
    case '@': {
        int cnt = a ? a : 1;
        if (cnt > TERM_COLS - t_cx) cnt = TERM_COLS - t_cx;
        for (i = TERM_COLS - 1; i >= t_cx + cnt; --i)
            t_rows[t_cy].cell[i] = t_rows[t_cy].cell[i - cnt];
        erase_cells(t_cy, t_cx, t_cx + cnt - 1);
        break;
    }
    case 'X':
        erase_cells(t_cy, t_cx, t_cx + (a ? a : 1) - 1);
        break;
    case 'S':
        scroll_region_up(t_scroll_top, t_scroll_bot, a ? a : 1);
        break;
    case 'T':
        scroll_region_down(t_scroll_top, t_scroll_bot, a ? a : 1);
        break;
    case 'r': {
        int top = (a ? a : 1) - 1;
        int bot = (b ? b : TERM_ROWS) - 1;
        if (top < 0) top = 0;
        if (bot >= TERM_ROWS) bot = TERM_ROWS - 1;
        if (top < bot) {
            t_scroll_top = top;
            t_scroll_bot = bot;
            t_cx = 0;
            t_cy = 0;
        }
        break;
    }
    case 's':
        t_saved_cx = t_cx;
        t_saved_cy = t_cy;
        t_saved_fg = t_fg;
        t_saved_bg = t_bg;
        t_saved_attr = t_attr;
        break;
    case 'u':
        t_cx = t_saved_cx;
        t_cy = t_saved_cy;
        t_fg = t_saved_fg;
        t_bg = t_saved_bg;
        t_attr = t_saved_attr;
        break;
    case '~':
        if (a == 3) {
            /* delete character */
            for (i = t_cx; i < TERM_COLS; ++i) {
                if (i + 1 < TERM_COLS)
                    t_rows[t_cy].cell[i] = t_rows[t_cy].cell[i + 1];
                else
                    t_rows[t_cy].cell[i] = blank_cell();
            }
        }
        break;
    default:
        break;
    }
}

static void term_feed(const unsigned char *buf, size_t len)
{
    size_t i;
    for (i = 0; i < len; ++i) {
        unsigned char c = buf[i];
        switch (t_ps) {
        case PS_GROUND:
            if (c == 0x1b) {
                t_ps = PS_ESC;
            } else if (c == '\r') {
                t_cx = 0;
                t_wrap = 0;
            } else if (c == '\n') {
                newline();
            } else if (c == '\b') {
                if (t_cx > 0) t_cx--;
                t_wrap = 0;
            } else if (c == '\t') {
                t_cx = (t_cx / 8 + 1) * 8;
                if (t_cx >= TERM_COLS) {
                    t_cx = TERM_COLS - 1;
                    t_wrap = 1;
                }
            } else if (c == 0x07 || c == 0x0e || c == 0x0f) {
                /* bell / shift-out / shift-in: ignore */
            } else if (c >= 0x20 && c < 0x7f) {
                put_char(c);
            }
            break;
        case PS_ESC:
            if (c == '[') {
                t_ps = PS_CSI;
                t_csi_len = 0;
            } else if (c == ']') {
                t_ps = PS_OSC;
            } else if (c == '(' || c == ')' || c == '*' || c == '+') {
                t_ps = PS_CHARSET;
            } else if (c == 'M') {
                if (t_cy == t_scroll_top)
                    scroll_region_down(t_scroll_top, t_scroll_bot, 1);
                else if (t_cy > 0)
                    t_cy--;
                t_ps = PS_GROUND;
            } else if (c == 'D') {
                newline();
                t_ps = PS_GROUND;
            } else if (c == 'E') {
                t_cx = 0;
                newline();
                t_ps = PS_GROUND;
            } else if (c == '7') {
                t_saved_cx = t_cx;
                t_saved_cy = t_cy;
                t_saved_fg = t_fg;
                t_saved_bg = t_bg;
                t_saved_attr = t_attr;
                t_ps = PS_GROUND;
            } else if (c == '8') {
                t_cx = t_saved_cx;
                t_cy = t_saved_cy;
                t_fg = t_saved_fg;
                t_bg = t_saved_bg;
                t_attr = t_saved_attr;
                t_ps = PS_GROUND;
            } else if (c == 'c') {
                term_reset();
                t_ps = PS_GROUND;
            } else {
                t_ps = PS_GROUND;
            }
            break;
        case PS_CSI:
            if (c >= 0x40 && c <= 0x7e) {
                t_csi[t_csi_len] = '\0';
                csi_exec((char)c);
                t_ps = PS_GROUND;
            } else if (t_csi_len < (int)sizeof(t_csi) - 1) {
                t_csi[t_csi_len++] = (char)c;
            }
            break;
        case PS_OSC:
            if (c == 0x07) {
                t_ps = PS_GROUND;
            } else if (c == 0x1b) {
                t_ps = PS_OSC_ESC;
            }
            break;
        case PS_OSC_ESC:
            t_ps = (c == '\\') ? PS_GROUND : PS_OSC;
            break;
        case PS_CHARSET:
            t_ps = PS_GROUND;
            break;
        default:
            t_ps = PS_GROUND;
            break;
        }
    }
}

/* ---- QNX Screen rendering ----------------------------------------- */

static screen_context_t g_sctx;
static screen_window_t g_swin;
static screen_buffer_t g_sbuf[2];
static unsigned char *g_sptr[2];
static int g_sstride[2];
static int g_snbuf;
static int g_sidx;
static int g_screen_ok;

static int screen_init(void)
{
    screen_display_t disp = NULL;
    int dcount = 0;
    int i;
    int size[2] = {SCR_W, SCR_H};
    int pos[2] = {0, 0};
    int fmt = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
    int zorder = KBD_ZORDER;
    int vis = 1;
    screen_buffer_t bufs[2] = {NULL, NULL};

    {
        const char *z = getenv("OPENENTUNE_TERM_ZORDER");
        if (z != NULL && *z != '\0') {
            int vz = atoi(z);
            if (vz > 0) zorder = vz;
        }
    }

    if (screen_create_context(&g_sctx, SCREEN_APPLICATION_CONTEXT) != 0) {
        fprintf(stderr, "entune-term: screen_create_context failed errno %d\n",
                errno);
        return -1;
    }
    screen_get_context_property_iv(g_sctx, SCREEN_PROPERTY_DISPLAY_COUNT,
                                   &dcount);
    screen_get_context_property_pv(g_sctx, SCREEN_PROPERTY_DISPLAYS,
                                   (void **)&disp);
    if (!disp) {
        fprintf(stderr, "entune-term: no display\n");
        return -1;
    }
    if (screen_create_window(&g_swin, g_sctx) != 0) {
        fprintf(stderr, "entune-term: screen_create_window failed errno %d\n",
                errno);
        return -1;
    }
    screen_set_window_property_iv(g_swin, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(g_swin, SCREEN_PROPERTY_POSITION, pos);
    screen_set_window_property_iv(g_swin, SCREEN_PROPERTY_FORMAT, &fmt);
    screen_set_window_property_iv(g_swin, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(g_swin, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_set_window_property_pv(g_swin, SCREEN_PROPERTY_DISPLAY,
                                  (void **)&disp);
    if (screen_create_window_buffers(g_swin, 2) != 0) {
        fprintf(stderr, "entune-term: screen_create_window_buffers failed\n");
        return -1;
    }
    screen_get_window_property_pv(g_swin, SCREEN_PROPERTY_RENDER_BUFFERS,
                                  (void **)bufs);
    g_snbuf = 0;
    for (i = 0; i < 2; ++i) {
        void *ptr = NULL;
        int stride = 0;
        if (!bufs[i]) continue;
        if (screen_get_buffer_property_pv(bufs[i], SCREEN_PROPERTY_POINTER,
                                          &ptr) != 0 ||
            screen_get_buffer_property_iv(bufs[i], SCREEN_PROPERTY_STRIDE,
                                          &stride) != 0 ||
            !ptr || stride <= 0)
            continue;
        g_sbuf[g_snbuf] = bufs[i];
        g_sptr[g_snbuf] = (unsigned char *)ptr;
        g_sstride[g_snbuf] = stride;
        g_snbuf++;
    }
    if (g_snbuf <= 0) return -1;
    screen_set_window_property_iv(g_swin, SCREEN_PROPERTY_VISIBLE, &vis);
    g_screen_ok = 1;
    return 0;
}

static void screen_close(void)
{
    if (g_sctx) {
        if (g_swin) screen_destroy_window(g_swin);
        screen_destroy_context(g_sctx);
    }
    g_sctx = NULL;
    g_swin = NULL;
    g_screen_ok = 0;
}

static void screen_present(void)
{
    int rect[4] = {0, 0, SCR_W, SCR_H};
    if (!g_screen_ok || g_snbuf <= 0) return;
    screen_post_window(g_swin, g_sbuf[g_sidx], 1, rect, 0);
    g_sidx = (g_sidx + 1) % g_snbuf;
}

static void draw_text(uint32_t *dst, int stride_px, int x, int y,
                      const char *s, int scale, uint32_t color)
{
    int cx = x;
    for (; *s; ++s) {
        const unsigned char *g = oe_term_font_glyph((unsigned char)*s);
        int col, row;
        for (row = 0; row < OE_TERM_FONT_HEIGHT; ++row) {
            unsigned char bits = g[row];
            for (col = 0; col < OE_TERM_FONT_WIDTH; ++col) {
                if ((bits >> (7 - col)) & 1) {
                    int sy, sx;
                    for (sy = 0; sy < scale; ++sy) {
                        uint32_t *d = dst + (y + row * scale + sy) * stride_px +
                                      cx + col * scale;
                        for (sx = 0; sx < scale; ++sx) d[sx] = color;
                    }
                }
            }
        }
        cx += OE_TERM_FONT_WIDTH * scale;
    }
}

static void draw_cell(uint32_t *dst, int stride_px, int x, int y,
                      const struct tcell *cell, int cursor)
{
    uint32_t fg, bg;
    int fg_idx = cell->fg & 15;
    int bg_idx = cell->bg & 15;
    int col, row;
    const unsigned char *g;

    if (cell->attr & 1) fg_idx |= 8; /* VGA bold selects bright foreground */
    if (cell->attr & 2) {
        int tmp = fg_idx;
        fg_idx = bg_idx;
        bg_idx = tmp;
    }
    fg = palette_color(fg_idx);
    bg = palette_color(bg_idx);
    if (bg_idx != 0) {
        oe_fill_rect_bgra(dst, stride_px * 4, SCR_W, SCR_H, x, y, CELL_W,
                          CELL_H, bg);
    }
    if (cell->ch >= 0x20 && cell->ch < 0x7f) {
        g = oe_term_font_glyph(cell->ch);
        for (row = 0; row < OE_TERM_FONT_HEIGHT; ++row) {
            unsigned char bits = g[row];
            for (col = 0; col < OE_TERM_FONT_WIDTH; ++col) {
                if ((bits >> (7 - col)) & 1) {
                    uint32_t *d = dst + (y + row) * stride_px + x + col;
                    *d = fg;
                }
            }
        }
    }
    if (cursor) {
        oe_fill_rect_bgra(dst, stride_px * 4, SCR_W, SCR_H, x + 1,
                          y + CELL_H - 1, CELL_W - 2, 1,
                          bgra(230, 240, 255));
    }
}

static int g_sb_dragging;
static int g_sb_grab;

static void scrollbar_thumb_rect(int *ty, int *th)
{
    int track_h = TERM_ROWS * CELL_H;
    int total = t_sb_count + TERM_ROWS;
    int h = track_h;
    int y;

    if (t_sb_count > 0 && total > 0) {
        h = (track_h * TERM_ROWS) / total;
        if (h < SCROLLBAR_MIN_THUMB) h = SCROLLBAR_MIN_THUMB;
        if (h > track_h) h = track_h;
    }
    y = TERM_Y + track_h - h;
    if (t_sb_count > 0 && track_h > h) {
        long long span = (long long)(track_h - h);
        y = TERM_Y + (int)((long long)(t_sb_count - t_scroll_offset) *
                           span / t_sb_count);
        if (y < TERM_Y) y = TERM_Y;
        if (y > TERM_Y + track_h - h) y = TERM_Y + track_h - h;
    }
    *ty = y;
    *th = h;
}

static void scrollbar_scroll_from_y(int y, int grab)
{
    int ty, th;
    int track_h = TERM_ROWS * CELL_H;
    int max_rel;
    int rel;
    int off;

    scrollbar_thumb_rect(&ty, &th);
    max_rel = track_h - th;
    rel = y - grab - TERM_Y;
    if (rel < 0) rel = 0;
    if (rel > max_rel) rel = max_rel;
    if (t_sb_count <= 0 || max_rel <= 0) {
        t_scroll_offset = 0;
        return;
    }
    off = t_sb_count - (int)((long long)rel * t_sb_count / max_rel);
    if (off < 0) off = 0;
    if (off > t_sb_count) off = t_sb_count;
    t_scroll_offset = off;
}

static void apply_touch_event(int x, int y, int action)
{
    int track_h = TERM_ROWS * CELL_H;
    int in_scrollbar = x >= SCROLLBAR_HIT_X && x < SCR_W &&
                       y >= TERM_Y && y < TERM_Y + track_h;

    if (action == 0) {
        g_sb_dragging = 0;
        if (!in_scrollbar) return;
        {
            int ty, th;
            scrollbar_thumb_rect(&ty, &th);
            if (y >= ty && y < ty + th) {
                g_sb_grab = y - ty;
            } else {
                g_sb_grab = th / 2;
                scrollbar_scroll_from_y(y, g_sb_grab);
                g_dirty = 1;
            }
            g_sb_dragging = 1;
        }
        return;
    }
    if (!g_sb_dragging) return;
    if (action == 2) {
        scrollbar_scroll_from_y(y, g_sb_grab);
        g_dirty = 1;
    } else if (action == 1) {
        scrollbar_scroll_from_y(y, g_sb_grab);
        g_sb_dragging = 0;
        g_dirty = 1;
    }
}

static volatile int g_kbd_connected;

static void render_terminal(void)
{
    int idx, stride_px;
    uint32_t *dst;
    int y, x;
    char status[96];
    char footer[160];
    int history_total = t_sb_count + TERM_ROWS;
    int view_start = history_total - TERM_ROWS - t_scroll_offset;
    uint32_t status_color;

    if (!g_screen_ok) return;
    idx = g_sidx;
    dst = (uint32_t *)g_sptr[idx];
    stride_px = g_sstride[idx] / 4;

    oe_fill_rect_bgra(dst, stride_px * 4, SCR_W, SCR_H, 0, 0, SCR_W, SCR_H,
                      bgra(10, 14, 20));
    oe_fill_rect_bgra(dst, stride_px * 4, SCR_W, SCR_H, 0, 0, SCR_W,
                      HEADER_H, bgra(24, 92, 150));
    draw_text(dst, stride_px, 12, 8, "OPENENTUNE TERMINAL", 1,
              bgra(245, 248, 255));
    if (g_kbd_connected) {
        snprintf(status, sizeof(status), "USB KEYBOARD: READY");
        status_color = bgra(190, 255, 210);
    } else {
        snprintf(status, sizeof(status), "USB KEYBOARD: WAITING");
        status_color = bgra(255, 220, 140);
    }
    draw_text(dst, stride_px,
              SCR_W - 16 - (int)strlen(status) * OE_TERM_FONT_WIDTH, 8,
              status, 1, status_color);

    for (y = 0; y < TERM_ROWS; ++y) {
        int h = view_start + y;
        const struct trow *rowp = NULL;
        if (h >= 0 && h < t_sb_count)
            rowp = sb_at(h);
        else if (h >= t_sb_count && h < history_total)
            rowp = &t_rows[h - t_sb_count];
        for (x = 0; x < TERM_COLS; ++x) {
            struct tcell blank = blank_cell();
            const struct tcell *cp = rowp ? &rowp->cell[x] : &blank;
            int cursor = (t_scroll_offset == 0 && !t_shell_exited &&
                          t_cursor_visible && y == t_cy && x == t_cx);
            draw_cell(dst, stride_px, TERM_X + x * CELL_W,
                      TERM_Y + y * CELL_H, cp, cursor);
        }
    }

    {
        int ty, th;
        int track_h = TERM_ROWS * CELL_H;
        uint32_t thumb_color = g_sb_dragging
                                   ? bgra(185, 230, 255)
                                   : (t_scroll_offset > 0
                                          ? bgra(145, 195, 230)
                                          : bgra(105, 145, 175));
        scrollbar_thumb_rect(&ty, &th);
        oe_fill_rect_bgra(dst, stride_px * 4, SCR_W, SCR_H, SCROLLBAR_X,
                          TERM_Y, SCROLLBAR_W, track_h, bgra(22, 31, 43));
        oe_fill_rect_bgra(dst, stride_px * 4, SCR_W, SCR_H, SCROLLBAR_X,
                          ty, SCROLLBAR_W, th, thumb_color);
    }

    oe_fill_rect_bgra(dst, stride_px * 4, SCR_W, SCR_H, 0, FOOTER_Y, SCR_W,
                      SCR_H - FOOTER_Y, bgra(16, 24, 34));
    if (t_shell_exited)
        snprintf(footer, sizeof(footer),
                 "SHELL EXITED - CTRL-ALT-Q EXIT");
    else if (t_scroll_offset > 0)
        snprintf(footer, sizeof(footer),
                 "SCROLLBACK +%d  PGDN PAGE DOWN  PGUP PAGE UP  "
                 "CTRL-ALT-Q EXIT", t_scroll_offset);
    else
        snprintf(footer, sizeof(footer),
                 "PGUP/PGDN PAGE SCROLL  CTRL-ALT-Q EXIT");
    draw_text(dst, stride_px, 8, FOOTER_Y + 5, footer, 1,
              bgra(150, 175, 198));
    (void)view_start;
    screen_present();
}

/* ---- USB HID keyboard (raw usbdi) --------------------------------- */

struct kbd_event {
    unsigned char usage;
    unsigned char pressed;
    unsigned char mods;
};

static pthread_mutex_t g_kbd_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_usb_cv;
static struct kbd_event g_kbd_q[KBD_QUEUE];
static int g_kbd_q_head, g_kbd_q_tail;
static volatile int g_kbd_stop;
static volatile int g_kbd_gone;
static volatile int g_kbd_attached;
static unsigned char g_kbd_active_path, g_kbd_active_devno;

static usbd_device_instance_t g_inst[64];
static unsigned char g_inst_removed[64];
static unsigned char g_inst_tried[64];
static unsigned g_inst_count;

static void push_key_event(unsigned usage, int pressed, unsigned mods)
{
    int next;
    if (!usage) return;
    pthread_mutex_lock(&g_kbd_mu);
    next = (g_kbd_q_tail + 1) % KBD_QUEUE;
    if (next != g_kbd_q_head) {
        g_kbd_q[g_kbd_q_tail].usage = (unsigned char)usage;
        g_kbd_q[g_kbd_q_tail].pressed = (unsigned char)(pressed ? 1 : 0);
        g_kbd_q[g_kbd_q_tail].mods = (unsigned char)mods;
        g_kbd_q_tail = next;
    }
    pthread_mutex_unlock(&g_kbd_mu);
}

static int pop_key_event(struct kbd_event *out)
{
    int ok = 0;
    pthread_mutex_lock(&g_kbd_mu);
    if (g_kbd_q_head != g_kbd_q_tail) {
        *out = g_kbd_q[g_kbd_q_head];
        g_kbd_q_head = (g_kbd_q_head + 1) % KBD_QUEUE;
        ok = 1;
    }
    pthread_mutex_unlock(&g_kbd_mu);
    return ok;
}

static int key_in_list(const unsigned char *keys, unsigned char k)
{
    int i;
    for (i = 0; i < 6; ++i)
        if (keys[i] == k) return 1;
    return 0;
}

static void handle_boot_report(const unsigned char *r, unsigned n,
                               unsigned char *last_keys)
{
    unsigned char mods;
    unsigned char keys[6];
    unsigned char old[6];
    int i;

    if (n < 8) return;
    mods = r[0];
    memcpy(keys, r + 2, 6);
    memcpy(old, last_keys, 6);

    /* ErrorRollOver/PostFail/ErrorUndefined are not key usages. */
    for (i = 0; i < 6; ++i)
        if (keys[i] >= 1 && keys[i] <= 3) {
            memcpy(last_keys, keys, 6);
            return;
        }

    for (i = 0; i < 6; ++i)
        if (old[i] && !key_in_list(keys, old[i]))
            push_key_event(old[i], 0, mods);
    for (i = 0; i < 6; ++i)
        if (keys[i] && !key_in_list(old, keys[i]))
            push_key_event(keys[i], 1, mods);
    memcpy(last_keys, keys, 6);
}

static void kbd_inserted(struct usbd_connection *c,
                         usbd_device_instance_t *d)
{
    (void)c;
    pthread_mutex_lock(&g_kbd_mu);
    if (g_inst_count < sizeof(g_inst) / sizeof(g_inst[0])) {
        g_inst[g_inst_count] = *d;
        g_inst_removed[g_inst_count] = 0;
        g_inst_tried[g_inst_count] = 0;
        g_inst_count++;
    }
    pthread_cond_broadcast(&g_usb_cv);
    pthread_mutex_unlock(&g_kbd_mu);
}

static void kbd_removed(struct usbd_connection *c,
                        usbd_device_instance_t *d)
{
    unsigned i;
    (void)c;
    pthread_mutex_lock(&g_kbd_mu);
    for (i = 0; i < g_inst_count; ++i) {
        if (g_inst[i].path == d->path && g_inst[i].devno == d->devno)
            g_inst_removed[i] = 1;
    }
    if (g_kbd_attached && d->path == g_kbd_active_path &&
        d->devno == g_kbd_active_devno)
        g_kbd_gone = 1;
    pthread_cond_broadcast(&g_usb_cv);
    pthread_mutex_unlock(&g_kbd_mu);
}

struct kbd_pipe {
    struct usbd_pipe *pipe;
    struct usbd_urb *urb;
    unsigned char *buf;
    unsigned size;
    pthread_mutex_t mu;
    int done;
    unsigned status;
    unsigned actual;
};

static void kbd_done(struct usbd_urb *urb, struct usbd_pipe *pipe, void *arg)
{
    struct kbd_pipe *kp = (struct kbd_pipe *)arg;
    unsigned status = 0, actual = 0;
    (void)pipe;
    usbd_urb_status(urb, &status, &actual);
    pthread_mutex_lock(&kp->mu);
    kp->status = status;
    kp->actual = actual;
    kp->done = 1;
    pthread_mutex_unlock(&kp->mu);
}

static int find_kbd_interface(struct usbd_device *dev, unsigned *cfg_out,
                              unsigned *ifc_out)
{
    unsigned cfg, ifc;
    int best_score = -1;
    unsigned best_cfg = 0, best_ifc = 0;
    struct usbd_desc_node *node;

    for (cfg = 1; cfg <= 16; ++cfg) {
        usbd_configuration_descriptor_t *cd =
            usbd_configuration_descriptor(dev, (unsigned char)cfg, &node);
        if (!cd) continue;
        for (ifc = 0; ifc < (unsigned)cd->bNumInterfaces && ifc < 16; ++ifc) {
            usbd_interface_descriptor_t *id =
                usbd_interface_descriptor(dev, (unsigned char)cfg,
                                          (unsigned char)ifc, 0, &node);
            struct usbd_desc_node *inode = NULL, *enode;
            usbd_descriptors_t *e;
            int k, has_in = 0;
            if (!id || id->bInterfaceClass != 3) continue;
            if (id->bInterfaceProtocol == 2) continue; /* mouse */
            if (!usbd_interface_descriptor(dev, (unsigned char)cfg,
                                           (unsigned char)ifc, 0, &inode))
                continue;
            for (k = 0; (e = usbd_parse_descriptors(dev, inode,
                                                    USB_DESC_ENDPOINT, k,
                                                    &enode)) != NULL; ++k) {
                if ((e->endpoint.bmAttributes & 3) == 3 &&
                    (e->endpoint.bEndpointAddress & 0x80)) {
                    has_in = 1;
                    break;
                }
            }
            if (!has_in) continue;
            {
                int score = (id->bInterfaceProtocol == 1) ? 10 : 1;
                if (score > best_score) {
                    best_score = score;
                    best_cfg = cfg;
                    best_ifc = ifc;
                }
            }
        }
    }
    if (best_score < 0) return -1;
    *cfg_out = best_cfg;
    *ifc_out = best_ifc;
    return 0;
}

static int open_kbd_pipe(struct usbd_device *dev, unsigned cfg, unsigned ifc,
                         struct usbd_pipe **pipe_out, unsigned *size_out)
{
    struct usbd_desc_node *inode = NULL, *enode;
    usbd_descriptors_t *e;
    int k, rc;
    *pipe_out = NULL;
    if (!usbd_interface_descriptor(dev, (unsigned char)cfg,
                                   (unsigned char)ifc, 0, &inode))
        return -1;
    for (k = 0; (e = usbd_parse_descriptors(dev, inode, USB_DESC_ENDPOINT, k,
                                            &enode)) != NULL; ++k) {
        if ((e->endpoint.bmAttributes & 3) == 3 &&
            (e->endpoint.bEndpointAddress & 0x80)) {
            rc = usbd_open_pipe(dev, e, pipe_out);
            if (rc != EOK) {
                fprintf(stderr, "entune-term: open interrupt pipe: %s\n",
                        strerror(rc));
                return -1;
            }
            *size_out = e->endpoint.wMaxPacketSize & 0x7ff;
            if (*size_out < 8) *size_out = 8;
            if (*size_out > 64) *size_out = 64;
            return 0;
        }
    }
    return -1;
}

static void hid_set_boot_protocol(struct usbd_device *dev, unsigned ifc)
{
    struct usbd_desc_node *node = NULL;
    usbd_descriptors_t *d;
    struct usbd_pipe *pipe = NULL;
    struct usbd_urb *urb = NULL;
    unsigned char *buf = NULL;
    int rc;
    d = usbd_parse_descriptors(dev, 0, USB_DESC_DEVICE, 0, &node);
    if (!d) return;
    if (usbd_open_pipe(dev, d, &pipe) != EOK) return;
    urb = usbd_alloc_urb(0);
    buf = (unsigned char *)usbd_alloc(8);
    if (!urb || !buf) goto out;
    memset(buf, 0, 8);
    /* HID SET_PROTOCOL (0): boot protocol */
    usbd_setup_vendor(urb, URB_DIR_OUT, 0x0b, 0x21, 0, (unsigned short)ifc,
                      buf, 0);
    rc = usbd_io(urb, pipe, NULL, NULL, 1000);
    if (rc != EOK)
        term_log("entune-term: HID SET_PROTOCOL failed: %s\n",
                 strerror(rc));
out:
    if (urb) usbd_free_urb(urb);
    if (buf) usbd_free(buf);
    if (pipe) usbd_close_pipe(pipe);
}

static int candidate_ok(const usbd_device_instance_t *d)
{
    unsigned cls = d->ident.dclass;
    if (d->ident.vendor == 0x05ac) return 0; /* Apple phone/accessory */
    if (cls == 0x09 || cls == 0x08 || cls == 0x01 || cls == 0x02 ||
        cls == 0x0b || cls == 0x0e)
        return 0;
    return cls == 3 || cls == 0 || cls == USBD_CONNECT_WILDCARD;
}

static void *usb_thread(void *arg)
{
    struct usbd_connection *conn = NULL;
    usbd_connect_parm_t parm;
    usbd_funcs_t funcs;
    usbd_device_ident_t ident;
    int rc;
    (void)arg;

    memset(&parm, 0, sizeof(parm));
    memset(&funcs, 0, sizeof(funcs));
    memset(&ident, 0, sizeof(ident));
    ident.vendor = USBD_CONNECT_WILDCARD;
    ident.device = USBD_CONNECT_WILDCARD;
    ident.dclass = USBD_CONNECT_WILDCARD;
    ident.subclass = USBD_CONNECT_WILDCARD;
    ident.protocol = USBD_CONNECT_WILDCARD;
    funcs.nentries = _USBDI_NFUNCS;
    funcs.insertion = kbd_inserted;
    funcs.removal = kbd_removed;
    parm.vusb = USB_VERSION;
    parm.vusbd = USBD_VERSION;
    parm.ident = &ident;
    parm.funcs = &funcs;
    parm.connect_wait = 1;
    rc = usbd_connect(&parm, &conn);
    if (rc != EOK) {
        term_log("entune-term: usbd_connect failed: %s (%d)\n",
                 strerror(rc), rc);
        return NULL;
    }

    while (!g_kbd_stop) {
        int idx = -1;
        unsigned i;
        usbd_device_instance_t inst;
        struct usbd_device *dev = NULL;
        unsigned cfg = 0, ifc = 0;
        struct usbd_pipe *pipe = NULL;
        unsigned ibuf_size = 8;
        struct kbd_pipe *kp = NULL;
        unsigned char last_keys[6] = {0, 0, 0, 0, 0, 0};

        pthread_mutex_lock(&g_kbd_mu);
        for (i = 0; i < g_inst_count; ++i) {
            if (g_inst_removed[i] || g_inst_tried[i]) continue;
            if (!candidate_ok(&g_inst[i])) {
                g_inst_tried[i] = 1;
                continue;
            }
            idx = (int)i;
            g_inst_tried[i] = 1;
            inst = g_inst[i];
            break;
        }
        pthread_mutex_unlock(&g_kbd_mu);
        if (idx < 0) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += 0;
            ts.tv_nsec += 100000000L;
            if (ts.tv_nsec >= 1000000000L) {
                ts.tv_sec++;
                ts.tv_nsec -= 1000000000L;
            }
            pthread_mutex_lock(&g_kbd_mu);
            pthread_cond_timedwait(&g_usb_cv, &g_kbd_mu, &ts);
            pthread_mutex_unlock(&g_kbd_mu);
            continue;
        }

        rc = usbd_attach(conn, &inst, 0, &dev);
        if (rc != EOK || !dev) {
            continue;
        }

        if (find_kbd_interface(dev, &cfg, &ifc) != 0) {
            usbd_detach(dev);
            continue;
        }
        if ((inst.config != 0 && inst.config != cfg) ||
            (inst.iface != 0 && inst.iface != ifc) ||
            inst.config == 0) {
            usbd_detach(dev);
            dev = NULL;
            {
                usbd_device_instance_t i2 = inst;
                i2.config = cfg;
                i2.iface = ifc;
                i2.alternate = 0;
                rc = usbd_attach(conn, &i2, 0, &dev);
            }
            if (rc != EOK || !dev) {
                dev = NULL;
                continue;
            }
            if (find_kbd_interface(dev, &cfg, &ifc) != 0) {
                usbd_detach(dev);
                continue;
            }
        }

        /* Make sure the attached interface really is the keyboard. */
        {
            struct usbd_desc_node *n = NULL;
            usbd_interface_descriptor_t *id =
                usbd_interface_descriptor(dev, (unsigned char)cfg,
                                          (unsigned char)ifc, 0, &n);
            if (!id || id->bInterfaceClass != 3) {
                usbd_detach(dev);
                continue;
            }
        }
        rc = usbd_select_config(dev, (unsigned char)cfg);
        if (rc != EOK)
            term_log("entune-term: select config %u failed: %s\n",
                     cfg, strerror(rc));
        rc = usbd_select_interface(dev, (unsigned char)ifc, 0);
        if (rc != EOK)
            term_log("entune-term: select interface %u failed: %s\n",
                     ifc, strerror(rc));
        hid_set_boot_protocol(dev, ifc);
        if (open_kbd_pipe(dev, cfg, ifc, &pipe, &ibuf_size) != 0) {
            usbd_detach(dev);
            continue;
        }

        kp = (struct kbd_pipe *)calloc(1, sizeof(*kp));
        if (!kp) {
            usbd_close_pipe(pipe);
            usbd_detach(dev);
            continue;
        }
        kp->pipe = pipe;
        kp->size = ibuf_size;
        kp->buf = (unsigned char *)usbd_alloc(ibuf_size);
        kp->urb = usbd_alloc_urb(0);
        pthread_mutex_init(&kp->mu, NULL);
        if (!kp->buf || !kp->urb) {
            if (kp->urb) usbd_free_urb(kp->urb);
            if (kp->buf) usbd_free(kp->buf);
            pthread_mutex_destroy(&kp->mu);
            free(kp);
            usbd_close_pipe(pipe);
            usbd_detach(dev);
            continue;
        }

        pthread_mutex_lock(&g_kbd_mu);
        g_kbd_attached = 1;
        g_kbd_gone = 0;
        g_kbd_active_path = inst.path;
        g_kbd_active_devno = inst.devno;
        g_kbd_connected = 1;
        g_dirty = 1;
        pthread_mutex_unlock(&g_kbd_mu);
        term_log("entune-term: USB keyboard ready path=%u dev=%u\n",
                 (unsigned)inst.path, (unsigned)inst.devno);
        {
            unsigned j;
            pthread_mutex_lock(&g_kbd_mu);
            for (j = 0; j < g_inst_count; ++j)
                if (g_inst[j].path == inst.path &&
                    g_inst[j].devno == inst.devno)
                    g_inst_tried[j] = 1;
            pthread_mutex_unlock(&g_kbd_mu);
        }

        while (!g_kbd_stop && !g_kbd_gone) {
            int done;
            pthread_mutex_lock(&kp->mu);
            kp->done = 0;
            kp->status = 0;
            kp->actual = 0;
            pthread_mutex_unlock(&kp->mu);
            usbd_setup_interrupt(kp->urb, URB_DIR_IN | URB_SHORT_XFER_OK,
                                 kp->buf, kp->size);
            rc = usbd_io(kp->urb, kp->pipe, kbd_done, kp,
                         USBD_TIME_INFINITY);
            if (rc != EOK) {
                term_log("entune-term: interrupt read failed: %s (%d)\n",
                         strerror(rc), rc);
                usleep(10000);
                break;
            }
            for (;;) {
                pthread_mutex_lock(&kp->mu);
                done = kp->done;
                pthread_mutex_unlock(&kp->mu);
                if (done) break;
                if (g_kbd_stop || g_kbd_gone) {
                    usbd_abort_pipe(kp->pipe);
                    {
                        int waited = 0;
                        while (waited < 1000) {
                            pthread_mutex_lock(&kp->mu);
                            done = kp->done;
                            pthread_mutex_unlock(&kp->mu);
                            if (done) break;
                            usleep(1000);
                            waited++;
                        }
                    }
                    break;
                }
                usleep(2000);
            }
            if (g_kbd_stop || g_kbd_gone)
                break;
            pthread_mutex_lock(&kp->mu);
            if (kp->done && kp->actual >= 8)
                handle_boot_report(kp->buf, kp->actual, last_keys);
            pthread_mutex_unlock(&kp->mu);
        }

        pthread_mutex_lock(&g_kbd_mu);
        g_kbd_connected = 0;
        g_kbd_attached = 0;
        int gone = g_kbd_gone;
        g_kbd_gone = 0;
        g_dirty = 1;
        pthread_mutex_unlock(&g_kbd_mu);
        if (!g_kbd_stop)
            term_log("entune-term: USB keyboard disconnected\n");

        if (!gone && !g_kbd_stop)
            usbd_abort_pipe(pipe);
        {
            int waited = 0;
            int done = 0;
            while (waited < 2000) {
                pthread_mutex_lock(&kp->mu);
                done = kp->done;
                pthread_mutex_unlock(&kp->mu);
                if (done) break;
                usleep(1000);
                waited++;
            }
            if (done) {
                usbd_free_urb(kp->urb);
                usbd_free(kp->buf);
                pthread_mutex_destroy(&kp->mu);
                free(kp);
            }
            /* If the transfer never completed, leak kp/urb/buf rather than
             * letting a late io-usb callback touch freed memory. */
            /* On unplug io-usb owns the pipe cleanup; avoid double-closing a
             * removed device's pipe. */
            if (!gone) {
                if (!g_kbd_stop)
                    usbd_close_pipe(pipe);
                if (dev) usbd_detach(dev);
            }
        }
    }

    usbd_disconnect(conn);
    return NULL;
}

/* ---- platform touch input (scrollbar) ------------------------------ */

#define IPC_MAGIC 0x4e45504fu
#define IPC_VERSION 1u
#define IPC_MAX_PAYLOAD (2u * 1024u * 1024u)
#define IPC_MSG_HELLO 1
#define IPC_MSG_HELLO_ACK 2
#define IPC_MSG_TOUCH_ATTACH 11
#define IPC_MSG_TOUCH_EVENT 13
#define IPC_MSG_SERVER_SHUTDOWN 22

struct ipc_header {
    uint32_t magic;
    uint16_t type;
    uint16_t flags;
    uint32_t length;
    uint32_t seq;
};

struct ipc_hello {
    uint32_t version;
    uint32_t pid;
    char app[32];
};

struct ipc_touch_event {
    int32_t x;
    int32_t y;
    int32_t action;
};

#define TOUCH_QUEUE 64

struct touch_event {
    int x;
    int y;
    int action;
};

static pthread_mutex_t g_touch_mu = PTHREAD_MUTEX_INITIALIZER;
static struct touch_event g_touch_q[TOUCH_QUEUE];
static int g_touch_q_head, g_touch_q_tail;
static int g_touch_fd = -1;

static void push_touch_event(int x, int y, int action)
{
    int next;
    pthread_mutex_lock(&g_touch_mu);
    next = (g_touch_q_tail + 1) % TOUCH_QUEUE;
    if (next == g_touch_q_head)
        g_touch_q_head = (g_touch_q_head + 1) % TOUCH_QUEUE;
    g_touch_q[g_touch_q_tail].x = x;
    g_touch_q[g_touch_q_tail].y = y;
    g_touch_q[g_touch_q_tail].action = action;
    g_touch_q_tail = next;
    pthread_mutex_unlock(&g_touch_mu);
}

static int pop_touch_event(struct touch_event *out)
{
    int ok = 0;
    pthread_mutex_lock(&g_touch_mu);
    if (g_touch_q_head != g_touch_q_tail) {
        *out = g_touch_q[g_touch_q_head];
        g_touch_q_head = (g_touch_q_head + 1) % TOUCH_QUEUE;
        ok = 1;
    }
    pthread_mutex_unlock(&g_touch_mu);
    return ok;
}

static void process_touch_events(void)
{
    struct touch_event ev;
    while (pop_touch_event(&ev))
        apply_touch_event(ev.x, ev.y, ev.action);
}

static int touch_write_all(int fd, const void *buf, size_t len)
{
    const unsigned char *p = (const unsigned char *)buf;
    while (len > 0) {
        ssize_t n = send(fd, p, len, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static int touch_read_all(int fd, void *buf, size_t len)
{
    unsigned char *p = (unsigned char *)buf;
    while (len > 0) {
        ssize_t n = recv(fd, p, len, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static int touch_send_frame(int fd, uint16_t type, uint32_t seq,
                            const void *payload, uint32_t len)
{
    struct ipc_header h;
    h.magic = IPC_MAGIC;
    h.type = type;
    h.flags = 0;
    h.length = len;
    h.seq = seq;
    if (touch_write_all(fd, &h, sizeof(h)) != 0) return -1;
    if (len > 0 && touch_write_all(fd, payload, len) != 0) return -1;
    return 0;
}

static int touch_read_frame(int fd, struct ipc_header *h,
                            unsigned char *payload, size_t cap)
{
    if (touch_read_all(fd, h, sizeof(*h)) != 0) return -1;
    if (h->magic != IPC_MAGIC || h->length > IPC_MAX_PAYLOAD) return -1;
    if (h->length <= cap) {
        if (h->length > 0 &&
            touch_read_all(fd, payload, h->length) != 0)
            return -1;
    } else {
        unsigned char tmp[256];
        uint32_t left = h->length;
        while (left > 0) {
            uint32_t chunk = left < sizeof(tmp) ? left : sizeof(tmp);
            if (touch_read_all(fd, tmp, chunk) != 0) return -1;
            left -= chunk;
        }
    }
    return 0;
}

static void touch_retry_wait(int ms)
{
    int i;
    for (i = 0; i < ms / 50 && !g_kbd_stop; ++i) usleep(50000);
}

static void stop_touch_io(void)
{
    pthread_mutex_lock(&g_touch_mu);
    if (g_touch_fd >= 0) shutdown(g_touch_fd, SHUT_RDWR);
    pthread_mutex_unlock(&g_touch_mu);
}

static void *touch_thread(void *arg)
{
    int logged = 0;
    (void)arg;

    while (!g_kbd_stop) {
        int fd;
        const char *env;
        const char *path;
        struct sockaddr_un addr;
        struct ipc_hello hello;

        fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) {
            touch_retry_wait(500);
            continue;
        }
        env = getenv("OPENENTUNE_SOCKET");
        path = (env != NULL && *env != '\0') ? env
                                             : "/tmp/openentune-platform.sock";
        memset(&addr, 0, sizeof(addr));
        addr.sun_family = AF_UNIX;
        snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
        if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
            close(fd);
            touch_retry_wait(500);
            continue;
        }
        pthread_mutex_lock(&g_touch_mu);
        g_touch_fd = fd;
        pthread_mutex_unlock(&g_touch_mu);
        if (g_kbd_stop) {
            close(fd);
            pthread_mutex_lock(&g_touch_mu);
            if (g_touch_fd == fd) g_touch_fd = -1;
            pthread_mutex_unlock(&g_touch_mu);
            break;
        }

        memset(&hello, 0, sizeof(hello));
        hello.version = IPC_VERSION;
        hello.pid = (uint32_t)getpid();
        snprintf(hello.app, sizeof(hello.app), "%s", "entune-term");
        if (touch_send_frame(fd, IPC_MSG_HELLO, 1, &hello,
                             (uint32_t)sizeof(hello)) == 0) {
            struct ipc_header h;
            unsigned char payload[256];
            int acked = 0;
            while (!g_kbd_stop) {
                if (touch_read_frame(fd, &h, payload, sizeof(payload)) != 0)
                    break;
                if (h.type == IPC_MSG_HELLO_ACK) {
                    acked = 1;
                    break;
                }
                if (h.type == IPC_MSG_SERVER_SHUTDOWN) break;
            }
            if (acked && !g_kbd_stop &&
                touch_send_frame(fd, IPC_MSG_TOUCH_ATTACH, 1, NULL, 0) == 0) {
                if (!logged) {
                    term_log("entune-term: touch connected\n");
                    logged = 1;
                }
                while (!g_kbd_stop) {
                    if (touch_read_frame(fd, &h, payload, sizeof(payload)) != 0)
                        break;
                    if (h.type == IPC_MSG_TOUCH_EVENT &&
                        h.length >= (uint32_t)sizeof(struct ipc_touch_event) &&
                        h.length <= (uint32_t)sizeof(payload)) {
                        struct ipc_touch_event ev;
                        memcpy(&ev, payload, sizeof(ev));
                        push_touch_event((int)ev.x, (int)ev.y, (int)ev.action);
                    } else if (h.type == IPC_MSG_SERVER_SHUTDOWN) {
                        break;
                    }
                }
            }
        }
        pthread_mutex_lock(&g_touch_mu);
        if (g_touch_fd == fd) g_touch_fd = -1;
        pthread_mutex_unlock(&g_touch_mu);
        shutdown(fd, SHUT_RDWR);
        close(fd);
        if (!g_kbd_stop) touch_retry_wait(300);
    }
    return NULL;
}

/* ---- key mapping --------------------------------------------------- */

static int shift_down(unsigned mods)
{
    return (mods & 0x22) != 0;
}

static int ctrl_down(unsigned mods)
{
    return (mods & 0x11) != 0;
}

static int alt_down(unsigned mods)
{
    return (mods & 0x44) != 0;
}

static int append_bytes(char *out, int n, int cap, const char *s)
{
    while (*s && n < cap) out[n++] = *s++;
    return n;
}

static int map_key(unsigned usage, unsigned mods, char *out, int cap,
                   int *repeatable)
{
    int shift = shift_down(mods);
    int ctrl = ctrl_down(mods);
    int alt = alt_down(mods);
    int n = 0;
    char c = 0;

    *repeatable = 0;
    if (usage >= 0x04 && usage <= 0x1d) {
        int idx = (int)(usage - 0x04);
        c = (char)('a' + idx);
        if (shift ^ t_caps) c = (char)(c - 'a' + 'A');
        if (ctrl) {
            out[n++] = (char)(0x01 + idx);
            return n;
        }
        if (alt) out[n++] = 0x1b;
        out[n++] = c;
        *repeatable = 1;
        return n;
    }
    if (usage >= 0x1e && usage <= 0x27) {
        static const char *normal = "1234567890";
        static const char *shifted = "!@#$%^&*()";
        int idx = (int)(usage - 0x1e);
        if (alt) out[n++] = 0x1b;
        out[n++] = shift ? shifted[idx] : normal[idx];
        *repeatable = 1;
        return n;
    }
    switch (usage) {
    case 0x28: out[n++] = '\r'; *repeatable = 1; return n;
    case 0x29: out[n++] = 0x1b; return n;
    case 0x2a: out[n++] = 0x7f; *repeatable = 1; return n;
    case 0x2b:
        if (shift) return append_bytes(out, n, cap, "\033[Z");
        out[n++] = '\t';
        return n;
    case 0x2c:
        out[n++] = ctrl ? 0 : ' ';
        *repeatable = !ctrl;
        return n;
    case 0x2d: c = shift ? '_' : '-'; break;
    case 0x2e: c = shift ? '+' : '='; break;
    case 0x2f: c = shift ? '{' : '['; break;
    case 0x30: c = shift ? '}' : ']'; break;
    case 0x31: c = shift ? '|' : '\\'; break;
    case 0x32: /* non-US # */ c = shift ? '~' : '#'; break;
    case 0x33: c = shift ? ':' : ';'; break;
    case 0x34: c = shift ? '"' : '\''; break;
    case 0x35: c = shift ? '~' : '`'; break;
    case 0x36: c = shift ? '<' : ','; break;
    case 0x37: c = shift ? '>' : '.'; break;
    case 0x38: c = shift ? '?' : '/'; break;
    case 0x39: return 0; /* Caps Lock handled in main */
    case 0x3a: return append_bytes(out, n, cap, "\033OP");
    case 0x3b: return append_bytes(out, n, cap, "\033OQ");
    case 0x3c: return append_bytes(out, n, cap, "\033OR");
    case 0x3d: return append_bytes(out, n, cap, "\033OS");
    case 0x3e: return append_bytes(out, n, cap, "\033[15~");
    case 0x3f: return append_bytes(out, n, cap, "\033[17~");
    case 0x40: return append_bytes(out, n, cap, "\033[18~");
    case 0x41: return append_bytes(out, n, cap, "\033[19~");
    case 0x42: return append_bytes(out, n, cap, "\033[20~");
    case 0x43: return append_bytes(out, n, cap, "\033[21~");
    case 0x44: return append_bytes(out, n, cap, "\033[23~");
    case 0x45: return append_bytes(out, n, cap, "\033[24~");
    case 0x49: return append_bytes(out, n, cap, "\033[2~");
    case 0x4a: return append_bytes(out, n, cap, "\033[H");
    case 0x4b: return append_bytes(out, n, cap, "\033[5~");
    case 0x4c: return append_bytes(out, n, cap, "\033[3~");
    case 0x4d: return append_bytes(out, n, cap, "\033[F");
    case 0x4e: return append_bytes(out, n, cap, "\033[6~");
    case 0x4f: return append_bytes(out, n, cap, "\033[C");
    case 0x50: return append_bytes(out, n, cap, "\033[D");
    case 0x51: return append_bytes(out, n, cap, "\033[B");
    case 0x52: return append_bytes(out, n, cap, "\033[A");
    default:
        return 0;
    }
    if (ctrl) {
        if (c == '\\') c = 0x1c;
        else if (c == ']') c = 0x1d;
        else if (c == '^') c = 0x1e;
        else if (c == '_') c = 0x1f;
        else if (c >= '@' && c <= '_') c = (char)(c - '@');
        else if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 1);
    }
    if (alt) out[n++] = 0x1b;
    out[n++] = c;
    *repeatable = 1;
    return n;
}

/* ---- PTY and event loop ------------------------------------------- */

static pid_t g_shell_pid = -1;
static int g_master = -1;

static int spawn_devc_pty(void)
{
    pid_t p = fork();
    if (p == 0) {
        execl("/proc/boot/devc-pty", "devc-pty", (char *)NULL);
        _exit(127);
    }
    return p > 0 ? 0 : -1;
}

static void close_extra_fds(void)
{
    int fd;
    for (fd = 3; fd < 1024; ++fd) close(fd);
}

static pid_t start_shell(int *master_out)
{
    struct winsize ws;
    int master = -1;
    pid_t pid;
    int tries;

    memset(&ws, 0, sizeof(ws));
    ws.ws_row = TERM_ROWS;
    ws.ws_col = TERM_COLS;
    ws.ws_xpixel = 800;
    ws.ws_ypixel = 480;

    for (tries = 0; tries < 2; ++tries) {
        pid = forkpty(&master, NULL, NULL, &ws);
        if (pid >= 0) break;
        if (tries == 0) {
            spawn_devc_pty();
            usleep(200000);
        }
    }
    if (pid < 0) {
        fprintf(stderr, "entune-term: forkpty failed: %s\n", strerror(errno));
        return -1;
    }
    if (pid == 0) {
        close_extra_fds();
        setenv("TERM", "xterm", 1);
        setenv("COLORTERM", "truecolor", 1);
        mkdir("/tmp/root", 0777);
        if (access("/tmp/root", W_OK) == 0) {
            setenv("HOME", "/tmp/root", 1);
            (void)chdir("/tmp/root");
        } else {
            setenv("HOME", "/", 1);
        }
        setenv("PATH", "/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/fs/sd0:/fs/sd0/cmd", 1);
        /* PD KSH expands PS1 as a command substitution; backticks are used
         * because this pdksh cannot parse a case statement inside $(...). */
        setenv("PS1",
               "`d=$PWD; case $d in \"$HOME\") d=\"~\";; "
               "\"$HOME\"/*) d=\"~/${d#$HOME/}\";; esac; "
               "print -n -- \"$d\"`# ", 1);
        execl("/proc/boot/ksh", "ksh", "-i", (char *)NULL);
        execl("/proc/boot/sh", "sh", "-i", (char *)NULL);
        execl("/bin/sh", "sh", "-i", (char *)NULL);
        fprintf(stderr, "entune-term: no shell found\r\n");
        _exit(127);
    }
    *master_out = master;
    return pid;
}

static void stop_shell(void)
{
    if (g_master >= 0) {
        close(g_master);
        g_master = -1;
    }
    if (g_shell_pid > 0) {
        kill(g_shell_pid, SIGHUP);
        waitpid(g_shell_pid, NULL, 0);
        g_shell_pid = -1;
    }
}

static void write_pty(const char *buf, int len)
{
    int off = 0;
    if (g_master < 0 || len <= 0) return;
    while (off < len) {
        ssize_t n = write(g_master, buf + off, (size_t)(len - off));
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN) {
                usleep(10000);
                continue;
            }
            return;
        }
        if (n == 0) return;
        off += (int)n;
    }
}

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int g_rep_active;
static unsigned g_rep_usage, g_rep_mods;
static long long g_rep_next;

static void handle_key_press(unsigned usage, unsigned mods)
{
    char out[32];
    int n, repeatable = 0;
    int ctrl = ctrl_down(mods);
    int alt = alt_down(mods);

    if (ctrl && alt && usage == 0x14) { /* Ctrl-Alt-Q */
        g_kbd_stop = 1;
        return;
    }
    if (usage == 0x4b) { /* PageUp */
        t_scroll_offset += TERM_ROWS;
        if (t_scroll_offset > t_sb_count) t_scroll_offset = t_sb_count;
        g_dirty = 1;
        return;
    }
    if (usage == 0x4e) { /* PageDown */
        t_scroll_offset -= TERM_ROWS;
        if (t_scroll_offset < 0) t_scroll_offset = 0;
        g_dirty = 1;
        return;
    }
    if (usage == 0x39) { /* Caps Lock */
        t_caps = !t_caps;
        return;
    }
    if (t_scroll_offset != 0) {
        t_scroll_offset = 0;
        g_dirty = 1;
    }
    n = map_key(usage, mods, out, (int)sizeof(out), &repeatable);
    if (n > 0) {
        write_pty(out, n);
        if (repeatable) {
            g_rep_active = 1;
            g_rep_usage = usage;
            g_rep_mods = mods;
            g_rep_next = now_ms() + 400;
        }
    }
}

static void process_keys(void)
{
    struct kbd_event ev;
    while (pop_key_event(&ev)) {
        if (ev.pressed) {
            handle_key_press(ev.usage, ev.mods);
        } else if (g_rep_active && ev.usage == g_rep_usage) {
            g_rep_active = 0;
        }
    }
    if (g_rep_active && !g_kbd_stop && now_ms() >= g_rep_next) {
        char out[32];
        int repeatable = 0;
        int n = map_key(g_rep_usage, g_rep_mods, out, (int)sizeof(out),
                        &repeatable);
        if (n > 0) write_pty(out, n);
        g_rep_next = now_ms() + 50;
    }
}

static void on_signal(int sig)
{
    (void)sig;
    g_kbd_stop = 1;
}

int main(int argc, char **argv)
{
    struct sigaction sa;
    int last_render = 0;
    (void)argc;
    (void)argv;

    signal(SIGPIPE, SIG_IGN);
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);

    memset(&g_kbd_q, 0, sizeof(g_kbd_q));
    pthread_cond_init(&g_usb_cv, NULL);

    term_reset();
    g_shell_pid = start_shell(&g_master);
    if (g_shell_pid < 0) {
        term_log("entune-term: cannot start shell\n");
        return 1;
    }
    if (screen_init() != 0) {
        term_log("entune-term: screen init failed\n");
        stop_shell();
        return 1;
    }

    {
        pthread_t usb_tid;
        pthread_t touch_tid;
        int usb_started = 0;
        int touch_started = 0;
        if (pthread_create(&usb_tid, NULL, usb_thread, NULL) == 0)
            usb_started = 1;
        else
            term_log("entune-term: cannot start USB thread\n");
        if (pthread_create(&touch_tid, NULL, touch_thread, NULL) == 0)
            touch_started = 1;
        else
            term_log("entune-term: cannot start touch thread\n");

        while (!g_kbd_stop) {
            struct pollfd pfd;
            int pr;
            process_touch_events();
            process_keys();
            if (g_master >= 0) {
                pfd.fd = g_master;
                pfd.events = POLLIN;
                pfd.revents = 0;
                pr = poll(&pfd, 1, 20);
            } else {
                pr = 0;
                usleep(20000);
            }
            if (pr > 0 && (pfd.revents & (POLLIN | POLLHUP | POLLERR))) {
                unsigned char buf[4096];
                ssize_t n = read(g_master, buf, sizeof(buf));
                if (n > 0) {
                    term_feed(buf, (size_t)n);
                    g_dirty = 1;
                } else if (n == 0 || (n < 0 && errno != EINTR &&
                                       errno != EAGAIN)) {
                    t_shell_exited = 1;
                    g_dirty = 1;
                    close(g_master);
                    g_master = -1;
                }
            }
            if (g_shell_pid > 0) {
                int st;
                pid_t r = waitpid(g_shell_pid, &st, WNOHANG);
                if (r == g_shell_pid && !t_shell_exited) {
                    t_shell_exited = 1;
                    g_dirty = 1;
                }
            }
            {
                int now = (int)now_ms();
                if (g_dirty && now - last_render >= 16) {
                    render_terminal();
                    last_render = now;
                    g_dirty = 0;
                }
            }
        }
        g_kbd_stop = 1;
        pthread_cond_broadcast(&g_usb_cv);
        stop_touch_io();
        if (usb_started) pthread_join(usb_tid, NULL);
        if (touch_started) pthread_join(touch_tid, NULL);
    }

    stop_shell();
    screen_close();
    return 0;
}
