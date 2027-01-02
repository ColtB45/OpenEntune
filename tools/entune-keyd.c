/* entune-keyd: persistent Jacinto 5 physical-key drainer and HOME event source.
 *
 * vehicle.exe's ACUA key listener (group 0x80000041) cannot be unregistered:
 * op 2 only removes group 0x80000040 entries.  A transient listener therefore
 * leaves a dead pno entry behind whose queue can eventually overflow and hard
 * reset the unit.  This tiny daemon owns the established key pno (0x7f02),
 * reuses an existing entry when present, drains all key messages for the rest
 * of the boot session, and publishes a monotonically increasing HOME press
 * counter in /tmp/entune-j5-home.count for entune-menu/entune-term.
 *
 * It never removes or restarts vehicle.exe and never touches /dev/i2c4.
 */
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include "acua_gotfix.h"
#include "acua_regs.h"

#define CMD_KEY       0x80000041u
#define MSG_KEY       0x211u
#define KEY_PNO       0x7f02u
#define RCV_SIZE      0x410
#define HOME_BIT      35
#define HOME_COUNT    "/tmp/entune-j5-home.count"
#define HOME_COUNT_TMP "/tmp/entune-j5-home.tmp"
#define LOCK_PATH     "/tmp/entune-j5-keyd.lock"
#define LOG_PATH      "/tmp/entune-j5-keyd.log"

typedef int  (*fn_setup)(void);
typedef unsigned short (*fn_getpno)(void);
typedef int  (*fn_setinfo)(unsigned short, unsigned, unsigned, unsigned);
typedef int  (*fn_delivery)(unsigned short, unsigned, unsigned char,
                            unsigned char, unsigned short, unsigned short,
                            unsigned short);
typedef int  (*fn_rcv)(unsigned short, unsigned short, void *, int);
typedef int  (*fn_regnode)(unsigned, int, int);

static int g_log_fd = -1;
static sigjmp_buf g_jmp;
static volatile sig_atomic_t g_guard;
static volatile sig_atomic_t g_stop_sig;
static volatile sig_atomic_t g_terminate;

static void klog(const char *fmt, ...)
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
        g_log_fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (g_log_fd >= 0) (void)!write(g_log_fd, buf, (size_t)n);
}

static void on_fault(int sig, siginfo_t *si, void *uc)
{
    (void)si;
    (void)uc;
    if (g_guard) {
        g_guard = 0;
        siglongjmp(g_jmp, 1);
    }
    _exit(9 + sig);
}

static void on_stop(int sig)
{
    if (sig == SIGHUP) {
        g_stop_sig = sig;
    } else {
        g_terminate = 1;
    }
}

static int guard_begin(void)
{
    if (sigsetjmp(g_jmp, 1) != 0) {
        g_guard = 0;
        return -1;
    }
    g_guard = 1;
    return 0;
}

static void guard_end(void)
{
    g_guard = 0;
}

static int pid_looks_like_vehicle(int pid)
{
    oe_acua_reg_entry e[4];
    int n = oe_acua_regs_read_auto(pid, e, 4, NULL);
    if (n <= 0) return 0;
    return (e[0].group == 0x80000040u || e[0].group == CMD_KEY ||
            e[0].group == 0x80000042u) && e[0].pno != 0;
}

static int find_vehicle_pid(void)
{
    FILE *f;
    char line[256];
    int pid = 0;

    f = popen("pidin ar 2>/dev/null", "r");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            if (strstr(line, "vehicle.exe")) { pid = atoi(line); break; }
        }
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

static unsigned int load_home_count(void)
{
    FILE *f = fopen(HOME_COUNT, "r");
    unsigned int v = 0;
    if (f) {
        if (fscanf(f, "%u", &v) != 1) v = 0;
        fclose(f);
    }
    return v;
}

static void publish_home(unsigned int count)
{
    char buf[32];
    int fd, n;

    n = snprintf(buf, sizeof(buf), "%u\n", count);
    if (n <= 0) return;
    unlink(HOME_COUNT_TMP);
    fd = open(HOME_COUNT_TMP, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        klog("keyd: cannot write %s: %s\n", HOME_COUNT_TMP, strerror(errno));
        return;
    }
    if (write(fd, buf, (size_t)n) != n) {
        close(fd);
        unlink(HOME_COUNT_TMP);
        klog("keyd: short write to %s: %s\n", HOME_COUNT_TMP, strerror(errno));
        return;
    }
    close(fd);
    if (rename(HOME_COUNT_TMP, HOME_COUNT) != 0) {
        unlink(HOME_COUNT_TMP);
        klog("keyd: rename %s failed: %s\n", HOME_COUNT, strerror(errno));
    }
}

static int acquire_lock(void)
{
    int fd;
    char buf[32];

    fd = open(LOCK_PATH, O_RDONLY);
    if (fd >= 0) {
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n > 0) {
            int pid = atoi(buf);
            if (pid > 0 && kill(pid, 0) == 0)
                return -1;
            if (pid > 0 && errno == EPERM)
                return -1;
        }
        unlink(LOCK_PATH);
    }
    fd = open(LOCK_PATH, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) return -1;
    snprintf(buf, sizeof(buf), "%d\n", (int)getpid());
    (void)!write(fd, buf, strlen(buf));
    close(fd);
    return 0;
}

