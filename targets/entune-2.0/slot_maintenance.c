#include "slot_maintenance.h"
#include "maintenance_log.h"
#include "slot_backup.h"
#include "system_status.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>

#define COPY_CHUNK (256u * 1024u)
#define RESTORE_MARGIN (8ULL * 1024ULL * 1024ULL)

static long now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long)tv.tv_sec * 1000L + (long)(tv.tv_usec / 1000);
}

static void counter_text(unsigned counter, int have_counter, char *out,
                         size_t outsz)
{
    if (have_counter) snprintf(out, outsz, "%u", counter);
    else snprintf(out, outsz, "unknown");
}

void oe_op_status_write(const char *status_path, const char *state, int pct,
                        const char *msg, const char *detail)
{
    char tmp[320];
    FILE *f;

    if (!status_path || !*status_path) return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    snprintf(tmp, sizeof(tmp), "%s.tmp", status_path);
    f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "%s|%d|%s|%s\n", state ? state : "RUNNING", pct,
            msg ? msg : "", detail ? detail : "");
    fflush(f);
    fclose(f);
    rename(tmp, status_path);
}

static int valid_slot(const char *slot)
{
    return slot && (!strcmp(slot, "prog1") || !strcmp(slot, "prog2"));
}

static const char *passive_slot(const char *active)
{
    if (!strcmp(active, "prog1")) return "prog2";
    if (!strcmp(active, "prog2")) return "prog1";
    return NULL;
}

static void slot_dir_path(const char *usb_root, const char *slot,
                          char *out, size_t outsz)
{
    char ifs[400], info[400];
    (void)usb_root;
    if (oe_slot_backup_paths(usb_root, slot, ifs, sizeof(ifs),
                             info, sizeof(info)) != 0) {
        out[0] = '\0';
        return;
    }
    snprintf(out, outsz, "%s", ifs);
    {
        char *slash = strrchr(out, '/');
        if (slash) *slash = '\0';
    }
}

static int write_all(int fd, const unsigned char *buf, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, buf, len);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        buf += (size_t)n;
        len -= (size_t)n;
    }
    return 0;
}

static int copy_file_crc(const char *src, const char *dst,
                         unsigned long long expected_size,
                         const char *status_path, const char *stage,
                         const char *detail, int pct_base, int pct_span,
                         unsigned int *crc_out, char *err, size_t errsz)
{
    unsigned char *buf;
    int in = -1, out = -1;
    unsigned long long sent = 0;
    unsigned int crc = 0xFFFFFFFFU;
    int last_pct = -1;
    long last_update = 0;
    int rc = -1;

    buf = (unsigned char *)malloc(COPY_CHUNK);
    if (!buf) {
        snprintf(err, errsz, "OUT OF MEMORY");
        return -1;
    }
    in = open(src, O_RDONLY);
    if (in < 0) {
        snprintf(err, errsz, "CANNOT OPEN SOURCE");
        goto done;
    }
    out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        snprintf(err, errsz, "CANNOT CREATE DESTINATION");
        goto done;
    }
    oe_op_status_write(status_path, "RUNNING", pct_base, stage, detail);
    for (;;) {
        ssize_t n = read(in, buf, COPY_CHUNK);
        int pct;
        long now;
        if (n < 0) {
            if (errno == EINTR) continue;
            snprintf(err, errsz, "READ FAILED");
            goto done;
        }
        if (n == 0) break;
        if (write_all(out, buf, (size_t)n) != 0) {
            snprintf(err, errsz, "WRITE FAILED");
            goto done;
        }
        crc = oe_crc32_update(crc, buf, (size_t)n);
        sent += (unsigned long long)n;
        if (sent > expected_size) {
            snprintf(err, errsz, "SOURCE GREW DURING COPY");
            goto done;
        }
        pct = expected_size
                  ? pct_base + (int)((sent * (unsigned long long)pct_span) /
                                     expected_size)
                  : pct_base + pct_span;
        now = now_ms();
        if (pct != last_pct && (last_pct < 0 || pct >= last_pct + 2 ||
                                now - last_update >= 250)) {
            oe_op_status_write(status_path, "RUNNING", pct, stage, detail);
            last_pct = pct;
            last_update = now;
        }
    }
    if (sent != expected_size) {
        snprintf(err, errsz, "SOURCE SIZE CHANGED");
        goto done;
    }
    if (fsync(out) != 0) {
        snprintf(err, errsz, "FLUSH FAILED");
        goto done;
    }
    if (close(out) != 0) {
        out = -1;
        snprintf(err, errsz, "CLOSE FAILED");
        goto done;
    }
    out = -1;
    *crc_out = crc ^ 0xFFFFFFFFU;
    rc = 0;

