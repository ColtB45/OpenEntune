#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Background slot-image backup and passive-slot restore operations used by
 * entune-bootslot.  Status file lines use the backup.sh convention:
 *   RUNNING|<0..100>|<stage>|<detail>
 *   DONE|100|<message>|<detail>
 *   FAIL|<0..100>|<message>|<detail>
 */
int oe_slot_backup_run(const char *slot, const char *usb_root,
                       const char *status_path,
                       const char *active, const char *next,
                       unsigned counter, int have_counter);

/* active must be prog1 or prog2; target must be the other slot. */
int oe_slot_restore_run(const char *backup_slot, const char *target_slot,
                        const char *usb_root, const char *status_path,
                        const char *active, const char *next,
                        unsigned counter, int have_counter);

void oe_op_status_write(const char *status_path, const char *state, int pct,
                        const char *msg, const char *detail);

#ifdef __cplusplus
}
#endif
