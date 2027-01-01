#include "oe_state.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int writable_dir(const char *p)
{
    return is_dir(p) && access(p, W_OK) == 0;
}

static int ensure_dir(const char *p)
{
    if (is_dir(p)) return 0;
    return mkdir(p, 0700) == 0 || (errno == EEXIST && is_dir(p)) ? 0 : -1;
}

int oe_state_dir(char *out, size_t outsz, int create)
{
    const char *env = getenv("OPENENTUNE_STATE_DIR");
    if (!out || outsz == 0) return -1;

    if (env && *env) {
        if (create) ensure_dir(env);
        return snprintf(out, outsz, "%s", env) < (int)outsz ? 0 : -1;
    }

    if (writable_dir("/fs/sd0/p6/openentune"))
        return snprintf(out, outsz, "%s", "/fs/sd0/p6/openentune") < (int)outsz
                   ? 0 : -1;

    if (writable_dir("/map/openentune") ||
        (create && writable_dir("/map") && ensure_dir("/map/openentune") == 0))
        return snprintf(out, outsz, "%s", "/map/openentune") < (int)outsz
                   ? 0 : -1;

    if (create) ensure_dir("/tmp/openentune");
    return snprintf(out, outsz, "%s", "/tmp/openentune") < (int)outsz ? 0 : -1;
}

int oe_state_file(const char *name, char *out, size_t outsz, int create)
{
    char dir[256];
    if (!name || !*name) return -1;
    if (oe_state_dir(dir, sizeof(dir), create) != 0) return -1;
    if (snprintf(out, outsz, "%s/%s", dir, name) >= (int)outsz) return -1;
    return 0;
}

int oe_state_write(const char *name, const void *data, size_t len)
{
    char dir[256], path[340], tmp[380];
    int fd;
    size_t off = 0;

    if (oe_state_dir(dir, sizeof(dir), 1) != 0) return -1;
    if (snprintf(path, sizeof(path), "%s/%s", dir, name) >= (int)sizeof(path))
        return -1;
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp))
        return -1;
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    while (off < len) {
        ssize_t n = write(fd, (const unsigned char *)data + off, len - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            unlink(tmp);
            return -1;
        }
        if (n == 0) {
            close(fd);
            unlink(tmp);
            return -1;
        }
        off += (size_t)n;
    }
    if (fsync(fd) != 0) {
        close(fd);
        unlink(tmp);
        return -1;
    }
    close(fd);
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}