int main(void)
{
    void *H;
    unsigned base;
    fn_setup setup = NULL;
    fn_getpno getpno = NULL;
    fn_setinfo setinfo = NULL;
    fn_delivery delivery = NULL;
    fn_rcv rcv = NULL;
    fn_regnode regnode = NULL;
    unsigned short got;
    unsigned char buf[RCV_SIZE];
    unsigned int home_count;
    int home_down = 0;
    struct sigaction sa;
    int k;

    signal(SIGPIPE, SIG_IGN);
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_stop;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);

    if (acquire_lock() != 0) {
        klog("keyd: already running or lock unavailable\n");
        return 0;
    }
    klog("keyd: starting pid %d\n", (int)getpid());

    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);

    if (!dlopen("/fs/sd0/libcpp.so.4", RTLD_NOW | RTLD_GLOBAL))
        klog("keyd: libcpp preload failed: %s\n", dlerror());
    H = dlopen("/fs/sd0/libacua.so", RTLD_NOW | RTLD_GLOBAL);
    if (!H) {
        klog("keyd: dlopen libacua failed: %s\n", dlerror());
        unlink(LOCK_PATH);
        return 1;
    }
    if (guard_begin() != 0 || acua_gotfix_open(H, "/fs/sd0/libacua.so", &base) < 0) {
        guard_end();
        klog("keyd: GOT repair failed\n");
        unlink(LOCK_PATH);
        return 1;
    }
    guard_end();

    setup = (fn_setup)dlsym(H, "_sys_SetupMM21API");
    getpno = (fn_getpno)dlsym(H, "_sys_GetPno");
    setinfo = (fn_setinfo)dlsym(H, "_sys_SetThreadInfo");
    delivery = (fn_delivery)dlsym(H, "_Z24Sw_Manager_DeliveryEntrytjhhttt");
    rcv = (fn_rcv)dlsym(H, "_sys_RcvMsg");
    regnode = (fn_regnode)dlsym(H, "ArtMsg_RegisterNode_mm21");
    if (!setup || !getpno || !setinfo || !delivery || !rcv) {
        klog("keyd: libacua missing required symbols\n");
        unlink(LOCK_PATH);
        return 1;
    }

    if (guard_begin() != 0) {
        klog("keyd: fault during setup\n");
        unlink(LOCK_PATH);
        return 1;
    }
    klog("keyd: SetupMM21API -> %d\n", setup());
    klog("keyd: SetThreadInfo -> %d\n",
         setinfo(KEY_PNO, (unsigned)getpid(), (unsigned)pthread_self(), 0));
    got = getpno();
    guard_end();
    if (got != KEY_PNO) {
        klog("keyd: _sys_GetPno returned 0x%04x, wanted 0x%04x\n", got, KEY_PNO);
        unlink(LOCK_PATH);
        return 1;
    }
    if (regnode) {
        int r = 0;
        if (guard_begin() == 0) {
            r = regnode(got, (int)getpid(), (int)pthread_self());
            guard_end();
        }
        klog("keyd: ArtMsg_RegisterNode_mm21 -> %d\n", r);
    }

    {
        int vpid = find_vehicle_pid();
        int present = vpid > 0 ? oe_acua_regs_present(vpid, CMD_KEY, KEY_PNO, NULL) : -1;
        if (present == 1) {
            klog("keyd: 0x%04x already on group 0x%08x; reusing\n",
                 KEY_PNO, CMD_KEY);
        } else {
            int r = -1;
            if (guard_begin() == 0) {
                r = delivery(KEY_PNO, CMD_KEY, 1, 1, 0, 0, 0);
                guard_end();
            }
            klog("keyd: register 0x%04x group 0x%08x -> %d\n",
                 KEY_PNO, CMD_KEY, r);
            if (r != 0) {
                klog("keyd: key registration failed; HOME unavailable\n");
                unlink(LOCK_PATH);
                return 1;
            }
        }
    }

    home_count = load_home_count();
    klog("keyd: draining key node 0x%04x, HOME count=%u\n",
         KEY_PNO, home_count);

    for (k = 0; k < 256; k++) {
        int r = 0;
        if (guard_begin() != 0) { klog("keyd: fault during drain\n"); break; }
        r = rcv(KEY_PNO, RCV_SIZE, buf, 1);
        guard_end();
        if (r != 1) break;
    }

    for (;;) {
        int r = 0;
        if (g_terminate) {
            klog("keyd: stopping for handover; key node remains for next owner\n");
            unlink(LOCK_PATH);
            return 0;
        }
        if (g_stop_sig) {
            klog("keyd: ignoring SIGHUP; continuing to drain keys\n");
            g_stop_sig = 0;
        }
        if (guard_begin() != 0) {
            klog("keyd: fault in receive; continuing to drain\n");
            usleep(100000);
            continue;
        }
        r = rcv(KEY_PNO, RCV_SIZE, buf, 1);
        guard_end();
        if (r == 1) {
            unsigned short cmd = 0, len = 0;
            memcpy(&cmd, buf + 0x08, sizeof(cmd));
            memcpy(&len, buf + 0x0a, sizeof(len));
            if (cmd != MSG_KEY || len < 12) {
                if (cmd != MSG_KEY)
                    klog("keyd: unexpected ACUA cmd 0x%04x len 0x%04x\n",
                         cmd, len);
                continue;
            }
            {
                const unsigned char *p = buf + 0x10;
                unsigned long long mask = 0;
                int j;
                for (j = 0; j < 8; j++)
                    mask |= (unsigned long long)p[4 + j] << (8 * j);
                if (mask & (1ULL << HOME_BIT)) {
                    if (!home_down) {
                        home_down = 1;
                        home_count++;
                        publish_home(home_count);
                        klog("keyd: HOME press -> count %u\n", home_count);
                    }
                } else {
                    home_down = 0;
                }
            }
        } else if (r == 4) {
            usleep(2000);
        } else {
            usleep(10000);
        }
    }
    return 0;
}
