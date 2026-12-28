/* entune-menu: fullscreen stock-unit USB menu for the 13.5CY head unit.
 *
 * Launched from a USB flash drive by HfofshbSnnk.ti (decoded by stock
 * start.sh).  The menu draws an 800x480 Screen overlay above the stock HMI
 * and reads panel touch through ACUA, temporarily taking touch away from the
 * native listeners and restoring them on exit.
 *
 * Current actions:
 *   - Backup unit: runs backup.sh from the USB root.  The script follows the
 *     known-good start.sh dump procedure but leaves shutdown to this menu and
 *     omits the unsafe "pidin fds" probe.
 *   - Run OpenEntune from USB: starts SSH and openentuned from the USB root
 *     with OPENENTUNE_*_APP paths pointing at the USB binaries, then exits the
 *     menu so the stock UI returns until a phone connects.
 *   - Install OpenEntune: placeholder for a future release.
 *   - Exit to stock UI: restores native touch and closes the overlay.
 *
 * Safety:
 *   - No key listener is registered (group 0x80000041 entries cannot be
 *     removed and an abandoned queue can hard-reset the unit).
 *   - Touch listener pno defaults to 0x7f05 (openentuned uses 0x7f02/0x7f03,
 *     touch_diag 0x7f04, mic capture 0x7f10).
 *   - The native touch listener snapshot is kept in /tmp/entune_menu_touch.bak
 *     and is restored before reconfiguring on a subsequent run.
 *   - Never touches /dev/i2c4, vehicle.exe, kingdom.exe, or /fs/sd0 config.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <signal.h>
#include <setjmp.h>
#include <ucontext.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <dirent.h>
#include <pthread.h>
#include <dlfcn.h>

#include <screen/screen.h>

#include "acua_gotfix.h"
#include "system_info.h"
#include "openentune/Logging.h"

#define OFF_GETPNO      0x6a584u
#define CMD_TOUCH       0x80000040u
#define MSG_TOUCH       0x210
#define RCV_SIZE        0x410
#define DEFAULT_PNO     0x7f05
#define DEFAULT_ZORDER  3000000
#define DRAIN_MAX       40
#define POLL_US         5000

#define SCR_W 800
#define SCR_H 480

/* Main menu grid: 2 rows x 4 columns of large square buttons.  Slots 0..5
 * are occupied; slots 6 and 7 (bottom-right) are reserved for expansion. */
#define GRID_COLS    4
#define GRID_ROWS    2
#define GRID_SLOTS   8
#define GRID_X       20
#define GRID_Y       100
#define GRID_W       181
#define GRID_H       168
#define GRID_GAP_X   12
#define GRID_GAP_Y   10

#define MENU_SNAPSHOT   "/tmp/entune_menu_touch.bak"
#define BACKUP_STATUS   "/tmp/entune-backup.status"
#define BACKUP_LOG      "/tmp/entune-backup.log"
#define OPENENTUNE_LOG  "/tmp/openentuned.log"
#define START_SSH_LOG   "/tmp/start_ssh.log"

/* ---- logging --------------------------------------------------------- */

static void say(const char *fmt, ...)
{
    va_list ap;
    char buf[1024];

    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    printf("[entune-menu] %s\n", buf);
    fflush(stdout);
}

static long now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long)tv.tv_sec * 1000L + (long)(tv.tv_usec / 1000);
}

/* ---- ACUA / libacua bootstrap --------------------------------------- */

typedef int  (*fn_setup)(void);
typedef unsigned short (*fn_getpno)(void);
typedef int  (*fn_setinfo)(unsigned short, unsigned, unsigned, unsigned);
typedef int  (*fn_reg)(unsigned short, unsigned, unsigned short,
                       unsigned short);
typedef void (*fn_unreg)(unsigned short);
typedef int  (*fn_delivery)(unsigned short, unsigned, unsigned char,
                            unsigned char, unsigned short, unsigned short,
                            unsigned short);
typedef int  (*fn_delivery_local)(unsigned short, unsigned, unsigned char,
                                  unsigned char);
typedef int  (*fn_rcv)(unsigned short, unsigned short, void *, int);
typedef int  (*fn_regnode)(unsigned, int, int);

static void *acua_handle;
static fn_setup acua_setup;
static fn_getpno acua_getpno;
static fn_setinfo acua_setinfo;
static fn_reg acua_reg;
static fn_unreg acua_unreg;
static fn_delivery acua_delivery;
static fn_delivery_local acua_delivery_local;
static fn_rcv acua_rcv;
static fn_regnode acua_regnode;

static unsigned short g_pno = DEFAULT_PNO;
static sigjmp_buf g_acua_jmp;
static volatile sig_atomic_t g_acua_guard;
static volatile sig_atomic_t g_acua_fault;
static volatile sig_atomic_t g_stop;
static int g_touch_registered;
static int g_native_touched;

static void on_stop_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void on_fault_signal(int sig, siginfo_t *si, void *ucv)
{
    (void)si;
    (void)ucv;
    if (g_acua_guard) {
        g_acua_fault = 1;
        siglongjmp(g_acua_jmp, 1);
    }
    {
        struct sigaction dfl;
        memset(&dfl, 0, sizeof(dfl));
        dfl.sa_handler = SIG_DFL;
        sigemptyset(&dfl.sa_mask);
        sigaction(sig, &dfl, NULL);
        raise(sig);
    }
}

#define ACUA_GUARD_BEGIN() (g_acua_guard = 1, sigsetjmp(g_acua_jmp, 1))
#define ACUA_GUARD_END()   (g_acua_guard = 0)

/* ---- vehicle.exe listener table ------------------------------------ */

#define REG_COUNT   0x14a7a4u
#define REG_BASE    0x14a7a8u
#define REG_STRIDE  0x18
#define REG_MAX     30

typedef struct {
    unsigned       group;
    unsigned short pno, interval, hres, vres;
    unsigned char  flag, op;
    unsigned char  dispatch;
    unsigned char  removed;
} reg_ent;

static int as_open(int pid)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/as", pid);
    return open(path, O_RDONLY);
}

static int as_read(int fd, unsigned addr, void *buf, int len)
{
    unsigned char *p = (unsigned char *)buf;
    int got = 0;
    if (lseek(fd, (off_t)addr, SEEK_SET) == (off_t)-1) return -1;
    while (got < len) {
        int n = (int)read(fd, p + got, (size_t)(len - got));
        if (n <= 0) return -1;
        got += n;
    }
    return 0;
}

static int read_regs(int pid, reg_ent *out, int max)
{
    unsigned char b[REG_MAX * REG_STRIDE];
    unsigned char c[4];
    unsigned cnt;
    int fd, i, n;

    fd = as_open(pid);
    if (fd < 0) return -1;
    if (as_read(fd, REG_COUNT, c, 4) != 0) { close(fd); return -1; }
    memcpy(&cnt, c, 4);
    if (cnt > REG_MAX) cnt = REG_MAX;
    if (cnt > (unsigned)max) cnt = (unsigned)max;
    n = (int)cnt * REG_STRIDE;
    if (n && as_read(fd, REG_BASE, b, n) != 0) { close(fd); return -1; }
    close(fd);

    for (i = 0; i < (int)cnt; i++) {
        const unsigned char *p = b + i * REG_STRIDE;
        memcpy(&out[i].group, p, 4);
        memcpy(&out[i].pno, p + 4, 2);
        out[i].flag     = p[6];
        out[i].op       = p[7];
        memcpy(&out[i].interval, p + 8, 2);
        memcpy(&out[i].hres, p + 10, 2);
        memcpy(&out[i].vres, p + 12, 2);
        out[i].dispatch = p[0x10];
        out[i].removed  = 0;
    }
    return (int)cnt;
}

static int pid_looks_like_vehicle(int pid)
{
    reg_ent e[REG_MAX];
    int n = read_regs(pid, e, REG_MAX);
    if (n <= 0) return 0;
    if (e[0].group != CMD_TOUCH && e[0].group != 0x80000041u &&
        e[0].group != 0x80000042u) return 0;
    return e[0].pno != 0;
}

static int find_vehicle_pid(void)
{
    FILE *f;
    char line[256];
    int pid = 0;

    f = popen("pidin ar 2>/dev/null", "r");
    if (f) {
        while (fgets(line, sizeof(line), f))
            if (strstr(line, "vehicle.exe")) { pid = atoi(line); break; }
        pclose(f);
    }
    if (pid > 0) return pid;

    {
        DIR *d = opendir("/proc");
        struct dirent *de;
        if (d) {
            while ((de = readdir(d)) != NULL) {
                int p = atoi(de->d_name);
                if (p <= 0) continue;
                if (pid_looks_like_vehicle(p)) { pid = p; break; }
            }
            closedir(d);
        }
    }
    return pid;
}

static int snap_write(int pid, const reg_ent *e, int n)
{
    FILE *f = fopen(MENU_SNAPSHOT, "w");
    int i;
    if (!f) return -1;
    fprintf(f, "# entune-menu listener snapshot, vehicle.exe pid %d\n", pid);
    fprintf(f, "# idx group      pno  interval hres vres flag op disp\n");
    for (i = 0; i < n; i++)
        fprintf(f, "%d %08x %04x %u %u %u %u %u %u\n", i, e[i].group,
                e[i].pno, e[i].interval, e[i].hres, e[i].vres,
                e[i].flag, e[i].op, e[i].dispatch);
    fclose(f);
    return 0;
}

