#include "slot_backup.h"
#include "maintenance_log.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int valid_slot(const char *slot)
{
    return slot && (!strcmp(slot, "prog1") || !strcmp(slot, "prog2"));
}

int oe_slot_backup_paths(const char *usb_root, const char *slot,
                         char *ifs_path, size_t ifs_sz,
                         char *info_path, size_t info_sz)
{
    char folder[256];
    char dir[340];

    if (!valid_slot(slot)) return -1;
    if (oe_backup_folder(usb_root, folder, sizeof(folder)) != 0) return -1;
    snprintf(dir, sizeof(dir), "%s/slots/%s", folder, slot);
    if (ifs_path && ifs_sz)
        snprintf(ifs_path, ifs_sz, "%s/secondary.ifs", dir);
    if (info_path && info_sz)
        snprintf(info_path, info_sz, "%s/info.txt", dir);
    return 0;
}

int oe_slot_backup_write_info(const char *usb_root,
                              const struct oe_slot_backup_info *info)
{
    char ifs_path[400], info_path[400], part[420];
    char text[512];
    struct stat st;
    int fd, n;

    if (!info || !valid_slot(info->slot) || info->size == 0) return -1;
    if (oe_slot_backup_paths(usb_root, info->slot, ifs_path,
                             sizeof(ifs_path), info_path,
                             sizeof(info_path)) != 0)
        return -1;
    {
        char dir[400];
        snprintf(dir, sizeof(dir), "%s", info_path);
        {
            char *slash = strrchr(dir, '/');
            if (slash) {
                *slash = '\0';
                if (oe_ensure_dir(dir) != 0) return -1;
            }
        }
    }
    if (stat(ifs_path, &st) != 0 || (unsigned long long)st.st_size != info->size)
        return -1;
    n = snprintf(text, sizeof(text),
                 "format=openentune-slot-backup-v1\n"
                 "slot=%s\n"
                 "source=%s\n"
                 "size=%llu\n"
                 "crc32=0x%08x\n"
                 "tool=entune-bootslot\n",
                 info->slot, info->source, info->size, info->crc32);
    if (n <= 0 || (size_t)n >= sizeof(text)) return -1;
    snprintf(part, sizeof(part), "%s.part", info_path);
    fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    if (write(fd, text, (size_t)n) != n) {
        close(fd);
        unlink(part);
        return -1;
    }
    fsync(fd);
    close(fd);
    if (rename(part, info_path) != 0) {
        unlink(part);
        return -1;
    }
    return 0;
}

int oe_slot_backup_read_info(const char *usb_root, const char *slot,
                             struct oe_slot_backup_info *out)
{
    char ifs_path[400], info_path[400];
    char line[256];
    FILE *f;
    struct stat st;
    int have_format = 0, have_slot = 0, have_size = 0, have_crc = 0;

    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    if (!valid_slot(slot)) return -1;
    if (oe_slot_backup_paths(usb_root, slot, ifs_path, sizeof(ifs_path),
                             info_path, sizeof(info_path)) != 0)
        return -1;
    f = fopen(info_path, "r");
    if (!f) return -1;
    while (fgets(line, sizeof(line), f)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (!strncmp(line, "format=openentune-slot-backup-v1", 32)) {
            have_format = 1;
        } else if (!strncmp(line, "slot=", 5)) {
            snprintf(out->slot, sizeof(out->slot), "%s", line + 5);
            have_slot = !strcmp(out->slot, slot);
        } else if (!strncmp(line, "source=", 7)) {
            snprintf(out->source, sizeof(out->source), "%s", line + 7);
        } else if (!strncmp(line, "size=", 5)) {
            unsigned long long v = 0;
            if (sscanf(line + 5, "%llu", &v) == 1 && v > 0) {
                out->size = v;
                have_size = 1;
            }
        } else if (!strncmp(line, "crc32=", 6)) {
            unsigned int v = 0;
            if (sscanf(line + 6, "%x", &v) == 1) {
                out->crc32 = v;
                have_crc = 1;
            }
        }
    }
    fclose(f);
    if (!have_format || !have_slot || !have_size || !have_crc) return -1;
    if (stat(ifs_path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    if ((unsigned long long)st.st_size != out->size) return -1;
    out->valid = 1;
    return 0;
}

unsigned int oe_crc32_update(unsigned int crc, const void *data, size_t len)
{
    static unsigned int tab[256];
    static int init = 0;
    const unsigned char *p = (const unsigned char *)data;
    size_t i;

    if (!init) {
        unsigned int n;
        for (n = 0; n < 256; n++) {
            unsigned int c = n;
            int k;
            for (k = 0; k < 8; k++)
                c = (c & 1U) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
            tab[n] = c;
        }
        init = 1;
    }
    for (i = 0; i < len; i++)
        crc = tab[(crc ^ p[i]) & 0xFFU] ^ (crc >> 8);
    return crc;
}
