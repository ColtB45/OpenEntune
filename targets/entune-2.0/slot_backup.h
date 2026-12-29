#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct oe_slot_backup_info {
    char slot[8];
    char source[64];
    unsigned long long size;
    unsigned int crc32;
    int valid;
};

/* Paths inside /fs/U0/<Platform>_<serial>/slots/<slot>/. */
int oe_slot_backup_paths(const char *usb_root, const char *slot,
                         char *ifs_path, size_t ifs_sz,
                         char *info_path, size_t info_sz);

/* Quick manifest validation: info.txt matches and the image exists with the
 * recorded size.  Restore still re-hashes the image before writing. */
int oe_slot_backup_read_info(const char *usb_root, const char *slot,
                             struct oe_slot_backup_info *out);

/* Write info.txt via info.txt.part + rename. */
int oe_slot_backup_write_info(const char *usb_root,
                              const struct oe_slot_backup_info *info);

/* Standard CRC-32 (IEEE), caller starts with 0xffffffff and xors the result
 * with 0xffffffff at the end. */
unsigned int oe_crc32_update(unsigned int crc, const void *data, size_t len);

#ifdef __cplusplus
}
#endif