static int snap_read(reg_ent *out, int max, int *pid)
{
    FILE *f = fopen(MENU_SNAPSHOT, "r");
    char line[256];
    int n = 0;

    if (!f) return -1;
    while (fgets(line, sizeof(line), f)) {
        unsigned idx, g, p, iv, hr, vr, fl, op, dp;
        if (line[0] == '#') {
            int p2;
            if (pid && sscanf(line, "# entune-menu listener snapshot,"
                              " vehicle.exe pid %d", &p2) == 1)
                *pid = p2;
            continue;
        }
        if (sscanf(line, "%u %x %x %u %u %u %u %u %u", &idx, &g, &p, &iv,
                   &hr, &vr, &fl, &op, &dp) != 9)
            continue;
        if (n >= max) break;
        out[n].group    = g;
        out[n].pno      = (unsigned short)p;
        out[n].interval = (unsigned short)iv;
        out[n].hres     = (unsigned short)hr;
        out[n].vres     = (unsigned short)vr;
        out[n].flag     = (unsigned char)fl;
        out[n].op       = (unsigned char)op;
        out[n].dispatch = (unsigned char)dp;
        out[n].removed  = 0;
        n++;
    }
    fclose(f);
    return n;
}

static int restore_entries(int pid, reg_ent *e, int n, int only_removed,
                           int verbose)
{
    reg_ent cur[REG_MAX];
    int nc, i, j, ok = 0, skip = 0, bad = 0;

    nc = read_regs(pid, cur, REG_MAX);
    if (nc < 0) return -1;

    for (i = 0; i < n; i++) {
        int r, dup = 0;
        if (e[i].group != CMD_TOUCH) continue;
        if (only_removed && !e[i].removed) continue;
        for (j = 0; j < nc; j++)
            if (cur[j].group == e[i].group && cur[j].pno == e[i].pno &&
                cur[j].interval == e[i].interval &&
                cur[j].hres == e[i].hres && cur[j].vres == e[i].vres &&
                cur[j].dispatch == e[i].dispatch) {
                dup = 1;
                break;
            }
        if (dup) { skip++; continue; }
        if (e[i].dispatch) {
            if (!acua_delivery_local) { bad++; continue; }
            r = acua_delivery_local(e[i].pno, e[i].group, 1, e[i].flag);
        } else {
            if (!acua_delivery) { bad++; continue; }
            r = acua_delivery(e[i].pno, e[i].group, 1, e[i].flag,
                              e[i].interval, e[i].hres, e[i].vres);
        }
        if (r == 0) {
            ok++;
            /* Remember the restored entry so duplicate records in a
             * snapshot cannot register the same listener twice. */
            if (nc < REG_MAX) {
                cur[nc] = e[i];
                cur[nc].removed = 0;
                nc++;
            }
        } else {
            bad++;
        }
        if (verbose)
            say("restore 0x%04x group 0x%08x -> %d",
                e[i].pno, e[i].group, r);
    }
    if (verbose || bad)
        say("restore: %d re-registered, %d present, %d failed",
            ok, skip, bad);
    return bad ? -1 : 0;
}

static int acua_takeover(int want, int restore_only)
{
    int vpid, nsnap, i, j, rc;
    reg_ent snap[REG_MAX];
    unsigned short done[REG_MAX];
    int ndone = 0;
    int oldpid = 0;
    reg_ent oldsnap[REG_MAX];
    int oldn;

    if (!acua_delivery) {
        say("takeover: DeliveryEntry unavailable");
        return -1;
    }
    vpid = find_vehicle_pid();
    if (vpid <= 0) {
        say("takeover: cannot locate vehicle.exe");
        return -1;
    }

    /* Recover a previous abnormal menu exit before taking a new snapshot. */
    oldn = snap_read(oldsnap, REG_MAX, &oldpid);
    if (oldn > 0 && oldpid == vpid) {
        if (ACUA_GUARD_BEGIN()) { ACUA_GUARD_END(); return -1; }
        restore_entries(vpid, oldsnap, oldn, 0, 0);
        ACUA_GUARD_END();
    }

    if (restore_only) {
        say("restore: %s (vehicle pid %d)", MENU_SNAPSHOT, vpid);
        return oldn > 0 ? 0 : 1;
    }

    /* Drain any stale touch entry for our own pno from a crashed run. */
    for (i = 0; i < DRAIN_MAX; i++) {
        if (ACUA_GUARD_BEGIN()) { ACUA_GUARD_END(); return -1; }
        rc = acua_delivery((unsigned short)want, CMD_TOUCH, 2, 1, 0, 0, 0);
        ACUA_GUARD_END();
        if (rc != 0) break;
    }

    nsnap = read_regs(vpid, snap, REG_MAX);
    if (nsnap <= 0) {
        say("takeover: cannot read listener table of pid %d", vpid);
        return -1;
    }
    if (snap_write(vpid, snap, nsnap) != 0)
        say("takeover: WARNING cannot write %s", MENU_SNAPSHOT);
    /* From here on cleanup must restore the snapshot even after a fault. */
    g_native_touched = 1;

    say("takeover: vehicle.exe pid %d, %d listener entries", vpid, nsnap);
    for (i = 0; i < nsnap; i++) {
        if (snap[i].group != CMD_TOUCH || snap[i].pno == want) continue;
        for (j = 0; j < ndone; j++)
            if (done[j] == snap[i].pno) break;
        if (j < ndone) continue;
        done[ndone++] = snap[i].pno;
        if (ACUA_GUARD_BEGIN()) { ACUA_GUARD_END(); return -1; }
        rc = acua_delivery(snap[i].pno, CMD_TOUCH, 2, 1, 0, 0, 0);
        ACUA_GUARD_END();
        say("takeover: unregister 0x%04x -> %d", snap[i].pno, rc);
        if (rc == 0) {
            for (j = 0; j < nsnap; j++)
                if (snap[j].pno == snap[i].pno &&
                    snap[j].group == CMD_TOUCH)
                    snap[j].removed = 1;
        }
    }
    g_native_touched = 1;

    if (ACUA_GUARD_BEGIN()) { ACUA_GUARD_END(); return -1; }
    rc = acua_reg((unsigned short)want, 100, 800, 480);
    ACUA_GUARD_END();
    say("register(0x%04x, 100, 800, 480) -> %d", want, rc);
    if (rc != 0) {
        /* Put back what we removed before reporting failure. */
        if (acua_delivery) {
            if (!ACUA_GUARD_BEGIN()) {
                restore_entries(vpid, snap, nsnap, 1, 0);
            }
            ACUA_GUARD_END();
            g_native_touched = 0;
        }
        return -1;
    }
    g_touch_registered = 1;
    return 0;
}

static void acua_cleanup(void)
{
    int vpid;
    reg_ent snap[REG_MAX];
    int nsnap;

    if (g_touch_registered && acua_unreg) {
        if (!ACUA_GUARD_BEGIN()) {
            acua_unreg(g_pno);
        }
        ACUA_GUARD_END();
        g_touch_registered = 0;
    }
    if (g_native_touched) {
        vpid = find_vehicle_pid();
        if (vpid > 0) {
            nsnap = snap_read(snap, REG_MAX, NULL);
            if (nsnap > 0) {
                if (!ACUA_GUARD_BEGIN()) {
                    /* Loaded from disk, so removed flags are not present;
                     * restore_entries skips entries already in the live table. */
                    restore_entries(vpid, snap, nsnap, 0, 1);
                }
                ACUA_GUARD_END();
            }
        }
        g_native_touched = 0;
    }
}

static int acua_init(int want, int restore_only)
{
    unsigned base;
    unsigned short got;

    if (!dlopen("/fs/sd0/libcpp.so.4", RTLD_NOW | RTLD_GLOBAL))
        say("libcpp preload failed: %s", dlerror());
    acua_handle = dlopen("/fs/sd0/libacua.so", RTLD_NOW | RTLD_GLOBAL);
    if (!acua_handle) {
        say("dlopen libacua failed: %s", dlerror());
        return -1;
    }
    base = (unsigned)dlsym(acua_handle, "_sys_GetPno") - OFF_GETPNO;
    {
        int grc;
        if (ACUA_GUARD_BEGIN()) { ACUA_GUARD_END(); return -1; }
        grc = acua_gotfix_apply(acua_handle, base);
        ACUA_GUARD_END();
        if (grc < 0) { say("GOT repair failed"); return -1; }
    }

    acua_setup = (fn_setup)dlsym(acua_handle, "_sys_SetupMM21API");
    acua_getpno = (fn_getpno)dlsym(acua_handle, "_sys_GetPno");
    acua_setinfo = (fn_setinfo)dlsym(acua_handle, "_sys_SetThreadInfo");
    acua_reg = (fn_reg)dlsym(acua_handle, "Sw_Manager_registerListener_Touch");
    acua_unreg = (fn_unreg)dlsym(acua_handle,
                                 "Sw_Manager_unregisterListener_Touch");
    acua_delivery = (fn_delivery)dlsym(acua_handle,
                                       "_Z24Sw_Manager_DeliveryEntrytjhhttt");
    acua_delivery_local = (fn_delivery_local)dlsym(
        acua_handle, "Sw_Manager_DeliveryEntry_Local");
    acua_rcv = (fn_rcv)dlsym(acua_handle, "_sys_RcvMsg");
    acua_regnode = (fn_regnode)dlsym(acua_handle,
                                     "ArtMsg_RegisterNode_mm21");
    if (!acua_setup || !acua_getpno || !acua_setinfo || !acua_reg ||
        !acua_rcv) {
        say("libacua missing required symbols");
        return -1;
    }

    if (ACUA_GUARD_BEGIN()) { ACUA_GUARD_END(); return -1; }
    say("SetupMM21API -> %d", acua_setup());
    say("SetThreadInfo -> %d", acua_setinfo((unsigned short)want,
                                            (unsigned)getpid(),
                                            (unsigned)pthread_self(), 0));
    got = acua_getpno();
    ACUA_GUARD_END();
    if (got != (unsigned short)want) {
        say("_sys_GetPno returned 0x%04x, wanted 0x%04x; stopping",
            got, want);
        return -1;
    }
    if (acua_regnode) {
        if (ACUA_GUARD_BEGIN()) { ACUA_GUARD_END(); return -1; }
        acua_regnode(got, (int)getpid(), (int)pthread_self());
        ACUA_GUARD_END();
    }
    if (restore_only) {
        if (!acua_delivery) return -1;
        return acua_takeover((int)want, 1) == 0 ? 0 : 1;
    }
    if (acua_takeover(want, 0) != 0) return -1;

    /* Drain stale queued messages for our pno. */
    {
        unsigned char buf[RCV_SIZE];
        int k, drained = 0;
        for (k = 0; k < 256; k++) {
            int r;
            if (ACUA_GUARD_BEGIN()) { ACUA_GUARD_END(); break; }
            r = acua_rcv(g_pno, RCV_SIZE, buf, 1);
            ACUA_GUARD_END();
            if (r != 1) break;
            drained++;
        }
        if (drained) say("drained %d stale ACUA message(s)", drained);
    }
    if (g_acua_fault) return -1;
    return 0;
}

