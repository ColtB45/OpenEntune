#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct oe_boot_slot_info {
    int valid;
    int active_known;
    int next_known;
    int pending;
    char active[8];
    char next[8];
    unsigned counter;
    unsigned rollback;
    unsigned install_status;
};

/* Run "<helper> status" and parse its key=value output.  Used by both menus
 * to display the slot state without loading libacua in the UI process. */
int oe_boot_slot_query(const char *helper, struct oe_boot_slot_info *out);

/* Find entune-bootslot in the usual payload locations; optional extra_root
 * (for example the USB menu root) is checked first. */
int oe_find_bootslot_helper(const char *extra_root, char *out, size_t outsz);

#ifdef __cplusplus
}
#endif
