/* Live QNX 6.5 system status: per-core CPU, memory and persistent storage. */
#include "system_status.h"

#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <nbutil.h>
#include <stdio.h>
#include <string.h>
#include <sys/debug.h>
#include <sys/procfs.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syspage.h>
#include <sys/time.h>
#include <unistd.h>

static unsigned long long nsec_now(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return ((unsigned long long)tv.tv_sec * 1000000ULL +
            (unsigned long long)tv.tv_usec) * 1000ULL;
}

static int clamp_pct(long long v)
{
    if (v < 0) return 0;
    if (v > 100) return 100;
    return (int)v;
}

int oe_cpu_state_init(struct oe_cpu_state *st)
{
    int i;

    if (!st) return -1;
    memset(st, 0, sizeof(*st));
    st->fd = -1;
    st->ncpu = 0;
    if (_syspage_ptr != NULL && _syspage_ptr->num_cpu > 0)
        st->ncpu = (int)_syspage_ptr->num_cpu;
    if (st->ncpu <= 0) st->ncpu = 1;
    if (st->ncpu > OE_MAX_CPUS) st->ncpu = OE_MAX_CPUS;

    st->fd = open("/proc/1/as", O_RDONLY);
    if (st->fd < 0) return -1;

    for (i = 0; i < st->ncpu; i++) {
        debug_thread_t dbg;
        memset(&dbg, 0, sizeof(dbg));
        dbg.tid = (pthread_t)(i + 1);
        if (devctl(st->fd, DCMD_PROC_TIDSTATUS, &dbg, sizeof(dbg), NULL) !=
            EOK) {
            oe_cpu_state_close(st);
            return -1;
        }
        st->last_sutime[i] = (unsigned long long)dbg.sutime;
    }
    st->last_nsec = nsec_now();
    st->have_last = 1;
    return 0;
}

void oe_cpu_state_close(struct oe_cpu_state *st)
{
    if (!st) return;
    if (st->fd >= 0) close(st->fd);
    st->fd = -1;
    st->have_last = 0;
}

int oe_cpu_sample(struct oe_cpu_state *st, struct oe_cpu_sample *out)
{
    int i, valid_cores = 0;
    long long sum = 0;
    unsigned long long now;

    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    out->overall = 0;
    for (i = 0; i < OE_MAX_CPUS; i++) out->core[i] = -1;
    if (!st || st->fd < 0 || !st->have_last) return -1;

    now = nsec_now();
    if (now <= st->last_nsec + 100000000ULL) return -1;

    out->ncpu = st->ncpu;
    for (i = 0; i < st->ncpu; i++) {
        debug_thread_t dbg;
        unsigned long long sutime, dsutime, dtime;
        long long busy;

        memset(&dbg, 0, sizeof(dbg));
        dbg.tid = (pthread_t)(i + 1);
        if (devctl(st->fd, DCMD_PROC_TIDSTATUS, &dbg, sizeof(dbg), NULL) !=
            EOK) {
            out->core[i] = -1;
            continue;
        }
        sutime = (unsigned long long)dbg.sutime;
        dsutime = sutime >= st->last_sutime[i]
                      ? sutime - st->last_sutime[i]
                      : 0;
        dtime = now - st->last_nsec;
        st->last_sutime[i] = sutime;
        if (dtime == 0) {
            out->core[i] = -1;
            continue;
        }
        busy = 100 - (long long)((dsutime * 100ULL) / dtime);
        out->core[i] = clamp_pct(busy);
        sum += out->core[i];
        valid_cores++;
    }
    st->last_nsec = now;
    if (valid_cores <= 0) return -1;
    out->overall = clamp_pct(sum / valid_cores);
    out->valid = 1;
    return 0;
}

static unsigned long long total_memory_from_syspage(void)
{
    unsigned long long total = 0;
    unsigned num, i;
    struct asinfo_entry *as;
    const char *strings;

    if (_syspage_ptr == NULL) return 0;
    as = SYSPAGE_ENTRY(asinfo);
    if (as == NULL) return 0;
    strings = SYSPAGE_ENTRY(strings)->data;
    num = (unsigned)_syspage_ptr->asinfo.entry_size / sizeof(*as);
    for (i = 0; i < num; i++) {
        if (as[i].end >= as[i].start &&
            strings != NULL && strcmp(&strings[as[i].name], "ram") == 0)
            total += as[i].end - as[i].start + 1;
    }
    return total;
}

int oe_read_memory(struct oe_mem_sample *out)
{
    struct stat st;
    unsigned long long total, freeb;

    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    total = total_memory_from_syspage();
    if (stat("/proc", &st) != 0 || st.st_size < 0) return -1;
    freeb = (unsigned long long)st.st_size;
    if (total == 0) return -1;
    if (freeb > total) freeb = total;
    out->total_bytes = total;
    out->free_bytes = freeb;
    out->used_bytes = total - freeb;
    out->valid = 1;
    return 0;
}

