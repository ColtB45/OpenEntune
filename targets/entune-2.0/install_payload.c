#include "install_payload.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

static const char *kRequired[] = {
    "boot.sh",
    "openentuned",
    "aa-app",
    "cp-app",
    "touch_diag",
    "entune-bootslot",
    "ssh/start_ssh.sh",
    "ssh/dropbearmulti"
};

static const char *kOptional[] = {
    "ssh/authorized_keys",
    "openentune.conf"
};

#define REQUIRED_COUNT (sizeof(kRequired) / sizeof(kRequired[0]))
#define OPTIONAL_COUNT (sizeof(kOptional) / sizeof(kOptional[0]))

static int is_reg(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int is_dir_not_link(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int ensure_dir(const char *path)
{
    char tmp[512];
    char *p;
    size_t n;

    if (!path || !*path) return -1;
    n = strlen(path);
    if (n >= sizeof(tmp)) return -1;
    memcpy(tmp, path, n + 1);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = '\0';
    for (p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
        *p = '/';
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

static int ensure_parent(const char *filepath)
{
    char tmp[512];
    char *slash;
    if (strlen(filepath) >= sizeof(tmp)) return -1;
    strcpy(tmp, filepath);
    slash = strrchr(tmp, '/');
    if (!slash) return -1;
    *slash = '\0';
    return ensure_dir(tmp);
}

static int remove_tree(const char *path)
{
    struct stat st;
    DIR *d;
    struct dirent *de;

    if (lstat(path, &st) != 0) {
        if (errno == ENOENT) return 0;
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) return unlink(path);
    d = opendir(path);
    if (!d) return -1;
    while ((de = readdir(d)) != NULL) {
        char child[768];
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
            continue;
        if (snprintf(child, sizeof(child), "%s/%s", path, de->d_name) >=
            (int)sizeof(child)) {
            closedir(d);
            return -1;
        }
        if (remove_tree(child) != 0) {
            closedir(d);
            return -1;
        }
    }
    closedir(d);
    return rmdir(path);
}

static int copy_file_mode(const char *src, const char *dst, mode_t mode,
                          char *err, size_t errsz)
{
    unsigned char buf[128 * 1024];
    int in = -1, out = -1;
    int rc = -1;

    in = open(src, O_RDONLY);
    if (in < 0) {
        if (err) snprintf(err, errsz, "CANNOT OPEN SOURCE FILE");
        return -1;
    }
    if (ensure_parent(dst) != 0) {
        if (err) snprintf(err, errsz, "CANNOT CREATE DESTINATION FOLDER");
        close(in);
        return -1;
    }
    out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (out < 0) {
        if (err) snprintf(err, errsz, "CANNOT CREATE DESTINATION FILE");
        close(in);
        return -1;
    }
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            if (err) snprintf(err, errsz, "READ FAILED COPYING PAYLOAD");
            goto done;
        }
        if (n == 0) break;
        {
            size_t off = 0;
            while (off < (size_t)n) {
                ssize_t w = write(out, buf + off, (size_t)n - off);
                if (w < 0) {
                    if (errno == EINTR) continue;
                    if (err) snprintf(err, errsz,
                                      "WRITE FAILED COPYING PAYLOAD");
                    goto done;
                }
                if (w == 0) {
                    if (err) snprintf(err, errsz, "SHORT WRITE COPYING PAYLOAD");
                    goto done;
                }
                off += (size_t)w;
            }
        }
    }
    if (fchmod(out, mode) != 0 || fsync(out) != 0) {
        if (err) snprintf(err, errsz, "FLUSH FAILED COPYING PAYLOAD");
        goto done;
    }
    rc = 0;
done:
    if (out >= 0) close(out);
    if (in >= 0) close(in);
    if (rc != 0) unlink(dst);
    return rc;
}

static int copy_tree_state(const char *src, const char *dst,
                           char *err, size_t errsz)
{
    struct stat st;
    DIR *d;
    struct dirent *de;

    if (lstat(src, &st) != 0) {
        if (errno == ENOENT) return 0;
        if (err) snprintf(err, errsz, "CANNOT STAT STATE FOLDER");
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        mode_t mode = st.st_mode & 0777;
        if (mkdir(dst, mode) != 0 && errno != EEXIST) {
            if (err) snprintf(err, errsz, "CANNOT CREATE STATE FOLDER");
            return -1;
        }
        d = opendir(src);
        if (!d) {
            if (err) snprintf(err, errsz, "CANNOT OPEN STATE FOLDER");
            return -1;
        }
        while ((de = readdir(d)) != NULL) {
            char s[768], t[768];
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
                continue;
            if (snprintf(s, sizeof(s), "%s/%s", src, de->d_name) >=
                    (int)sizeof(s) ||
                snprintf(t, sizeof(t), "%s/%s", dst, de->d_name) >=
                    (int)sizeof(t)) {
                closedir(d);
                if (err) snprintf(err, errsz, "STATE PATH TOO LONG");
                return -1;
            }
            if (copy_tree_state(s, t, err, errsz) != 0) {
                closedir(d);
                return -1;
            }
        }
        closedir(d);
        return 0;
    }
    if (S_ISREG(st.st_mode)) {
        mode_t mode = st.st_mode & 0777;
        if (mode == 0) mode = 0600;
        return copy_file_mode(src, dst, mode, err, errsz);
    }
    /* Do not follow or copy links/devices from the old state directory. */
    return 0;
}

static unsigned long long tree_size(const char *path)
{
    struct stat st;
    DIR *d;
    struct dirent *de;
    unsigned long long total = 0;

    if (lstat(path, &st) != 0) return 0;
    if (S_ISREG(st.st_mode)) return (unsigned long long)st.st_size;
    if (!S_ISDIR(st.st_mode)) return 0;
    d = opendir(path);
    if (!d) return 0;
    while ((de = readdir(d)) != NULL) {
        char child[768];
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
            continue;
        if (snprintf(child, sizeof(child), "%s/%s", path, de->d_name) <
            (int)sizeof(child))
            total += tree_size(child);
    }
    closedir(d);
    return total;
}

int oe_payload_source_missing(const char *src_root, char *missing,
                              size_t missing_sz)
{
    size_t i;
    int count = 0;
    size_t used = 0;

    if (missing && missing_sz) missing[0] = '\0';
    if (!src_root) return (int)REQUIRED_COUNT;
    for (i = 0; i < REQUIRED_COUNT; i++) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", src_root, kRequired[i]);
        if (is_reg(path)) continue;
        count++;
        if (missing && missing_sz) {
            size_t n = strlen(kRequired[i]);
            if (used + n + 2 < missing_sz) {
                if (used) missing[used++] = ' ';
                memcpy(missing + used, kRequired[i], n);
                used += n;
                missing[used] = '\0';
            }
        }
    }
    return count;
}

static const char *payload_kind(const char *rel)
{
    return !strcmp(rel, "ssh/authorized_keys") ? "keys"
                                               : "config";
}

int oe_install_payload(const char *src_root, const char *dest_dir,
                       oe_install_progress_fn progress, void *ctx,
                       char *err, size_t errsz)
{
    char staging[512], old[512];
    char missing[512];
    int update;
    size_t i;
    int step = 0;
    unsigned long long need = 0, avail = 0;
    struct statvfs sv;
    char parent[512];
    char *slash;

    if (!src_root || !dest_dir) {
        if (err) snprintf(err, errsz, "INVALID PAYLOAD PATHS");
        return -1;
    }
    if (oe_payload_source_missing(src_root, missing, sizeof(missing)) != 0) {
        if (err) snprintf(err, errsz, "MISSING REQUIRED USB PAYLOAD: %s",
                          missing);
        return -1;
    }
    if (snprintf(staging, sizeof(staging), "%s.updating", dest_dir) >=
            (int)sizeof(staging) ||
        snprintf(old, sizeof(old), "%s.old", dest_dir) >= (int)sizeof(old)) {
        if (err) snprintf(err, errsz, "DESTINATION PATH TOO LONG");
        return -1;
    }
    update = is_dir_not_link(dest_dir);
    if (!update) {
        struct stat st;
        if (lstat(dest_dir, &st) == 0) {
            if (err) snprintf(err, errsz, "DESTINATION EXISTS BUT IS NOT A DIRECTORY");
            return -1;
        }
    }
    snprintf(parent, sizeof(parent), "%s", dest_dir);
    slash = strrchr(parent, '/');
    if (slash) *slash = '\0';
    if (!is_dir_not_link(parent)) {
        if (err) snprintf(err, errsz, "DESTINATION PARENT DOES NOT EXIST");
        return -1;
    }
    if (statvfs(parent, &sv) != 0) {
        if (err) snprintf(err, errsz, "CANNOT CHECK DESTINATION FREE SPACE");
        return -1;
    }
    avail = (unsigned long long)sv.f_bavail *
            (unsigned long long)(sv.f_frsize ? sv.f_frsize : sv.f_bsize);
    for (i = 0; i < REQUIRED_COUNT; i++) {
        char path[512];
        struct stat st;
        snprintf(path, sizeof(path), "%s/%s", src_root, kRequired[i]);
        if (lstat(path, &st) == 0 && S_ISREG(st.st_mode))
            need += (unsigned long long)st.st_size;
    }
    for (i = 0; i < OPTIONAL_COUNT; i++) {
        char path[512];
        struct stat st;
        snprintf(path, sizeof(path), "%s/%s", src_root, kOptional[i]);
        if (lstat(path, &st) == 0 && S_ISREG(st.st_mode))
            need += (unsigned long long)st.st_size;
    }
    if (update) {
        char carplay[512];
        snprintf(carplay, sizeof(carplay), "%s/carplay", dest_dir);
        need += tree_size(carplay);
    }
    if (avail < need + 1024ULL * 1024ULL) {
        if (err) snprintf(err, errsz, "NOT ENOUGH FREE SPACE ON P6");
        return -1;
    }
    if (progress) progress(ctx, 5, "PREPARING PAYLOAD", dest_dir);

    if (is_dir_not_link(old) || is_reg(old)) {
        if (!update && is_dir_not_link(old)) {
            if (rename(old, dest_dir) != 0) {
                if (err) snprintf(err, errsz, "CANNOT RECOVER PREVIOUS PAYLOAD");
                return -1;
            }
            update = 1;
        } else if (remove_tree(old) != 0) {
            if (err) snprintf(err, errsz, "CANNOT CLEAN OLD PAYLOAD BACKUP");
            return -1;
        }
    }
    if (lstat(staging, &(struct stat){0}) == 0) {
        if (remove_tree(staging) != 0) {
            if (err) snprintf(err, errsz, "CANNOT CLEAN STAGING FOLDER");
            return -1;
        }
    }
    if (mkdir(staging, 0755) != 0) {
        if (err) snprintf(err, errsz, "CANNOT CREATE STAGING FOLDER");
        return -1;
    }

    for (i = 0; i < REQUIRED_COUNT; i++) {
        char s[512], d[768];
        step++;
        snprintf(s, sizeof(s), "%s/%s", src_root, kRequired[i]);
        snprintf(d, sizeof(d), "%s/%s", staging, kRequired[i]);
        if (progress)
            progress(ctx, 10 + (int)((step * 50) / (REQUIRED_COUNT + 2)),
                     "COPYING PAYLOAD FILE", kRequired[i]);
        if (copy_file_mode(s, d, 0755, err, errsz) != 0) goto fail;
    }

    for (i = 0; i < OPTIONAL_COUNT; i++) {
        char s[512], d[768], oldf[768];
        mode_t mode = !strcmp(kOptional[i], "ssh/authorized_keys") ? 0600
                                                                   : 0644;
        snprintf(s, sizeof(s), "%s/%s", src_root, kOptional[i]);
        snprintf(d, sizeof(d), "%s/%s", staging, kOptional[i]);
        snprintf(oldf, sizeof(oldf), "%s/%s", dest_dir, kOptional[i]);
        if (is_reg(s)) {
            if (progress)
                progress(ctx, 72, "COPYING OPTIONAL PAYLOAD FILE",
                         kOptional[i]);
            if (copy_file_mode(s, d, mode, err, errsz) != 0) goto fail;
        } else if (update && is_reg(oldf)) {
            if (progress)
                progress(ctx, 74, "PRESERVING EXISTING PAYLOAD FILE",
                         kOptional[i]);
            if (copy_file_mode(oldf, d, mode, err, errsz) != 0) goto fail;
        } else {
            if (progress)
                progress(ctx, 75, "OPTIONAL FILE NOT PRESENT",
                         payload_kind(kOptional[i]));
        }
    }

    if (update) {
        char sc[768], dc[768];
        snprintf(sc, sizeof(sc), "%s/carplay", dest_dir);
        snprintf(dc, sizeof(dc), "%s/carplay", staging);
        if (is_dir_not_link(sc)) {
            if (progress)
                progress(ctx, 80, "PRESERVING CARPLAY STATE", "carplay");
            if (copy_tree_state(sc, dc, err, errsz) != 0) goto fail;
        }
    }

    if (progress) progress(ctx, 90, "SWITCHING PAYLOAD", dest_dir);
    if (update) {
        if (rename(dest_dir, old) != 0) {
            if (err) snprintf(err, errsz, "CANNOT MOVE OLD PAYLOAD ASIDE");
            goto fail;
        }
        if (rename(staging, dest_dir) != 0) {
            if (err) snprintf(err, errsz, "CANNOT INSTALL NEW PAYLOAD");
            rename(old, dest_dir);
            goto fail;
        }
        if (progress) progress(ctx, 96, "REMOVING OLD PAYLOAD", old);
        if (remove_tree(old) != 0) {
            /* New payload is already live; leave old folder for next time. */
            if (progress) progress(ctx, 98, "OLD PAYLOAD CLEANUP INCOMPLETE",
                                   old);
        }
    } else {
        if (rename(staging, dest_dir) != 0) {
            if (err) snprintf(err, errsz, "CANNOT INSTALL PAYLOAD");
            goto fail;
        }
    }
    if (progress) progress(ctx, 100, "PAYLOAD INSTALLED", dest_dir);
    return 0;

fail:
    if (staging[0]) remove_tree(staging);
    return -1;
}