/* ---- Screen / UI ---------------------------------------------------- */

static const char FONT_CHARS[] =
    " !#%()*+,-./0123456789:=?ABCDEFGHIJKLMNOPQRSTUVWXYZ[]_";
static const unsigned char FONT_DATA[][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /*   */
    {0x00,0x00,0x5F,0x00,0x00}, /* ! */
    {0x14,0x7F,0x14,0x7F,0x14}, /* # */
    {0x23,0x13,0x08,0x64,0x62}, /* % */
    {0x00,0x1C,0x22,0x41,0x00}, /* ( */
    {0x00,0x41,0x22,0x1C,0x00}, /* ) */
    {0x14,0x08,0x3E,0x08,0x14}, /* * */
    {0x08,0x08,0x3E,0x08,0x08}, /* + */
    {0x00,0x50,0x30,0x00,0x00}, /* , */
    {0x08,0x08,0x08,0x08,0x08}, /* - */
    {0x00,0x60,0x60,0x00,0x00}, /* . */
    {0x20,0x10,0x08,0x04,0x02}, /* / */
    {0x3E,0x51,0x49,0x45,0x3E}, /* 0 */
    {0x00,0x42,0x7F,0x40,0x00}, /* 1 */
    {0x42,0x61,0x51,0x49,0x46}, /* 2 */
    {0x21,0x41,0x45,0x4B,0x31}, /* 3 */
    {0x18,0x14,0x12,0x7F,0x10}, /* 4 */
    {0x27,0x45,0x45,0x45,0x39}, /* 5 */
    {0x3C,0x4A,0x49,0x49,0x30}, /* 6 */
    {0x01,0x71,0x09,0x05,0x03}, /* 7 */
    {0x36,0x49,0x49,0x49,0x36}, /* 8 */
    {0x06,0x49,0x49,0x29,0x1E}, /* 9 */
    {0x00,0x36,0x36,0x00,0x00}, /* : */
    {0x14,0x14,0x14,0x14,0x14}, /* = */
    {0x02,0x01,0x51,0x09,0x06}, /* ? */
    {0x7E,0x11,0x11,0x11,0x7E}, /* A */
    {0x7F,0x49,0x49,0x49,0x36}, /* B */
    {0x3E,0x41,0x41,0x41,0x22}, /* C */
    {0x7F,0x41,0x41,0x22,0x1C}, /* D */
    {0x7F,0x49,0x49,0x49,0x41}, /* E */
    {0x7F,0x09,0x09,0x09,0x01}, /* F */
    {0x3E,0x41,0x49,0x49,0x7A}, /* G */
    {0x7F,0x08,0x08,0x08,0x7F}, /* H */
    {0x00,0x41,0x7F,0x41,0x00}, /* I */
    {0x20,0x40,0x41,0x3F,0x01}, /* J */
    {0x7F,0x08,0x14,0x22,0x41}, /* K */
    {0x7F,0x40,0x40,0x40,0x40}, /* L */
    {0x7F,0x02,0x0C,0x02,0x7F}, /* M */
    {0x7F,0x04,0x08,0x10,0x7F}, /* N */
    {0x3E,0x41,0x41,0x41,0x3E}, /* O */
    {0x7F,0x09,0x09,0x09,0x06}, /* P */
    {0x3E,0x41,0x51,0x21,0x5E}, /* Q */
    {0x7F,0x09,0x19,0x29,0x46}, /* R */
    {0x46,0x49,0x49,0x49,0x31}, /* S */
    {0x01,0x01,0x7F,0x01,0x01}, /* T */
    {0x3F,0x40,0x40,0x40,0x3F}, /* U */
    {0x1F,0x20,0x40,0x20,0x1F}, /* V */
    {0x7F,0x20,0x18,0x20,0x7F}, /* W */
    {0x63,0x14,0x08,0x14,0x63}, /* X */
    {0x07,0x08,0x70,0x08,0x07}, /* Y */
    {0x61,0x51,0x49,0x45,0x43}, /* Z */
    {0x00,0x7F,0x41,0x41,0x00}, /* [ */
    {0x00,0x41,0x41,0x7F,0x00}, /* ] */
    {0x40,0x40,0x40,0x40,0x40}, /* _ */
};

typedef struct {
    unsigned char *pixels;
    int stride;
} canvas_t;

static screen_context_t g_ctx;
static screen_window_t g_win;
static screen_buffer_t g_bufs[2];
static unsigned char *g_ptrs[2];
static int g_strides[2];
static int g_nbuf;
static int g_curbuf;
static int g_screen_ok;

static unsigned int rgb(int r, int g, int b)
{
    return (unsigned int)b | ((unsigned int)g << 8) |
           ((unsigned int)r << 16) | 0xff000000u;
}

static void fill_rect(canvas_t *cv, int x, int y, int w, int h,
                      unsigned int color)
{
    int row, col;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    if (w <= 0 || h <= 0) return;
    for (row = y; row < y + h; row++) {
        unsigned int *p = (unsigned int *)(cv->pixels + row * cv->stride) + x;
        for (col = 0; col < w; col++) p[col] = color;
    }
}

static int text_width(const char *s, int sc)
{
    return (int)strlen(s) * 6 * sc;
}

static void draw_text(canvas_t *cv, int x, int y, int sc, const char *s,
                      unsigned int color)
{
    for (; *s; s++) {
        char c = *s;
        const char *f;
        int idx, col, row;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        f = strchr(FONT_CHARS, c);
        idx = f ? (int)(f - FONT_CHARS) : 0;
        for (col = 0; col < 5; col++) {
            unsigned char bits = FONT_DATA[idx][col];
            for (row = 0; row < 7; row++) {
                if (bits & (1 << row))
                    fill_rect(cv, x + col * sc, y + row * sc, sc, sc, color);
            }
        }
        x += 6 * sc;
    }
}

static void draw_text_clipped(canvas_t *cv, int x, int y, int sc, int maxw,
                              const char *s, unsigned int color)
{
    char buf[256];
    int n = (int)strlen(s);
    int maxchars = maxw / (6 * sc);
    if (maxchars < 1) return;
    if (n > maxchars) n = maxchars;
    if (n > (int)sizeof(buf) - 1) n = (int)sizeof(buf) - 1;
    memcpy(buf, s, (size_t)n);
    buf[n] = '\0';
    draw_text(cv, x, y, sc, buf, color);
}

static void draw_text_centered(canvas_t *cv, int x, int y, int w, int sc,
                               const char *s, unsigned int color)
{
    int tw = text_width(s, sc);
    int tx = x + (w - tw) / 2;
    draw_text(cv, tx, y, sc, s, color);
}

/* Draw explicit newline-separated lines centered in a box. */
static void draw_lines_centered(canvas_t *cv, int x, int y, int w, int h,
                                int sc, const char *s, unsigned int color)
{
    char copy[256];
    char *lines[8];
    int n = 0, i;
    char *p = copy;
    size_t len = strlen(s);
    if (len >= sizeof(copy)) len = sizeof(copy) - 1;
    memcpy(copy, s, len);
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
    {
        int lh = 8 * sc;
        int total = n * lh - sc;
        int ty = y + (h - total) / 2;
        for (i = 0; i < n; i++) {
            int tw = text_width(lines[i], sc);
            draw_text(cv, x + (w - tw) / 2, ty, sc, lines[i], color);
            ty += lh;
        }
    }
}

static void draw_header(canvas_t *cv, const char *title, const char *sub,
                        unsigned int accent)
{
    fill_rect(cv, 0, 0, SCR_W, 92, accent);
    fill_rect(cv, 0, 90, SCR_W, 2, rgb(70, 120, 165));
    draw_text(cv, 28, 18, 3, title, rgb(247, 250, 255));
    if (sub && *sub)
        draw_text(cv, 28, 60, 2, sub, rgb(190, 220, 240));
}