done:
    if (out >= 0) close(out);
    if (in >= 0) close(in);
    free(buf);
    if (rc != 0) unlink(dst);
    return rc;
}

static void log_begin_fmt(char *out, size_t outsz, const char *op,
                          const char *active, const char *next,
                          unsigned counter, int have_counter,
                          const char *extra)
{
    char countbuf[32];
    if (have_counter) snprintf(countbuf, sizeof(countbuf), "%u", counter);
    else snprintf(countbuf, sizeof(countbuf), "unknown");
    snprintf(out, outsz,
             "MAINT BEGIN op=%s active=%s next=%s counter=%s %s",
             op, active && *active ? active : "unknown",
             next && *next ? next : "unknown", countbuf,
             extra ? extra : "");
}

int oe_slot_backup_run(const char *slot, const char *usb_root,
                       const char *status_path,
                       const char *active, const char *next,
                       unsigned counter, int have_counter)
{
    char folder[256], source[64], dest[400], info_path[400], part[420];
    char dir[400], logline[1600], err[128];
    struct stat st;
    struct oe_slot_backup_info info;
    unsigned int crc = 0;
    int rc = 1;

    if (!valid_slot(slot) || !usb_root) {
        oe_op_status_write(status_path, "FAIL", 0, "INVALID ARGUMENTS", "");
        return 1;
    }
    if (oe_backup_folder_ready(usb_root, folder, sizeof(folder)) != 0) {
        oe_op_status_write(status_path, "FAIL", 0, "USB DRIVE REQUIRED",
                           "INSERT A WRITABLE USB DRIVE");
        return 1;
    }
    snprintf(source, sizeof(source), "/%s/secondary.ifs", slot);
    if (stat(source, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
        oe_op_status_write(status_path, "FAIL", 0, "SLOT IMAGE NOT FOUND",
                           source);
        return 1;
    }
    if (oe_slot_backup_paths(usb_root, slot, dest, sizeof(dest),
                             info_path, sizeof(info_path)) != 0) {
        oe_op_status_write(status_path, "FAIL", 0, "BACKUP PATH ERROR", "");
        return 1;
    }
    slot_dir_path(usb_root, slot, dir, sizeof(dir));
    if (oe_ensure_dir(dir) != 0) {
        oe_op_status_write(status_path, "FAIL", 0, "CANNOT CREATE BACKUP FOLDER",
                           dir);
        return 1;
    }
    snprintf(part, sizeof(part), "%s.part", dest);
    snprintf(logline, sizeof(logline),
             "source_slot=%s source=%s dest=%s size=%llu cmd=entune-bootslot backup %s %s",
             slot, source, dest, (unsigned long long)st.st_size, slot, usb_root);
    {
        char begin[1600];
        log_begin_fmt(begin, sizeof(begin), "backup", active, next, counter,
                      have_counter, logline);
        if (oe_log_operation(usb_root, "%s", begin) != 0) {
            oe_op_status_write(status_path, "FAIL", 0, "USB LOG WRITE FAILED",
                               folder);
            return 1;
        }
    }
    unlink(part);
    if (copy_file_crc(source, part, (unsigned long long)st.st_size,
                      status_path, "COPYING SLOT TO USB DRIVE", dest,
                      5, 80, &crc, err, sizeof(err)) != 0) {
        {
            char countbuf[32];
            counter_text(counter, have_counter, countbuf, sizeof(countbuf));
            snprintf(logline, sizeof(logline),
                     "MAINT RESULT op=backup status=FAIL active=%s next=%s counter=%s source_slot=%s source=%s dest=%s error=%s",
                     active && *active ? active : "unknown",
                     next && *next ? next : "unknown", countbuf, slot, source,
                     dest, err);
        }
        oe_log_operation(usb_root, "%s", logline);
        oe_op_status_write(status_path, "FAIL", 20, err, dest);
        return 1;
    }
    oe_op_status_write(status_path, "RUNNING", 88, "FINALIZING BACKUP", dest);
    if (rename(part, dest) != 0) {
        if (unlink(dest) == 0 && rename(part, dest) == 0) {
            /* replaced old backup after verified temporary copy */
        } else {
            unlink(part);
            char countbuf[32];
            snprintf(err, sizeof(err), "RENAME FAILED");
            counter_text(counter, have_counter, countbuf, sizeof(countbuf));
            snprintf(logline, sizeof(logline),
                     "MAINT RESULT op=backup status=FAIL active=%s next=%s counter=%s source_slot=%s source=%s dest=%s error=%s",
                     active && *active ? active : "unknown",
                     next && *next ? next : "unknown", countbuf, slot, source,
                     dest, err);
            oe_log_operation(usb_root, "%s", logline);
            oe_op_status_write(status_path, "FAIL", 88, err, dest);
            return 1;
        }
    }
    memset(&info, 0, sizeof(info));
    snprintf(info.slot, sizeof(info.slot), "%s", slot);
    snprintf(info.source, sizeof(info.source), "%s", source);
    info.size = (unsigned long long)st.st_size;
    info.crc32 = crc;
    info.valid = 1;
    if (oe_slot_backup_write_info(usb_root, &info) != 0) {
        char countbuf[32];
        snprintf(err, sizeof(err), "MANIFEST WRITE FAILED");
        counter_text(counter, have_counter, countbuf, sizeof(countbuf));
        snprintf(logline, sizeof(logline),
                 "MAINT RESULT op=backup status=FAIL active=%s next=%s counter=%s source_slot=%s source=%s dest=%s crc32=0x%08x error=%s",
                 active && *active ? active : "unknown",
                 next && *next ? next : "unknown", countbuf, slot, source,
                 dest, crc, err);
        oe_log_operation(usb_root, "%s", logline);
        oe_op_status_write(status_path, "FAIL", 92, err, dest);
        return 1;
    }
    {
        char countbuf[32];
        counter_text(counter, have_counter, countbuf, sizeof(countbuf));
        snprintf(logline, sizeof(logline),
                 "MAINT RESULT op=backup status=OK source_slot=%s source=%s dest=%s size=%llu crc32=0x%08x active=%s next=%s counter=%s",
                 slot, source, dest, info.size, crc,
                 active && *active ? active : "unknown",
                 next && *next ? next : "unknown", countbuf);
    }
    oe_log_operation(usb_root, "%s", logline);
    oe_op_status_write(status_path, "DONE", 100, "SLOT BACKUP COMPLETE", dest);
    rc = 0;
    return rc;
}

int oe_slot_restore_run(const char *backup_slot, const char *target_slot,
                        const char *usb_root, const char *status_path,
                        const char *active, const char *next,
                        unsigned counter, int have_counter)
{
    char folder[256], source[400], info_path[400], dest[64], tmp[96];
    char logline[1600], err[128], active_buf[16], next_buf[16];
    struct stat st;
    struct statvfs sv;
    struct oe_slot_backup_info info;
    unsigned int crc = 0;
    unsigned long long avail, need;
    const char *passive;
    char begin_extra[800];

    snprintf(active_buf, sizeof(active_buf), "%s",
             active && *active ? active : "unknown");
    snprintf(next_buf, sizeof(next_buf), "%s",
             next && *next ? next : "unknown");

    if (!valid_slot(backup_slot) || !valid_slot(target_slot) || !usb_root) {
        oe_op_status_write(status_path, "FAIL", 0, "INVALID ARGUMENTS", "");
        return 1;
    }
    snprintf(source, sizeof(source), "/%s/secondary.ifs", target_slot);
    if (oe_backup_folder_ready(usb_root, folder, sizeof(folder)) != 0) {
        oe_op_status_write(status_path, "FAIL", 0, "USB DRIVE REQUIRED",
                           "INSERT A WRITABLE USB DRIVE");
        return 1;
    }
    if (oe_slot_backup_paths(usb_root, backup_slot, source, sizeof(source),
                             info_path, sizeof(info_path)) != 0) {
        oe_op_status_write(status_path, "FAIL", 0, "BACKUP PATH ERROR", "");
        return 1;
    }
    snprintf(dest, sizeof(dest), "/%s/secondary.ifs", target_slot);
    snprintf(tmp, sizeof(tmp), "/%s/secondary.ifs.new", target_slot);
    snprintf(begin_extra, sizeof(begin_extra),
             "backup_slot=%s source=%s dest=%s cmd=entune-bootslot restore %s %s %s",
             backup_slot, source, dest, backup_slot, target_slot, usb_root);
    {
        char begin[1600];
        log_begin_fmt(begin, sizeof(begin), "restore", active_buf, next_buf,
                      counter, have_counter, begin_extra);
        if (oe_log_operation(usb_root, "%s", begin) != 0) {
            oe_op_status_write(status_path, "FAIL", 0, "USB LOG WRITE FAILED",
                               folder);
            return 1;
        }
    }

#define RESTORE_FAIL(msg)                                                      \
    do {                                                                       \
        char countbuf_[32];                                                    \
        counter_text(counter, have_counter, countbuf_, sizeof(countbuf_));     \
        snprintf(err, sizeof(err), "%s", msg);                                 \
        snprintf(logline, sizeof(logline),                                     \
                 "MAINT RESULT op=restore status=FAIL active=%s next=%s counter=%s backup_slot=%s source=%s dest=%s error=%s", \
                 active_buf, next_buf, countbuf_, backup_slot, source, dest,   \
                 err);                                                         \
        oe_log_operation(usb_root, "%s", logline);                             \
        oe_op_status_write(status_path, "FAIL", 20, err, dest);                \
        return 1;                                                              \
    } while (0)

    passive = passive_slot(active_buf);
    if (!passive) RESTORE_FAIL("ACTIVE SLOT UNKNOWN");
    if (strcmp(target_slot, active_buf) == 0)
        RESTORE_FAIL("REFUSING TO WRITE ACTIVE SLOT");
    if (strcmp(target_slot, passive) != 0)
        RESTORE_FAIL("TARGET IS NOT PASSIVE SLOT");
    unlink(tmp);
    if (oe_slot_backup_read_info(usb_root, backup_slot, &info) != 0)
        RESTORE_FAIL("INVALID SLOT BACKUP OR MANIFEST");
    if (statvfs("/", &sv) != 0)
        RESTORE_FAIL("CANNOT CHECK ROOT FREE SPACE");
    avail = (unsigned long long)sv.f_bavail *
            (unsigned long long)(sv.f_frsize ? sv.f_frsize : sv.f_bsize);
    need = info.size + RESTORE_MARGIN;
    if (avail < need) RESTORE_FAIL("NOT ENOUGH ROOT FILESYSTEM SPACE");

    oe_op_status_write(status_path, "RUNNING", 10, "VERIFYING BACKUP",
                       source);
    if (copy_file_crc(source, tmp, info.size, status_path,
                      "WRITING PASSIVE SLOT", dest, 10, 75, &crc, err,
                      sizeof(err)) != 0) {
        {
            char countbuf[32];
            counter_text(counter, have_counter, countbuf, sizeof(countbuf));
            snprintf(logline, sizeof(logline),
                     "MAINT RESULT op=restore status=FAIL active=%s next=%s counter=%s backup_slot=%s source=%s dest=%s error=%s",
                     active_buf, next_buf, countbuf, backup_slot, source, dest,
                     err);
        }
        oe_log_operation(usb_root, "%s", logline);
        oe_op_status_write(status_path, "FAIL", 20, err, dest);
        return 1;
    }
    if (crc != info.crc32) {
        unlink(tmp);
        RESTORE_FAIL("BACKUP CHECKSUM MISMATCH");
    }
    if (stat(tmp, &st) != 0 || !S_ISREG(st.st_mode) ||
        (unsigned long long)st.st_size != info.size) {
        unlink(tmp);
        RESTORE_FAIL("STAGED IMAGE SIZE MISMATCH");
    }
    oe_op_status_write(status_path, "RUNNING", 90, "VERIFYING STAGED IMAGE",
                       dest);
    if (rename(tmp, dest) != 0) {
        unlink(tmp);
        RESTORE_FAIL("RENAME TO PASSIVE SLOT FAILED");
    }
    {
        char countbuf[32];
        counter_text(counter, have_counter, countbuf, sizeof(countbuf));
        snprintf(logline, sizeof(logline),
                 "MAINT RESULT op=restore status=OK active=%s next=%s counter=%s backup_slot=%s source=%s dest=%s size=%llu crc32=0x%08x",
                 active_buf, next_buf, countbuf, backup_slot, source, dest,
                 info.size, crc);
    }
    oe_log_operation(usb_root, "%s", logline);
    oe_op_status_write(status_path, "DONE", 100, "PASSIVE SLOT RESTORED", dest);
    return 0;
#undef RESTORE_FAIL
}
