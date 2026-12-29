#include "boot_slot_info.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

int oe_find_bootslot_helper(const char *extra_root, char *out, size_t outsz)
{
    char path[360];
    const char *candidates[4];
    int n = 0, i;

    if (extra_root && *extra_root) {
        snprintf(path, sizeof(path), "%s/entune-bootslot", extra_root);
        candidates[n++] = path;
        /* Keep a stable copy for the candidate array. */
        {
            static char extra_path[360];
            snprintf(extra_path, sizeof(extra_path), "%s", path);
            candidates[0] = extra_path;
        }
    }
    candidates[n++] = "/fs/sd0/p6/openentune/entune-bootslot";
    candidates[n++] = "/map/entune-bootslot";
    candidates[n++] = "/fs/U0/entune-bootslot";
    for (i = 0; i < n; i++) {
        if (candidates[i] && access(candidates[i], X_OK) == 0) {
            if (out && outsz) snprintf(out, outsz, "%s", candidates[i]);
            return 0;
        }
    }
    return -1;
}

int oe_boot_slot_query(const char *helper, struct oe_boot_slot_info *out)
{
    char cmd[400];
    char line[256];
    FILE *p;
    int status;
    int have_current = 0, have_next = 0, have_counter = 0;

    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    if (!helper || !*helper) return -1;
    snprintf(cmd, sizeof(cmd), "%s status 2>/dev/null", helper);
    p = popen(cmd, "r");
    if (!p) return -1;
    while (fgets(line, sizeof(line), p)) {
        char value[32];
        unsigned v;
        if (sscanf(line, "current=%31s", value) == 1) {
            snprintf(out->active, sizeof(out->active), "%s", value);
            have_current = 1;
        } else if (sscanf(line, "next=%31s", value) == 1) {
            snprintf(out->next, sizeof(out->next), "%s", value);
            have_next = 1;
        } else if (sscanf(line, "counter=%u", &v) == 1) {
            out->counter = v;
            have_counter = 1;
        } else if (sscanf(line, "rollback=%u", &v) == 1) {
            out->rollback = v;
        } else if (sscanf(line, "install_status=%u", &v) == 1) {
            out->install_status = v;
        } else if (sscanf(line, "pending_switch=%31s", value) == 1) {
            out->pending = !strcmp(value, "yes");
        }
    }
    status = pclose(p);
    (void)status;
    out->active_known = have_current &&
                        (!strcmp(out->active, "prog1") ||
                         !strcmp(out->active, "prog2"));
    out->next_known = have_next &&
                      (!strcmp(out->next, "prog1") ||
                       !strcmp(out->next, "prog2"));
    if (!have_counter) return -1;
    out->valid = out->next_known;
    return out->valid ? 0 : -1;
}