enum {
    SCR_MAIN = 0,
    SCR_CONFIRM_BACKUP,
    SCR_CONFIRM_RUN,
    SCR_CONFIRM_REBOOT,
    SCR_BACKUP,
    SCR_BACKUP_RESULT,
    SCR_SYSTEM_INFO,
    SCR_MESSAGE
};

enum {
    BTN_NONE = -1,
    BTN_MAIN_BACKUP = 100,
    BTN_MAIN_RUN = 101,
    BTN_MAIN_SYSTEM = 102,
    BTN_MAIN_INSTALL = 103,
    BTN_MAIN_REBOOT = 104,
    BTN_MAIN_EXIT = 105,
    BTN_CONFIRM_START = 200,
    BTN_CONFIRM_CANCEL = 201,
    BTN_MSG_OK = 300,
    BTN_RESULT_BACK = 400,
    BTN_RESULT_SHUTDOWN = 401,
    BTN_INFO_BACK = 500
};

static void draw_button(canvas_t *cv, int x, int y, int w, int h,
                        const char *label, int scale, int enabled,
                        int pressed)
{
    unsigned int bg, fg, edge;
    if (!enabled) {
        bg = rgb(24, 29, 36);
        fg = rgb(100, 110, 122);
        edge = rgb(44, 52, 62);
    } else if (pressed) {
        bg = rgb(44, 112, 162);
        fg = rgb(255, 255, 255);
        edge = rgb(120, 185, 230);
    } else {
        bg = rgb(30, 58, 88);
        fg = rgb(245, 250, 255);
        edge = rgb(70, 115, 155);
    }
    fill_rect(cv, x, y, w, h, edge);
    fill_rect(cv, x + 2, y + 2, w - 4, h - 4, bg);
    draw_text_centered(cv, x, y + (h - 7 * scale) / 2, w, scale, label, fg);
}

/* ---- menu state ----------------------------------------------------- */

static int g_screen = SCR_MAIN;
static int g_pressed = BTN_NONE;
static char g_root[256];
static int g_have_backup_script;
static int g_have_openentuned;
static int g_have_touch_diag;
static int g_have_cp_app;
static int g_have_aa_app;
static int g_have_start_ssh;
static char g_backup_out[256];
static int g_confirm_done;
static int g_backup_child = -1;
static long g_backup_start_ms;
static int g_backup_shown_pct;
static char g_backup_state[16];
static char g_backup_msg[128];
static char g_backup_out_status[256];
static char g_result_state[16];
static char g_result_msg[128];
static char g_result_out[256];
static char g_result_detail[160];
static char g_msg_title[64];
static char g_msg_line1[128];
static char g_msg_line2[128];
static int g_msg_next = SCR_MAIN;
static int g_launched;
static int g_shutdown_requested;
static int g_reboot_requested;
static int g_cleaned;
static int g_exit_code;
static struct oe_system_info g_sysinfo;

/* ---- SPID identity (for backup destination display) ------------- */

static int file_exists_nonempty(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && st.st_size > 0;
}

static int file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static int read_spid_field(const char *path, long off, int len,
                           char *out, size_t outsz)
{
    FILE *f = fopen(path, "rb");
    unsigned char raw[64];
    int n, i;
    if (!f) return -1;
    if (fseek(f, off, SEEK_SET) != 0 || len > (int)sizeof(raw)) {
        fclose(f);
        return -1;
    }
    n = (int)fread(raw, 1, (size_t)len, f);
    fclose(f);
    if (n <= 0) return -1;
    for (i = 0; i < n; i++) {
        if (raw[i] < 32 || raw[i] >= 127) break;
        if ((size_t)i + 1 >= outsz) break;
        out[i] = (char)raw[i];
    }
    out[i] = '\0';
    return 0;
}

static void safe_name(const char *in, char *out, size_t outsz)
{
    size_t j = 0;
    for (; *in && j + 1 < outsz; in++) {
        char c = *in;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')
            out[j++] = c;
    }
    out[j] = '\0';
}

static int compute_backup_out(char *out, size_t outsz)
{
    const char *srid = NULL;
    char mainp[256], serp[256];
    char dist[32], plat[32], serial[32], psafe[64], ssafe[64];

    if (file_exists("/fs/sd0/p3/sys/srid/SPID_0120"))
        srid = "/fs/sd0/p3/sys/srid";
    else if (file_exists("/fs/backup/SPID_0120"))
        srid = "/fs/backup";
    else
        srid = "/fs/sd0/p3/sys/srid";

    snprintf(mainp, sizeof(mainp), "%s/SPID_0120", srid);
    snprintf(serp, sizeof(serp), "%s/SPID_0092", srid);
    dist[0] = plat[0] = serial[0] = '\0';
    read_spid_field(mainp, 24, 11, dist, sizeof(dist));
    read_spid_field(mainp, 193, 13, plat, sizeof(plat));
    read_spid_field(serp, 24, 16, serial, sizeof(serial));
    if (!plat[0] || !strcmp(plat, "BAD")) strcpy(plat, "UNKNOWN");
    if (!serial[0] || !strcmp(serial, "BAD")) strcpy(serial, "UNKNOWN");
    safe_name(plat, psafe, sizeof(psafe));
    safe_name(serial, ssafe, sizeof(ssafe));
    if (!psafe[0]) strcpy(psafe, "UNKNOWN");
    if (!ssafe[0]) strcpy(ssafe, "UNKNOWN");
    snprintf(out, outsz, "%s/%s_%s", g_root, psafe, ssafe);
    return 0;
}

/* ---- backup status handling ----------------------------------------- */

static int split_status(const char *line, char *state, size_t statesz,
                        int *pct, char *msg, size_t msgsz,
                        char *out, size_t outsz)
{
    char copy[512];
    char *p1, *p2, *p3;
    size_t n;

    snprintf(copy, sizeof(copy), "%s", line);
    n = strlen(copy);
    while (n > 0 && (copy[n - 1] == '\n' || copy[n - 1] == '\r'))
        copy[--n] = '\0';
    p1 = strchr(copy, '|');
    if (!p1) return -1;
    *p1++ = '\0';
    p2 = strchr(p1, '|');
    if (!p2) return -1;
    *p2++ = '\0';
    p3 = strchr(p2, '|');
    if (!p3) return -1;
    *p3++ = '\0';

    snprintf(state, statesz, "%s", copy);
    *pct = atoi(p1);
    snprintf(msg, msgsz, "%s", p2);
    if (out && outsz) snprintf(out, outsz, "%s", p3);
    return 0;
}

static int read_backup_status(char *state, size_t statesz, int *pct,
                              char *msg, size_t msgsz,
                              char *out, size_t outsz)
{
    FILE *f = fopen(BACKUP_STATUS, "r");
    char line[512];
    int ok = -1;
    if (!f) return -1;
    if (fgets(line, sizeof(line), f))
        ok = split_status(line, state, statesz, pct, msg, msgsz, out, outsz);
    fclose(f);
    return ok;
}

static void last_log_line(char *out, size_t outsz)
{
    FILE *f = fopen(BACKUP_LOG, "r");
    char line[512];
    char best[512];
    size_t i, n;

    if (!f) { out[0] = '\0'; return; }
    best[0] = '\0';
    while (fgets(line, sizeof(line), f)) {
        n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        for (i = 0; i < n; i++)
            if ((unsigned char)line[i] < 32 || (unsigned char)line[i] >= 127)
                line[i] = ' ';
        if (n > 0) snprintf(best, sizeof(best), "%s", line);
    }
    fclose(f);
    snprintf(out, outsz, "%s", best);
}

static void poll_backup_progress(void)
{
    char state[16], msg[128], out[256];
    int pct;
    if (read_backup_status(state, sizeof(state), &pct, msg, sizeof(msg),
                           out, sizeof(out)) == 0) {
        if (strcmp(state, g_backup_state) != 0 ||
            pct != g_backup_shown_pct ||
            strcmp(msg, g_backup_msg) != 0) {
            snprintf(g_backup_state, sizeof(g_backup_state), "%s", state);
            snprintf(g_backup_msg, sizeof(g_backup_msg), "%s", msg);
            snprintf(g_backup_out_status, sizeof(g_backup_out_status), "%s", out);
            g_backup_shown_pct = pct;
            return;
        }
    }
}

/* ---- actions --------------------------------------------------------- */

static void set_message(const char *title, const char *l1, const char *l2,
                        int next)
{
    snprintf(g_msg_title, sizeof(g_msg_title), "%s", title);
    snprintf(g_msg_line1, sizeof(g_msg_line1), "%s", l1 ? l1 : "");
    snprintf(g_msg_line2, sizeof(g_msg_line2), "%s", l2 ? l2 : "");
    g_msg_next = next;
    g_screen = SCR_MESSAGE;
}

static int find_process(const char *needle)
{
    FILE *f = popen("pidin ar 2>/dev/null", "r");
    char line[512];
    int found = 0;
    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, needle)) { found = 1; break; }
    }
    pclose(f);
    return found;
}

static int spawn_script_bg(const char *script, const char *logpath)
{
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int fd;
        setsid();
        fd = open(logpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            dup2(fd, STDOUT_FILENO);
            dup2(fd, STDERR_FILENO);
            if (fd > 2) close(fd);
        }
        fd = open("/dev/null", O_RDONLY);
        if (fd >= 0) {
            dup2(fd, STDIN_FILENO);
            if (fd > 2) close(fd);
        }
        execlp("sh", "sh", script, (char *)NULL);
        _exit(127);
    }
    return (int)pid;
}

