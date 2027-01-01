#include "acua_regs.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "oe_elf.h"

#define REG_STRIDE 0x18
#define REG_MAX OE_ACUA_REG_MAX
#define PT_LOAD 1
#define PF_W 2

static uint16_t rd16(const unsigned char *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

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

static int entry_valid(const unsigned char *p)
{
    uint32_t group = rd32(p);
    uint16_t pno = rd16(p + 4);
    uint8_t flag = p[6], op = p[7];
    uint16_t hres = rd16(p + 10), vres = rd16(p + 12);
    uint8_t dispatch = p[0x10];

    if ((group & 0xff000000u) != 0x80000000u) return 0;
    if ((group & 0x0000ff00u) != 0) return 0;
    if (pno == 0xffffu) return 0;
    if (flag > 1 || op > 2 || dispatch > 1) return 0;
    if (hres > 4096 || vres > 4096) return 0;
    return 1;
}

static int table_score(const unsigned char *buf, size_t len, size_t off,
                       uint32_t *count_out)
{
    uint32_t count, i;
    int has_touch = 0, has_known = 0;
    if (off + 4 > len) return -1;
    count = rd32(buf + off);
    if (count == 0 || count > REG_MAX) return -1;
    if (off + 4 + (size_t)count * REG_STRIDE > len) return -1;
    for (i = 0; i < count; i++) {
        const unsigned char *e = buf + off + 4 + (size_t)i * REG_STRIDE;
        uint32_t group;
        if (!entry_valid(e)) return -1;
        group = rd32(e);
        if (group == 0x80000040u) has_touch = 1;
        if (group == 0x80000040u || group == 0x80000041u ||
            group == 0x80000042u)
            has_known++;
    }
    /* Touch takeover removes every group-0x80000040 entry before restore.
     * Key listeners (0x80000041/0x80000042) cannot be unregistered and stay
     * in the table, so they must keep the table discoverable for restore. */
    if (!has_touch && has_known < 2) return -1;
    *count_out = count;
    return 100 + has_known * 2 + (int)count;
}

static pthread_mutex_t g_vehicle_elf_lock = PTHREAD_MUTEX_INITIALIZER;
static struct oe_elf_segment g_vehicle_segs[16];
static int g_vehicle_nsegs;
static int g_vehicle_loaded;

static int vehicle_writable_segments(struct oe_elf_segment *out, int max)
{
    struct oe_elf_file elf;
    char err[128];
    int i, n = 0;
    pthread_mutex_lock(&g_vehicle_elf_lock);
    if (!g_vehicle_loaded) {
        if (oe_elf_open("/fs/sd0/vehicle.exe", &elf, err, sizeof(err)) != 0) {
            pthread_mutex_unlock(&g_vehicle_elf_lock);
            return -1;
        }
        for (i = 0; i < elf.nsegs && g_vehicle_nsegs < 16; i++) {
            const struct oe_elf_segment *s = &elf.segs[i];
            if (s->type != PT_LOAD || !(s->flags & PF_W) || s->memsz == 0)
                continue;
            if (s->memsz > 4u * 1024u * 1024u) continue;
            g_vehicle_segs[g_vehicle_nsegs++] = *s;
        }
        oe_elf_close(&elf);
        g_vehicle_loaded = 1;
    }
    for (i = 0; i < g_vehicle_nsegs && n < max; i++) out[n++] = g_vehicle_segs[i];
    pthread_mutex_unlock(&g_vehicle_elf_lock);
    return n;
}

int oe_acua_regs_discover(int pid, struct oe_acua_reg_layout *out)
{
    struct oe_elf_segment segs[16];
    int nsegs, seg, best_score = -1;
    struct oe_acua_reg_layout best;
    unsigned char *buf = NULL;
    size_t buf_cap = 0;
    int fd;

    if (!out || pid <= 0) return -1;
    nsegs = vehicle_writable_segments(segs, 16);
    if (nsegs <= 0) return -1;
    fd = as_open(pid);
    if (fd < 0) return -1;
    memset(&best, 0, sizeof(best));
    for (seg = 0; seg < nsegs; seg++) {
        const struct oe_elf_segment *s = &segs[seg];
        size_t off;
        if (s->type != PT_LOAD || !(s->flags & PF_W) || s->memsz == 0)
            continue;
        if (s->memsz > 4u * 1024u * 1024u) continue;
        if (s->memsz > buf_cap) {
            unsigned char *nb = (unsigned char *)realloc(buf, s->memsz);
            if (!nb) break;
            buf = nb;
            buf_cap = s->memsz;
        }
        if (as_read(fd, s->vaddr, buf, (int)s->memsz) != 0) continue;
        for (off = 0; off + 4 <= s->memsz; off += 4) {
            uint32_t n = 0;
            int score = table_score(buf, s->memsz, off, &n);
            if (score > best_score) {
                best_score = score;
                best.count_addr = s->vaddr + (uint32_t)off;
                best.base_addr = best.count_addr + 4;
                best.stride = REG_STRIDE;
                best.max_entries = REG_MAX;
            }
        }
    }
    free(buf);
    close(fd);
    if (best_score < 0) return -1;
    *out = best;
    return 0;
}

int oe_acua_regs_read(int pid, const struct oe_acua_reg_layout *layout,
                      struct oe_acua_reg_entry *out, int max)
{
    unsigned char count_buf[4];
    unsigned char buf[REG_MAX * REG_STRIDE];
    uint32_t count;
    int fd, i, n;

    if (!layout || !out || max <= 0 || layout->stride != REG_STRIDE ||
        layout->max_entries <= 0 ||
        layout->max_entries > REG_MAX)
        return -1;
    fd = as_open(pid);
    if (fd < 0) return -1;
    if (as_read(fd, layout->count_addr, count_buf, 4) != 0) {
        close(fd);
        return -1;
    }
    count = rd32(count_buf);
    if (count > (uint32_t)layout->max_entries) {
        close(fd);
        return -1;
    }
    if (count > (uint32_t)max) count = (uint32_t)max;
    n = (int)count * layout->stride;
    if (n && as_read(fd, layout->base_addr, buf, n) != 0) {
        close(fd);
        return -1;
    }
    close(fd);
    for (i = 0; i < (int)count; i++) {
        const unsigned char *p = buf + (size_t)i * REG_STRIDE;
        memset(&out[i], 0, sizeof(out[i]));
        out[i].group = rd32(p);
        out[i].pno = rd16(p + 4);
        out[i].flag = p[6];
        out[i].op = p[7];
        out[i].interval = rd16(p + 8);
        out[i].hres = rd16(p + 10);
        out[i].vres = rd16(p + 12);
        out[i].dispatch = p[0x10];
    }
    return (int)count;
}

int oe_acua_regs_read_auto(int pid, struct oe_acua_reg_entry *out, int max,
                           struct oe_acua_reg_layout *layout_out)
{
    struct oe_acua_reg_layout layout;
    if (oe_acua_regs_discover(pid, &layout) != 0) return -1;
    if (layout_out) *layout_out = layout;
    return oe_acua_regs_read(pid, &layout, out, max);
}

int oe_acua_regs_present(int pid, unsigned group, unsigned short pno,
                         struct oe_acua_reg_entry *out)
{
    struct oe_acua_reg_entry entries[REG_MAX];
    int n = oe_acua_regs_read_auto(pid, entries, REG_MAX, NULL);
    int i;
    if (n < 0) return -1;
    for (i = 0; i < n; i++) {
        if (entries[i].group == group && entries[i].pno == pno) {
            if (out) *out = entries[i];
            return 1;
        }
    }
    return 0;
}
