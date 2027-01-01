#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#define OE_ACUA_REG_MAX 30

typedef struct oe_acua_reg_entry {
    unsigned group;
    unsigned short pno;
    unsigned short interval;
    unsigned short hres;
    unsigned short vres;
    unsigned char flag;
    unsigned char op;
    unsigned char dispatch;
    unsigned char removed;
} oe_acua_reg_entry;

struct oe_acua_reg_layout {
    unsigned count_addr;
    unsigned base_addr;
    int stride;
    int max_entries;
};

/* Locate vehicle.exe's listener table by scanning the writable LOAD segment
 * discovered from /fs/sd0/vehicle.exe.  No fixed addresses.  Returns 0 with
 * layout filled on success, -1 if the table cannot be found/validated. */
int oe_acua_regs_discover(int pid, struct oe_acua_reg_layout *out);

/* Read the listener table using a discovered layout. */
int oe_acua_regs_read(int pid, const struct oe_acua_reg_layout *layout,
                      struct oe_acua_reg_entry *out, int max);

/* Convenience: discover + read.  layout_out may be NULL. */
int oe_acua_regs_read_auto(int pid, struct oe_acua_reg_entry *out, int max,
                           struct oe_acua_reg_layout *layout_out);

/* Return 1 if (group,pno) is present, 0 if absent, -1 on discovery/read error.
 * If found and out is non-NULL, copy the matching entry. */
int oe_acua_regs_present(int pid, unsigned group, unsigned short pno,
                         struct oe_acua_reg_entry *out);

#ifdef __cplusplus
}
#endif