static int spawn_openentuned_bg(void)
{
    char path[320];
    char aa[320], cp[320], diag[320], cfg[320];
    pid_t pid;

    snprintf(path, sizeof(path), "%s/openentuned", g_root);
    snprintf(aa, sizeof(aa), "%s/aa-app", g_root);
    snprintf(cp, sizeof(cp), "%s/cp-app", g_root);
    snprintf(diag, sizeof(diag), "%s/touch_diag", g_root);
    snprintf(cfg, sizeof(cfg), "%s/openentune.conf", g_root);

    setenv("OPENENTUNE_AA_APP", aa, 1);
    setenv("OPENENTUNE_CP_APP", cp, 1);
    setenv("OPENENTUNE_TOUCH_DIAG", diag, 1);
    setenv("OPENENTUNE_CONFIG", cfg, 1);

    pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int fd;
        setsid();
        fd = open(OPENENTUNE_LOG, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            dup2(fd, STDOUT_FILENO);
            dup2(fd, STDERR_FILENO);
            if (fd > 2) close(fd);
        }
        fd = open("/dev/null", O_RDONLY);
        if (fd >= 0) {
            dup2(fd, STDIN_FILENO);
            if (fd > 2) close(fd);
        }
        execl(path, path, (char *)NULL);
        _exit(127);
    }
    return (int)pid;
}

static void cleanup_all(void);

static void launch_from_usb(void)
{
    char ssh1[320], ssh2[320];
    const char *ssh = NULL;
    int sshpid, apppid;

    say("launching OpenEntune from %s", g_root);
    snprintf(ssh1, sizeof(ssh1), "%s/ssh/start_ssh.sh", g_root);
    snprintf(ssh2, sizeof(ssh2), "%s/start_ssh.sh", g_root);
    if (file_exists(ssh1)) ssh = ssh1;
    else if (file_exists(ssh2)) ssh = ssh2;

    cleanup_all();
    g_cleaned = 1;

    if (ssh) {
        sshpid = spawn_script_bg(ssh, START_SSH_LOG);
        say("started SSH script pid %d (%s)", sshpid, ssh);
    } else {
        say("SSH script not found on USB; starting OpenEntune only");
    }
    apppid = spawn_openentuned_bg();
    if (apppid > 0) {
        say("started openentuned pid %d; log %s", apppid, OPENENTUNE_LOG);
        g_launched = 1;
    } else {
        say("failed to start openentuned: %s", strerror(errno));
        g_exit_code = 1;
    }
    g_stop = 1;
}

static void do_power_action(const char *action)
{
    say("%s", action);
    sync();
    execl("/proc/boot/shutdown", "shutdown", (char *)NULL);
    execlp("shutdown", "shutdown", (char *)NULL);
    say("%s command failed: %s", action, strerror(errno));
}

static void stop_backup_child(void)
{
    int status, i;
    if (g_backup_child <= 0) return;
    say("stopping backup child pid %d", g_backup_child);
    kill(-g_backup_child, SIGTERM);
    kill(g_backup_child, SIGTERM);
    for (i = 0; i < 20; i++) {
        if (waitpid(g_backup_child, &status, WNOHANG) == g_backup_child) {
            g_backup_child = -1;
            return;
        }
        usleep(100000);
    }
    kill(-g_backup_child, SIGKILL);
    kill(g_backup_child, SIGKILL);
    waitpid(g_backup_child, &status, 0);
    g_backup_child = -1;
}

static void start_backup(void)
{
    char script[320];
    pid_t pid;

    compute_backup_out(g_backup_out, sizeof(g_backup_out));
    snprintf(script, sizeof(script), "%s/backup.sh", g_root);
    unlink(BACKUP_STATUS);
    unlink(BACKUP_LOG);
    g_backup_state[0] = '\0';
    g_backup_msg[0] = '\0';
    g_backup_out_status[0] = '\0';
    g_backup_shown_pct = 0;
    g_backup_start_ms = now_ms();
    g_backup_child = -1;

    say("starting backup -> %s", g_backup_out);
    pid = fork();
    if (pid < 0) {
        snprintf(g_result_state, sizeof(g_result_state), "FAIL");
        snprintf(g_result_msg, sizeof(g_result_msg),
                 "COULD NOT START BACKUP SCRIPT");
        snprintf(g_result_out, sizeof(g_result_out), "%s", g_backup_out);
        g_result_detail[0] = '\0';
        g_screen = SCR_BACKUP_RESULT;
        return;
    }
    if (pid == 0) {
        int fd;
        setsid();
        fd = open(BACKUP_LOG, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            dup2(fd, STDOUT_FILENO);
            dup2(fd, STDERR_FILENO);
            if (fd > 2) close(fd);
        }
        fd = open("/dev/null", O_RDONLY);
        if (fd >= 0) {
            dup2(fd, STDIN_FILENO);
            if (fd > 2) close(fd);
        }
        execlp("sh", "sh", script, g_root, BACKUP_STATUS, (char *)NULL);
        _exit(127);
    }
    g_backup_child = (int)pid;
    g_screen = SCR_BACKUP;
}

static void finish_backup_child(int status)
{
    char state[16], msg[128], out[256];
    int pct = 0, okexit;
    int rc = -1;

    okexit = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (read_backup_status(state, sizeof(state), &pct, msg, sizeof(msg),
                           out, sizeof(out)) == 0) {
        rc = 0;
    } else {
        state[0] = '\0';
        msg[0] = '\0';
        out[0] = '\0';
    }
    g_backup_child = -1;

    if (rc == 0 && !strcmp(state, "DONE") && okexit) {
        snprintf(g_result_state, sizeof(g_result_state), "DONE");
        snprintf(g_result_msg, sizeof(g_result_msg), "%s", msg);
    } else if (rc == 0 && !strcmp(state, "SKIP") && okexit) {
        snprintf(g_result_state, sizeof(g_result_state), "SKIP");
        snprintf(g_result_msg, sizeof(g_result_msg), "%s", msg);
    } else {
        snprintf(g_result_state, sizeof(g_result_state), "FAIL");
        if (rc == 0 && state[0] && strcmp(state, "RUNNING") != 0)
            snprintf(g_result_msg, sizeof(g_result_msg), "%s", msg);
        else if (WIFEXITED(status))
            snprintf(g_result_msg, sizeof(g_result_msg),
                     "BACKUP SCRIPT FAILED (EXIT %d)", WEXITSTATUS(status));
        else
            snprintf(g_result_msg, sizeof(g_result_msg),
                     "BACKUP SCRIPT STOPPED UNEXPECTEDLY");
    }
    snprintf(g_result_out, sizeof(g_result_out), "%s",
             out[0] ? out : g_backup_out);
    last_log_line(g_result_detail, sizeof(g_result_detail));
    say("backup finished: %s (%s)", g_result_state, g_result_msg);
    if (g_result_detail[0]) say("backup log: %s", g_result_detail);
    g_screen = SCR_BACKUP_RESULT;
}

static void activate_button(int btn)
{
    if (btn == BTN_MAIN_BACKUP) {
        if (!g_have_backup_script) {
            set_message("BACKUP UNAVAILABLE",
                        "BACKUP.SH NOT FOUND ON THIS USB DRIVE.",
                        g_root, SCR_MAIN);
            return;
        }
        compute_backup_out(g_backup_out, sizeof(g_backup_out));
        {
            char done[320];
            snprintf(done, sizeof(done), "%s/done", g_backup_out);
            if (file_exists_nonempty(done)) {
                set_message("BACKUP ALREADY EXISTS", g_backup_out,
                            "REMOVE OR RENAME THIS FOLDER TO DUMP AGAIN.",
                            SCR_MAIN);
                return;
            }
        }
        g_confirm_done = 0;
        g_screen = SCR_CONFIRM_BACKUP;
        return;
    }
    if (btn == BTN_MAIN_RUN) {
        if (!g_have_openentuned) {
            set_message("OPENENTUNE NOT FOUND",
                        "OPENENTUNED IS MISSING FROM THIS USB DRIVE.",
                        g_root, SCR_MAIN);
            return;
        }
        if (find_process("openentuned")) {
            set_message("ALREADY RUNNING",
                        "OPENENTUNE IS ALREADY RUNNING ON THIS UNIT.",
                        "EXIT TO STOCK UI OR STOP IT BEFORE RELAUNCHING.",
                        SCR_MAIN);
            return;
        }
        g_screen = SCR_CONFIRM_RUN;
        return;
    }
    if (btn == BTN_MAIN_SYSTEM) {
        oe_read_system_info(&g_sysinfo);
        g_screen = SCR_SYSTEM_INFO;
        return;
    }
    if (btn == BTN_MAIN_INSTALL) {
        set_message("COMING SOON",
                    "INSTALLING OPENENTUNE IS NOT IMPLEMENTED YET.",
                    "USE BACKUP OR RUN-FROM-USB FOR NOW.", SCR_MAIN);
        return;
    }
    if (btn == BTN_MAIN_REBOOT) {
        g_screen = SCR_CONFIRM_REBOOT;
        return;
    }
    if (btn == BTN_MAIN_EXIT) {
        g_stop = 1;
        return;
    }
    if (btn == BTN_CONFIRM_CANCEL) {
        g_screen = SCR_MAIN;
        return;
    }
    if (btn == BTN_CONFIRM_START) {
        if (g_screen == SCR_CONFIRM_BACKUP) start_backup();
        else if (g_screen == SCR_CONFIRM_RUN) launch_from_usb();
        else if (g_screen == SCR_CONFIRM_REBOOT) {
            g_reboot_requested = 1;
            g_stop = 1;
        }
        return;
    }
    if (btn == BTN_INFO_BACK) {
        g_screen = SCR_MAIN;
        return;
    }
    if (btn == BTN_MSG_OK) {
        g_screen = g_msg_next;
        return;
    }
    if (btn == BTN_RESULT_BACK) {
        g_screen = SCR_MAIN;
        return;
    }
    if (btn == BTN_RESULT_SHUTDOWN) {
        g_shutdown_requested = 1;
        g_stop = 1;
        return;
    }
}