static int is_volatile_mount(const struct statfs *m, const char *mp)
{
    const char *type = m->f_fstypename;
    const char *src = m->f_mntfromname;

    if (m->f_flag & MNT_RDONLY) return 1;
    if (m->f_flag & ST_NOCREAT) return 1;
    if (!strcmp(mp, "/proc") || !strcmp(mp, "/dev") ||
        !strcmp(mp, "/tmp") || !strcmp(mp, "/var") ||
        !strcmp(mp, "/fs/tmpfs"))
        return 1;
    if (type != NULL &&
        (!strcmp(type, "tmpfs") || !strcmp(type, "ramfs") ||
         !strcmp(type, "proc") || !strcmp(type, "dev") ||
         !strcmp(type, "devfs") || !strcmp(type, "mqueue") ||
         !strcmp(type, "pipe") || !strcmp(type, "shmem")))
        return 1;
    if (src != NULL &&
        (!strncmp(src, "/dev/ram", 8) || !strncmp(src, "/dev/RAMDISK", 12) ||
         !strncmp(src, "/dev/shmem", 10)))
        return 1;
    return 0;
}

static void storage_label(const char *mount, char *out, size_t outsz)
{
    if (!strcmp(mount, "/")) {
        snprintf(out, outsz, "ROOT");
    } else if (!strncmp(mount, "/fs/sd0/p", 9) && mount[9] != '\0') {
        snprintf(out, outsz, "/FS/SD0/P%s", mount + 9);
    } else if (!strcmp(mount, "/map")) {
        snprintf(out, outsz, "/MAP");
    } else if (!strcmp(mount, "/fs/U0")) {
        snprintf(out, outsz, "/FS/U0");
    } else {
        snprintf(out, outsz, "%s", mount);
    }
}

int oe_read_storage(struct oe_storage_sample *out)
{
    struct statfs *mnts = NULL;
    int n, i, j;

    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    n = getmntinfo(&mnts, MNT_NOWAIT);
    if (n <= 0 || mnts == NULL) return -1;

    for (i = 0; i < n && out->count < OE_MAX_STORAGE; i++) {
        struct statvfs sv;
        struct oe_storage_entry *e;
        unsigned long long total, freeb, used;
        unsigned long frsize;
        char mp[64];
        size_t mplen;
        int dup = 0;

        snprintf(mp, sizeof(mp), "%s", mnts[i].f_mntonname);
        mplen = strlen(mp);
        while (mplen > 1 && mp[mplen - 1] == '/') mp[--mplen] = '\0';
        if (is_volatile_mount(&mnts[i], mp)) continue;
        for (j = 0; j < out->count; j++) {
            if (!strcmp(out->entries[j].mount, mp)) {
                dup = 1;
                break;
            }
        }
        if (dup) continue;
        if (statvfs(mp, &sv) != 0) continue;
        frsize = (unsigned long)(sv.f_frsize ? sv.f_frsize : sv.f_bsize);
        if (frsize == 0) continue;
        total = (unsigned long long)sv.f_blocks * frsize;
        freeb = (unsigned long long)sv.f_bavail * frsize;
        used = sv.f_blocks >= sv.f_bfree
                   ? (unsigned long long)(sv.f_blocks - sv.f_bfree) * frsize
                   : 0;
        if (freeb > total) freeb = total;
        e = &out->entries[out->count];
        snprintf(e->mount, sizeof(e->mount), "%s", mp);
        storage_label(e->mount, e->label, sizeof(e->label));
        e->total_bytes = total;
        e->free_bytes = freeb;
        e->used_bytes = used;
        e->valid = 1;
        out->count++;
    }
    return out->count > 0 ? 0 : -1;
}

void oe_format_size(unsigned long long bytes, char *out, size_t outsz)
{
    if (!out || outsz == 0) return;
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
        unsigned long long tenths = (bytes * 10ULL +
                                     (1024ULL * 1024ULL * 1024ULL / 2ULL)) /
                                    (1024ULL * 1024ULL * 1024ULL);
        snprintf(out, outsz, "%llu.%lluG", tenths / 10ULL, tenths % 10ULL);
    } else if (bytes >= 1024ULL * 1024ULL) {
        unsigned long long mb = (bytes + 1024ULL * 1024ULL / 2ULL) /
                                (1024ULL * 1024ULL);
        snprintf(out, outsz, "%lluM", mb);
    } else if (bytes >= 1024ULL) {
        snprintf(out, outsz, "%lluK", bytes / 1024ULL);
    } else {
        snprintf(out, outsz, "%lluB", bytes);
    }
}
