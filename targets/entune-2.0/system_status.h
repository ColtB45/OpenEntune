#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OE_MAX_CPUS 8
#define OE_MAX_STORAGE 16

struct oe_cpu_state {
    int fd;
    int ncpu;
    int have_last;
    unsigned long long last_sutime[OE_MAX_CPUS];
    unsigned long long last_nsec;
};

struct oe_cpu_sample {
    int valid;
    int ncpu;
    int overall;
    int core[OE_MAX_CPUS];
};

struct oe_mem_sample {
    int valid;
    unsigned long long total_bytes;
    unsigned long long free_bytes;
    unsigned long long used_bytes;
};

struct oe_storage_entry {
    char mount[64];
    char label[24];
    unsigned long long total_bytes;
    unsigned long long free_bytes;
    unsigned long long used_bytes;
    int valid;
};

struct oe_storage_sample {
    int count;
    struct oe_storage_entry entries[OE_MAX_STORAGE];
};

/* Per-core CPU sampling uses the idle-thread sutime counters in /proc/1/as.
 * Call init before the first sample and close when the live page is hidden. */
int oe_cpu_state_init(struct oe_cpu_state *st);
void oe_cpu_state_close(struct oe_cpu_state *st);
int oe_cpu_sample(struct oe_cpu_state *st, struct oe_cpu_sample *out);

/* Memory totals come from syspage asinfo "ram" entries; free memory comes
 * from fstat("/proc") like pidin info. */
int oe_read_memory(struct oe_mem_sample *out);

/* Enumerate mounted persistent writable filesystems, excluding read-only,
 * tmpfs/ram, /tmp, /var, /fs/tmpfs, /proc and /dev. */
int oe_read_storage(struct oe_storage_sample *out);

void oe_format_size(unsigned long long bytes, char *out, size_t outsz);

#ifdef __cplusplus
}
#endif