/* ---- rendering ------------------------------------------------------- */

static void grid_cell_rect(int slot, int *x, int *y, int *w, int *h)
{
    int col = slot % GRID_COLS;
    int row = slot / GRID_COLS;
    *x = GRID_X + col * (GRID_W + GRID_GAP_X);
    *y = GRID_Y + row * (GRID_H + GRID_GAP_Y);
    *w = GRID_W;
    *h = GRID_H;
}

static void draw_main(canvas_t *cv)
{
    static const char *titles[6] = {
        "BACKUP\nUNIT",
        "RUN\nOPENENTUNE\nFROM USB",
        "SYSTEM\nINFO",
        "INSTALL\nOPENENTUNE",
        "REBOOT\nUNIT",
        "EXIT TO\nSTOCK UI"
    };
    char footer[200];
    int i;
    int avail[6];

    avail[0] = g_have_backup_script;
    avail[1] = g_have_openentuned;
    avail[2] = 1;
    avail[3] = 0;
    avail[4] = 1;
    avail[5] = 1;

    fill_rect(cv, 0, 0, SCR_W, SCR_H, rgb(9, 13, 20));
    draw_header(cv, "OPENENTUNE USB", "ENTUNE 2.0 STOCK UNIT MENU",
                rgb(18, 72, 122));

    for (i = 0; i < GRID_SLOTS; i++) {
        int x, y, w, h;
        grid_cell_rect(i, &x, &y, &w, &h);
        if (i >= 6) {
            /* Unallocated cells reserved for future expansion. */
            fill_rect(cv, x, y, w, h, rgb(29, 37, 48));
            fill_rect(cv, x + 2, y + 2, w - 4, h - 4, rgb(13, 18, 25));
            continue;
        }
        int pressed = (g_pressed == BTN_MAIN_BACKUP + i);
        unsigned int bg, edge, fg;
        if (avail[i]) {
            if (i == 4) {
                bg = pressed ? rgb(132, 48, 48) : rgb(56, 25, 25);
                edge = pressed ? rgb(225, 130, 120) : rgb(138, 60, 60);
            } else {
                bg = pressed ? rgb(37, 92, 138) : rgb(27, 48, 70);
                edge = pressed ? rgb(120, 180, 225) : rgb(68, 112, 155);
            }
            fg = rgb(244, 249, 255);
        } else {
            bg = rgb(20, 26, 34);
            edge = rgb(46, 56, 68);
            fg = rgb(118, 130, 145);
        }
        fill_rect(cv, x, y, w, h, edge);
        fill_rect(cv, x + 2, y + 2, w - 4, h - 4, bg);
        draw_lines_centered(cv, x + 8, y + 8, w - 16, h - 16, 2,
                            titles[i], fg);
    }

    snprintf(footer, sizeof(footer), "USB: %s  -  TOUCH TAKEOVER ACTIVE",
             g_root);
    draw_text_clipped(cv, 32, 456, 2, 736, footer, rgb(130, 148, 168));
}

static void draw_confirm(canvas_t *cv)
{
    char l1[160], l2[160], l3[160], l4[160];
    const char *title, *sub, *start_label;
    unsigned int accent;

    if (g_screen == SCR_CONFIRM_BACKUP) {
        char done[320];
        title = "START BACKUP?";
        sub = "THIS WRITES TO THE USB FLASH DRIVE";
        accent = rgb(90, 68, 18);
        start_label = "START";
        snprintf(l1, sizeof(l1), "DESTINATION:");
        snprintf(l2, sizeof(l2), "%s", g_backup_out);
        snprintf(l3, sizeof(l3), "DUMPS LOGS, RAM, NOR AND EMMC (~4 GB).");
        snprintf(l4, sizeof(l4), "TAKES ABOUT 15 MINUTES - DO NOT UNPLUG.");
        snprintf(done, sizeof(done), "%s/done", g_backup_out);
        if (file_exists_nonempty(done))
            snprintf(l1, sizeof(l1), "BACKUP ALREADY EXISTS - WILL SKIP");
    } else if (g_screen == SCR_CONFIRM_RUN) {
        title = "RUN OPENENTUNE?";
        sub = "STARTS FROM THE USB FLASH DRIVE";
        accent = rgb(19, 78, 56);
        start_label = "START";
        snprintf(l1, sizeof(l1), "OPENENTUNED: %s/openentuned", g_root);
        snprintf(l2, sizeof(l2), "AA: %s/aa-app   CP: %s/cp-app", g_root, g_root);
        if (g_have_touch_diag)
            snprintf(l3, sizeof(l3), "TOUCH DIAG: %s/touch_diag", g_root);
        else
            snprintf(l3, sizeof(l3), "TOUCH DIAG: NOT FOUND ON USB");
        snprintf(l4, sizeof(l4), "LOG: /TMP/OPENENTUNE.LOG");
    } else {
        title = "REBOOT UNIT?";
        sub = "RESTART THE HEAD UNIT";
        accent = rgb(100, 36, 36);
        start_label = "REBOOT";
        snprintf(l1, sizeof(l1), "REBOOT THE HEAD UNIT NOW?");
        snprintf(l2, sizeof(l2), "ACTIVE PHONE SESSIONS WILL CLOSE.");
        snprintf(l3, sizeof(l3), "THE UNIT WILL RESTART AUTOMATICALLY.");
        snprintf(l4, sizeof(l4), "SELECT CANCEL TO RETURN TO THE MENU.");
    }
    fill_rect(cv, 0, 0, SCR_W, SCR_H, rgb(9, 13, 20));
    draw_header(cv, title, sub, accent);
    draw_text_clipped(cv, 48, 126, 2, 704, l1, rgb(230, 238, 248));
    draw_text_clipped(cv, 48, 156, 2, 704, l2, rgb(175, 205, 230));
    draw_text_clipped(cv, 48, 198, 2, 704, l3, rgb(175, 205, 230));
    draw_text_clipped(cv, 48, 228, 2, 704, l4, rgb(175, 205, 230));
    if (g_screen == SCR_CONFIRM_RUN) {
        draw_text_clipped(cv, 48, 270, 2, 704,
                          "STOCK UI RETURNS UNTIL A PHONE CONNECTS.",
                          rgb(145, 165, 185));
        draw_text_clipped(cv, 48, 300, 2, 704,
                          "USE DOUBLE APPS FOR THE OPENENTUNE SELECTOR.",
                          rgb(145, 165, 185));
    }

    draw_button(cv, 40, 370, 340, 68, "CANCEL", 3, 1,
                g_pressed == BTN_CONFIRM_CANCEL);
    draw_button(cv, 420, 370, 340, 68, start_label, 3, 1,
                g_pressed == BTN_CONFIRM_START);
}

static void draw_system_info(canvas_t *cv)
{
    char lines[10][256];
    int i, y = 102;

    snprintf(lines[0], sizeof(lines[0]), "DIST: %s", g_sysinfo.dist);
    snprintf(lines[1], sizeof(lines[1]), "PART: %s", g_sysinfo.part);
    snprintf(lines[2], sizeof(lines[2]), "MODEL: %s", g_sysinfo.model);
    snprintf(lines[3], sizeof(lines[3]), "PLATFORM: %s", g_sysinfo.platform);
    snprintf(lines[4], sizeof(lines[4]), "VEHICLE: %s", g_sysinfo.vehicle);
    snprintf(lines[5], sizeof(lines[5]), "SERIAL: %s", g_sysinfo.serial);
    snprintf(lines[6], sizeof(lines[6]), "MAIN FW: %s", g_sysinfo.main_fw);
    snprintf(lines[7], sizeof(lines[7]), "J5 FW: %s", g_sysinfo.j5_fw);
    snprintf(lines[8], sizeof(lines[8]), "NAV FW: %s", g_sysinfo.nav_fw);
    snprintf(lines[9], sizeof(lines[9]), "OS: %s %s %s",
             g_sysinfo.os_sys, g_sysinfo.os_release, g_sysinfo.os_version);

    fill_rect(cv, 0, 0, SCR_W, SCR_H, rgb(9, 13, 20));
    draw_header(cv, "SYSTEM INFO", "UNIT IDENTITY AND FIRMWARE",
                rgb(28, 68, 112));
    for (i = 0; i < 10; i++) {
        draw_text_clipped(cv, 36, y, 2, 728, lines[i], rgb(230, 239, 250));
        y += 25;
    }
    draw_button(cv, 240, 368, 320, 60, "BACK", 3, 1,
                g_pressed == BTN_INFO_BACK);
}

