#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*oe_ifs_progress_fn)(void *ctx, int pct, const char *stage,
                                   const char *detail);

struct oe_ifs_info {
    int valid;
    int hooked;
    unsigned long long image_size;
    unsigned long long start_offset;
    unsigned int start_size;
};

/* Read-only uncompressed QNX IFS inspection: locate fs/sd0/start.sh and
 * detect the OpenEntune hook block.  Compressed/unsupported images fail. */
int oe_ifs_inspect(const char *path, struct oe_ifs_info *out,
                   char *err, size_t errsz);

/* Copy a valid IFS image to dst_path (caller normally passes a temporary
 * path on the same filesystem) and verify its trailing IFS checksum. */
int oe_ifs_copy_image(const char *src_path, const char *dst_path,
                      oe_ifs_progress_fn progress, void *ctx,
                      char *err, size_t errsz);

/* Build a hooked image at dst_path from an unhooked uncompressed source.
 * Generic hooker: locates fs/sd0/start.sh in the IFS directory, finds a safe
 * top-level insertion point (USB launcher boundary or the stable cd /fs/sd0
 * line), inserts a marked idempotent block, trims full-line comments/blank
 * lines only if needed to fit the original start.sh slot, recomputes the IFS
 * checksum and verifies the result.  Unknown layouts or unsafe anchors fail
 * closed without modifying the destination. */
int oe_ifs_build_hooked(const char *src_path, const char *dst_path,
                        oe_ifs_progress_fn progress, void *ctx,
                        char *err, size_t errsz);

int oe_ifs_verify_checksum(const char *path, char *err, size_t errsz);

#ifdef __cplusplus
}
#endif
