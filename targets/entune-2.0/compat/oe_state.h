#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pick the shared writable state directory.  Never assumes /fs/sd0/p6 exists:
 *   OPENENTUNE_STATE_DIR override, existing p6 payload dir,
 *   /map/openentune, /tmp/openentune.
 * If create is non-zero, try to create the chosen directory. */
int oe_state_dir(char *out, size_t outsz, int create);

/* Resolve a file beneath the shared state directory. */
int oe_state_file(const char *name, char *out, size_t outsz, int create);

/* Atomically write a small file in the shared state directory. */
int oe_state_write(const char *name, const void *data, size_t len);

#ifdef __cplusplus
}
#endif