static void draw_backup(canvas_t *cv)
{
    char pctbuf[16];
    char elapsed[64];
    long secs = (now_ms() - g_backup_start_ms) / 1000L;
    int pct = g_backup_shown_pct;
    int barw;

    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;

    fill_rect(cv, 0, 0, SCR_W, SCR_H, rgb(9, 13, 20));
    draw_header(cv, "BACKUP UNIT", "DO NOT UNPLUG THE USB FLASH DRIVE",
                rgb(78, 62, 20));

    if (g_backup_msg[0])
        draw_text_clipped(cv, 48, 106, 2, 704, g_backup_msg,
                          rgb(235, 242, 250));
    else
        draw_text_clipped(cv, 48, 106, 2, 704, "STARTING BACKUP...",
                          rgb(235, 242, 250));

    snprintf(pctbuf, sizeof(pctbuf), "%d%%", pct);
    draw_text_centered(cv, 0, 148, SCR_W, 4, pctbuf, rgb(250, 252, 255));

    fill_rect(cv, 50, 202, 700, 34, rgb(42, 55, 72));
    fill_rect(cv, 52, 204, 696, 30, rgb(18, 28, 40));
    barw = (696 * pct) / 100;
    if (barw > 0) fill_rect(cv, 52, 204, barw, 30, rgb(54, 158, 104));

    draw_text_clipped(cv, 48, 254, 2, 704,
                      g_backup_out_status[0] ? g_backup_out_status :
                                               g_backup_out,
                      rgb(178, 208, 235));
    snprintf(elapsed, sizeof(elapsed), "ELAPSED: %02ld:%02ld",
             secs / 60, secs % 60);
    draw_text(cv, 48, 288, 2, elapsed, rgb(178, 208, 235));

    draw_text_clipped(cv, 48, 344, 2, 704,
                      "WRITES IDENTITY, LOGS, RAM, NOR AND EMMC (~4 GB).",
                      rgb(165, 182, 200));
    draw_text_clipped(cv, 48, 372, 2, 704,
                      "THIS CAN TAKE ABOUT 15 MINUTES.",
                      rgb(165, 182, 200));
    draw_text_clipped(cv, 48, 414, 2, 704,
                      "PLEASE KEEP POWER AND USB CONNECTED.",
                      rgb(238, 190, 96));
}

static void draw_result(canvas_t *cv)
{
    const char *title;
    unsigned int accent;
    char detail[200];

    if (!strcmp(g_result_state, "DONE")) {
        title = "BACKUP COMPLETE";
        accent = rgb(22, 92, 60);
    } else if (!strcmp(g_result_state, "SKIP")) {
        title = "BACKUP ALREADY EXISTS";
        accent = rgb(84, 68, 20);
    } else {
        title = "BACKUP FAILED";
        accent = rgb(112, 34, 34);
    }

    fill_rect(cv, 0, 0, SCR_W, SCR_H, rgb(9, 13, 20));
    draw_header(cv, title, "USB BACKUP RESULT", accent);
    draw_text_clipped(cv, 48, 120, 2, 704, g_result_msg,
                      rgb(238, 244, 252));
    draw_text(cv, 48, 166, 2, "OUTPUT FOLDER:", rgb(150, 178, 204));
    draw_text_clipped(cv, 48, 192, 2, 704, g_result_out,
                      rgb(210, 229, 247));
    if (g_result_detail[0]) {
        snprintf(detail, sizeof(detail), "LOG: %s", g_result_detail);
        draw_text_clipped(cv, 48, 232, 1, 704, detail,
                          rgb(150, 168, 188));
    }
    draw_text_clipped(cv, 48, 262, 2, 704,
                      "DETAILS: /TMP/ENTUNE-BACKUP.LOG",
                      rgb(150, 168, 188));
    if (!strcmp(g_result_state, "DONE"))
        draw_text_clipped(cv, 48, 294, 2, 704,
                          "BACKUP COMPLETE - SAFE TO SHUT DOWN.",
                          rgb(150, 215, 170));
    else if (!strcmp(g_result_state, "SKIP"))
        draw_text_clipped(cv, 48, 294, 2, 704,
                          "EXISTING BACKUP LEFT UNCHANGED.",
                          rgb(230, 200, 130));
    else
        draw_text_clipped(cv, 48, 294, 2, 704,
                          "NO DONE MARKER WRITTEN - CHECK USB SPACE/LOG.",
                          rgb(240, 150, 150));

    draw_button(cv, 40, 370, 340, 68, "BACK TO MENU", 2, 1,
                g_pressed == BTN_RESULT_BACK);
    draw_button(cv, 420, 370, 340, 68, "SHUTDOWN UNIT", 2, 1,
                g_pressed == BTN_RESULT_SHUTDOWN);
}

static void draw_message(canvas_t *cv)
{
    fill_rect(cv, 0, 0, SCR_W, SCR_H, rgb(9, 13, 20));
    draw_header(cv, g_msg_title, "ENTUNE USB MENU", rgb(28, 60, 92));
    if (g_msg_line1[0])
        draw_text_clipped(cv, 48, 142, 2, 704, g_msg_line1,
                          rgb(232, 240, 250));
    if (g_msg_line2[0])
        draw_text_clipped(cv, 48, 176, 2, 704, g_msg_line2,
                          rgb(175, 198, 220));
    draw_button(cv, 240, 380, 320, 64, "OK", 3, 1,
                g_pressed == BTN_MSG_OK);
}

static void render_ui(void)
{
    canvas_t cv;
    int rect[4] = {0, 0, SCR_W, SCR_H};

    if (!g_screen_ok || g_nbuf <= 0) return;
    cv.pixels = g_ptrs[g_curbuf];
    cv.stride = g_strides[g_curbuf];
    if (!cv.pixels) return;

    if (g_screen == SCR_MAIN) draw_main(&cv);
    else if (g_screen == SCR_CONFIRM_BACKUP || g_screen == SCR_CONFIRM_RUN ||
             g_screen == SCR_CONFIRM_REBOOT)
        draw_confirm(&cv);
    else if (g_screen == SCR_BACKUP) draw_backup(&cv);
    else if (g_screen == SCR_BACKUP_RESULT) draw_result(&cv);
    else if (g_screen == SCR_SYSTEM_INFO) draw_system_info(&cv);
    else draw_message(&cv);

    screen_post_window(g_win, g_bufs[g_curbuf], 1, rect, 0);
    g_curbuf = (g_curbuf + 1) % g_nbuf;
}

static int init_screen(int zorder)
{
    int attempt;
    int dcount = 0;
    screen_display_t disp = NULL;

    for (attempt = 0; attempt < 8; attempt++) {
        g_ctx = NULL;
        if (screen_create_context(&g_ctx, SCREEN_APPLICATION_CONTEXT) != 0) {
            g_ctx = NULL;
            usleep(250000);
            continue;
        }
        screen_get_context_property_iv(g_ctx, SCREEN_PROPERTY_DISPLAY_COUNT,
                                        &dcount);
        screen_get_context_property_pv(g_ctx, SCREEN_PROPERTY_DISPLAYS,
                                        (void **)&disp);
        if (!disp) {
            screen_destroy_context(g_ctx);
            g_ctx = NULL;
            usleep(250000);
            continue;
        }
        if (screen_create_window(&g_win, g_ctx) == 0) break;
        g_win = NULL;
        screen_destroy_context(g_ctx);
        g_ctx = NULL;
        usleep(250000);
    }
    if (!g_ctx || !g_win) {
        say("screen window creation failed: %s", strerror(errno));
        return -1;
    }

    {
        int size[2] = {SCR_W, SCR_H};
        int pos[2] = {0, 0};
        int fmt = SCREEN_FORMAT_RGBA8888;
        int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
        int vis = 1;
        int i;

        screen_set_window_property_iv(g_win, SCREEN_PROPERTY_SIZE, size);
        screen_set_window_property_iv(g_win, SCREEN_PROPERTY_POSITION, pos);
        screen_set_window_property_iv(g_win, SCREEN_PROPERTY_FORMAT, &fmt);
        screen_set_window_property_iv(g_win, SCREEN_PROPERTY_USAGE, &usage);
        screen_set_window_property_iv(g_win, SCREEN_PROPERTY_ZORDER, &zorder);
        screen_set_window_property_pv(g_win, SCREEN_PROPERTY_DISPLAY,
                                       (void **)&disp);
        if (screen_create_window_buffers(g_win, 2) != 0) {
            say("screen_create_window_buffers failed: %s", strerror(errno));
            return -1;
        }
        screen_get_window_property_pv(g_win, SCREEN_PROPERTY_RENDER_BUFFERS,
                                       (void **)g_bufs);
        g_nbuf = 0;
        for (i = 0; i < 2; i++) {
            void *ptr = NULL;
            int stride = 0;
            if (!g_bufs[i]) continue;
            if (screen_get_buffer_property_pv(g_bufs[i], SCREEN_PROPERTY_POINTER,
                                              &ptr) != 0 ||
                screen_get_buffer_property_iv(g_bufs[i], SCREEN_PROPERTY_STRIDE,
                                              &stride) != 0 ||
                !ptr || stride < SCR_W * 4)
                continue;
            g_ptrs[g_nbuf] = (unsigned char *)ptr;
            g_strides[g_nbuf] = stride;
            g_nbuf++;
        }
        if (g_nbuf <= 0) {
            say("no usable Screen buffers");
            return -1;
        }
        screen_set_window_property_iv(g_win, SCREEN_PROPERTY_VISIBLE, &vis);
        say("Screen ready: zorder %d, %d buffer(s)", zorder, g_nbuf);
    }
    g_screen_ok = 1;
    return 0;
}

