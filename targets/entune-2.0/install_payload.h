#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*oe_install_progress_fn)(void *ctx, int pct, const char *msg,
                                       const char *detail);

/* Return the number of missing required payload files from src_root and
 * write a space-separated list to missing.  Required files are regular
 * files, not symlinks.  Optional ssh/authorized_keys and openentune.conf may
 * be absent. */
int oe_payload_source_missing(const char *src_root, char *missing,
                              size_t missing_sz);

/* Install or atomically update dest_dir from src_root.  Existing carplay/
 * state and existing optional config/keys are preserved when the USB does
 * not supply replacements.  Caller must stop a running openentuned first. */
int oe_install_payload(const char *src_root, const char *dest_dir,
                       oe_install_progress_fn progress, void *ctx,
                       char *err, size_t errsz);

#ifdef __cplusplus
}
#endif