static void destroy_screen(void)
{
    if (g_screen_ok) {
        if (g_win) screen_destroy_window(g_win);
        if (g_ctx) screen_destroy_context(g_ctx);
        g_win = NULL;
        g_ctx = NULL;
        g_screen_ok = 0;
    }
}

static void cleanup_all(void)
{
    if (g_cleaned) return;
    stop_backup_child();
    acua_cleanup();
    destroy_screen();
    g_cleaned = 1;
}

/* ---- touch input ----------------------------------------------------- */

static int ui_hit(int x, int y)
{
    if (g_screen == SCR_MAIN) {
        int i;
        for (i = 0; i < 6; i++) {
            int bx, by, bw, bh;
            grid_cell_rect(i, &bx, &by, &bw, &bh);
            if (x >= bx && x < bx + bw && y >= by && y < by + bh)
                return BTN_MAIN_BACKUP + i;
        }
        return BTN_NONE;
    }
    if (g_screen == SCR_CONFIRM_BACKUP || g_screen == SCR_CONFIRM_RUN ||
        g_screen == SCR_CONFIRM_REBOOT) {
        if (x >= 40 && x < 380 && y >= 370 && y < 438)
            return BTN_CONFIRM_CANCEL;
        if (x >= 420 && x < 760 && y >= 370 && y < 438)
            return BTN_CONFIRM_START;
        return BTN_NONE;
    }
    if (g_screen == SCR_SYSTEM_INFO) {
        if (x >= 240 && x < 560 && y >= 368 && y < 428)
            return BTN_INFO_BACK;
        return BTN_NONE;
    }
    if (g_screen == SCR_MESSAGE) {
        if (x >= 240 && x < 560 && y >= 380 && y < 444)
            return BTN_MSG_OK;
        return BTN_NONE;
    }
    if (g_screen == SCR_BACKUP_RESULT) {
        if (x >= 40 && x < 380 && y >= 370 && y < 438)
            return BTN_RESULT_BACK;
        if (x >= 420 && x < 760 && y >= 370 && y < 438)
            return BTN_RESULT_SHUTDOWN;
        return BTN_NONE;
    }
    return BTN_NONE;
}

static int handle_touch_msg(const unsigned char *buf, int *dirty)
{
    unsigned short cmd = *(const unsigned short *)(buf + 0x08);
    unsigned short len = *(const unsigned short *)(buf + 0x0a);
    const unsigned char *p = buf + 0x10;
    int state, x, y;

    if (cmd != MSG_TOUCH) return 0;
    if (len < 0x10) return 0;
    state = p[4];
    x = p[8] | (p[9] << 8);
    y = p[10] | (p[11] << 8);
    if (x < 0) x = 0;
    if (x >= SCR_W) x = SCR_W - 1;
    if (y < 0) y = 0;
    if (y >= SCR_H) y = SCR_H - 1;

    if (state == 2) { /* press */
        int hit = ui_hit(x, y);
        if (hit != g_pressed) {
            g_pressed = hit;
            *dirty = 1;
        }
    } else if (state == 4) { /* release */
        int hit = ui_hit(x, y);
        int was = g_pressed;
        g_pressed = BTN_NONE;
        *dirty = 1;
        if (was != BTN_NONE && hit == was) {
            activate_button(was);
        }
    }
    return 1;
}

/* ---- usage / main ---------------------------------------------------- */

static void usage(const char *prog)
{
    printf(
"entune-menu - stock-unit USB menu for the Entune 2.0 13.5CY head unit\n"
"\n"
"usage: %s [options]\n"
"\n"
"options\n"
"  --root <dir>       USB root containing backup.sh/openentuned (default:\n"
"                     directory of this binary, else /fs/U0)\n"
"  --pno <hex>        ACUA touch node (default 0x7f05)\n"
"  --zorder <n>       Screen overlay z-order (default 3000000)\n"
"  --restore          restore the saved native touch snapshot and exit\n"
"  -h, --help         this help\n", prog);
}

int main(int argc, char **argv)
{
    openentune_log_init(1);
    int i, rc, zorder = DEFAULT_ZORDER;
    int restore_only = 0;
    int dirty = 1;
    long last_render = 0;
    long last_status_poll = 0;
    unsigned char buf[RCV_SIZE];
    struct sigaction sa, st;

    setvbuf(stdout, NULL, _IOLBF, 0);

    g_root[0] = '\0';
    if (argc > 0 && argv[0] && argv[0][0] == '/') {
        const char *slash = strrchr(argv[0], '/');
        if (slash && slash != argv[0]) {
            size_t n = (size_t)(slash - argv[0]);
            if (n >= sizeof(g_root)) n = sizeof(g_root) - 1;
            memcpy(g_root, argv[0], n);
            g_root[n] = '\0';
        }
    }
    if (!g_root[0]) snprintf(g_root, sizeof(g_root), "/fs/U0");

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        } else if (!strcmp(argv[i], "--root") && i + 1 < argc) {
            snprintf(g_root, sizeof(g_root), "%s", argv[++i]);
        } else if (!strcmp(argv[i], "--pno") && i + 1 < argc) {
            g_pno = (unsigned short)strtoul(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "--zorder") && i + 1 < argc) {
            zorder = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--restore")) {
            restore_only = 1;
        } else {
            printf("unknown option %s (try -h)\n", argv[i]);
            return 2;
        }
    }
    if (g_pno == 0) g_pno = DEFAULT_PNO;

    memset(&st, 0, sizeof(st));
    st.sa_handler = on_stop_signal;
    sigemptyset(&st.sa_mask);
    sigaction(SIGINT, &st, NULL);
    sigaction(SIGTERM, &st, NULL);
    sigaction(SIGHUP, &st, NULL);

    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_fault_signal;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);

    say("root=%s pno=0x%04x zorder=%d", g_root, g_pno, zorder);
    if (acua_init((int)g_pno, restore_only) != 0) {
        say("ACUA initialization failed");
        acua_cleanup();
        return 1;
    }
    if (restore_only) {
        say("native touch listeners restored");
        return 0;
    }

    {
        char p[320];
        snprintf(p, sizeof(p), "%s/backup.sh", g_root);
        g_have_backup_script = access(p, R_OK) == 0;
        snprintf(p, sizeof(p), "%s/openentuned", g_root);
        g_have_openentuned = access(p, X_OK) == 0;
        snprintf(p, sizeof(p), "%s/touch_diag", g_root);
        g_have_touch_diag = access(p, X_OK) == 0;
        snprintf(p, sizeof(p), "%s/cp-app", g_root);
        g_have_cp_app = access(p, X_OK) == 0;
        snprintf(p, sizeof(p), "%s/aa-app", g_root);
        g_have_aa_app = access(p, X_OK) == 0;
        snprintf(p, sizeof(p), "%s/ssh/start_ssh.sh", g_root);
        g_have_start_ssh = access(p, R_OK) == 0 ||
                           access(p, X_OK) == 0;
    }
    say("usb: backup=%d openentuned=%d aa=%d cp=%d diag=%d ssh=%d",
        g_have_backup_script, g_have_openentuned, g_have_aa_app,
        g_have_cp_app, g_have_touch_diag, g_have_start_ssh);
    oe_read_system_info(&g_sysinfo);
    say("system: %s %s main=%s j5=%s nav=%s",
        g_sysinfo.os_sys, g_sysinfo.os_release, g_sysinfo.main_fw,
        g_sysinfo.j5_fw, g_sysinfo.nav_fw);

    if (init_screen(zorder) != 0) {
        cleanup_all();
        return 1;
    }
    render_ui();
    last_render = now_ms();

    while (!g_stop) {
        long now = now_ms();

        if (ACUA_GUARD_BEGIN()) {
            g_stop = 1;
            break;
        }
        for (i = 0; i < 64; i++) {
            rc = acua_rcv(g_pno, RCV_SIZE, buf, 1);
            if (rc != 1) break;
            handle_touch_msg(buf, &dirty);
        }
        ACUA_GUARD_END();
        if (g_acua_fault) {
            say("libacua fault in receive loop");
            g_exit_code = 9;
            break;
        }

        now = now_ms();
        if (g_screen == SCR_BACKUP && g_backup_child > 0) {
            if (now - last_status_poll >= 200) {
                int oldpct = g_backup_shown_pct;
                char oldmsg[128];
                snprintf(oldmsg, sizeof(oldmsg), "%s", g_backup_msg);
                poll_backup_progress();
                if (oldpct != g_backup_shown_pct ||
                    strcmp(oldmsg, g_backup_msg) != 0)
                    dirty = 1;
                last_status_poll = now;
            }
            {
                int status;
                pid_t r = waitpid(g_backup_child, &status, WNOHANG);
                if (r == g_backup_child) {
                    finish_backup_child(status);
                    dirty = 1;
                    g_pressed = BTN_NONE;
                }
            }
        }

        if (g_screen == SCR_BACKUP && g_backup_child > 0) {
            long elapsed = (now - g_backup_start_ms) / 1000L;
            static long last_elapsed = -1;
            if (elapsed != last_elapsed) {
                last_elapsed = elapsed;
                dirty = 1;
            }
        }

        if (dirty || now - last_render >= 1000) {
            render_ui();
            last_render = now;
            dirty = 0;
        }

        usleep(POLL_US);
    }

    cleanup_all();
    if (g_shutdown_requested) do_power_action("shutting down");
    if (g_reboot_requested) do_power_action("rebooting");
    say("exiting (launched=%d exit=%d)", g_launched, g_exit_code);
    return g_exit_code;
}
