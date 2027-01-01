#include "ifs_image.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HOOK_MARKER "/fs/sd0/p6/openentune/boot.sh"
#define HOOK_BEGIN "# OpenEntune persistent hook (managed block)"
#define HOOK_BLOCK                                                             \
    "# OpenEntune persistent hook (managed block)\n"                         \
    "if test -f /fs/sd0/p6/openentune/boot.sh ;then\n"                       \
    "\tsh /fs/sd0/p6/openentune/boot.sh &\n"                                 \
    "fi\n"                                                                   \
    "# End OpenEntune persistent hook\n\n"
#define ANCHOR_PREFIX "if test -e /fs/U0/HfofshbSnnk.ti"
#define ANCHOR_CD "cd /fs/sd0"

static uint16_t le16(const unsigned char *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_le32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static int read_at(int fd, unsigned long long off, void *buf, size_t len)
{
    unsigned char *p = (unsigned char *)buf;
    while (len > 0) {
        ssize_t n = pread(fd, p, len, (off_t)off);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        p += (size_t)n;
        off += (unsigned long long)n;
        len -= (size_t)n;
    }
    return 0;
}

static int write_at(int fd, unsigned long long off, const void *buf,
                    size_t len)
{
    const unsigned char *p = (const unsigned char *)buf;
    while (len > 0) {
        ssize_t n = pwrite(fd, p, len, (off_t)off);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        p += (size_t)n;
        off += (unsigned long long)n;
        len -= (size_t)n;
    }
    return 0;
}

static int contains(const unsigned char *buf, size_t len, const char *needle)
{
    size_t n = strlen(needle);
    size_t i;
    if (n == 0 || len < n) return 0;
    for (i = 0; i + n <= len; i++)
        if (memcmp(buf + i, needle, n) == 0) return 1;
    return 0;
}

static int inspect_fd(int fd, unsigned long long file_size,
                      struct oe_ifs_info *out, char *err, size_t errsz)
{
    unsigned char head[65536];
    size_t head_len;
    ssize_t ipos = -1;
    size_t i;
    unsigned char flags;
    uint32_t image_size, dir_off, hdr_dir_size;
    unsigned long long dpos, dend;
    int found = 0;

    memset(out, 0, sizeof(*out));
    if (file_size < 128 || (file_size & 3ULL) != 0) {
        if (err) snprintf(err, errsz, "UNEXPECTED IFS IMAGE SIZE");
        return -1;
    }
    head_len = file_size < sizeof(head) ? (size_t)file_size : sizeof(head);
    if (read_at(fd, 0, head, head_len) != 0) {
        if (err) snprintf(err, errsz, "CANNOT READ IFS HEADER");
        return -1;
    }
    for (i = 0; i + 8 <= head_len; i++) {
        if (memcmp(head + i, "imagefs", 7) == 0) {
            ipos = (ssize_t)i;
            break;
        }
    }
    if (ipos < 0) {
        if (err)
            snprintf(err, errsz,
                     "COMPRESSED OR UNSUPPORTED IFS (NO IMAGEFS HEADER)");
        return -1;
    }
    if ((size_t)ipos + 20 > head_len) {
        if (err) snprintf(err, errsz, "TRUNCATED IFS HEADER");
        return -1;
    }
    flags = head[(size_t)ipos + 7];
    if (flags & 0x01u) {
        if (err) snprintf(err, errsz, "BIG-ENDIAN IFS IS UNSUPPORTED");
        return -1;
    }
    image_size = le32(head + (size_t)ipos + 8);
    hdr_dir_size = le32(head + (size_t)ipos + 12);
    dir_off = le32(head + (size_t)ipos + 16);
    if (image_size != 0 && (unsigned long long)image_size != file_size) {
        if (err) snprintf(err, errsz, "IFS SIZE FIELD DOES NOT MATCH FILE");
        return -1;
    }
    if (hdr_dir_size < dir_off || dir_off < 20 ||
        (unsigned long long)ipos + hdr_dir_size > file_size) {
        if (err) snprintf(err, errsz, "INVALID IFS DIRECTORY OFFSET");
        return -1;
    }
    dpos = (unsigned long long)ipos + dir_off;
    dend = (unsigned long long)ipos + hdr_dir_size;
    while (dpos + 4 <= dend) {
        unsigned char attr[24];
        uint16_t esize;
        uint32_t mode, foff, fsize;
        unsigned char *entry = NULL;
        const char *path;
        size_t pathmax;
        if (read_at(fd, dpos, attr, sizeof(attr)) != 0) {
            if (err) snprintf(err, errsz, "CANNOT READ IFS DIRECTORY");
            return -1;
        }
        esize = le16(attr);
        if (esize == 0) break;
        if (esize < sizeof(attr) || dpos + esize > dend) {
            if (err) snprintf(err, errsz, "INVALID IFS DIRECTORY ENTRY");
            return -1;
        }
        mode = le32(attr + 8);
        if ((mode & 0170000u) == 0100000u) {
            if (esize < 33) {
                if (err) snprintf(err, errsz, "TRUNCATED IFS FILE ENTRY");
                return -1;
            }
            entry = (unsigned char *)malloc(esize);
            if (!entry) {
                if (err) snprintf(err, errsz, "OUT OF MEMORY");
                return -1;
            }
            if (read_at(fd, dpos, entry, esize) != 0) {
                free(entry);
                if (err) snprintf(err, errsz, "CANNOT READ IFS FILE ENTRY");
                return -1;
            }
            foff = le32(entry + 24);
            fsize = le32(entry + 28);
            path = (const char *)(entry + 32);
            pathmax = esize - 32;
            {
                size_t plen = 0;
                while (plen < pathmax && path[plen] != '\0') plen++;
                if (plen == strlen("fs/sd0/start.sh") &&
                    memcmp(path, "fs/sd0/start.sh", plen) == 0) {
                    unsigned long long abs = (unsigned long long)ipos + foff;
                    unsigned char *sh;
                    if (fsize == 0 || fsize > 1024u * 1024u ||
                        abs + fsize > file_size) {
                        free(entry);
                        if (err) snprintf(err, errsz, "INVALID START.SH ENTRY");
                        return -1;
                    }
                    sh = (unsigned char *)malloc(fsize);
                    if (!sh) {
                        free(entry);
                        if (err) snprintf(err, errsz, "OUT OF MEMORY");
                        return -1;
                    }
                    if (read_at(fd, abs, sh, fsize) != 0) {
                        free(sh);
                        free(entry);
                        if (err) snprintf(err, errsz, "CANNOT READ START.SH");
                        return -1;
                    }
                    out->valid = 1;
                    out->hooked = contains(sh, fsize, HOOK_MARKER);
                    out->image_size = file_size;
                    out->start_offset = abs;
                    out->start_size = fsize;
                    free(sh);
                    free(entry);
                    found = 1;
                    break;
                }
            }
            free(entry);
        }
        dpos += esize;
    }
    if (!found) {
        if (err) snprintf(err, errsz, "FS/SD0/START.SH NOT FOUND IN IFS");
        return -1;
    }
    return 0;
}

int oe_ifs_inspect(const char *path, struct oe_ifs_info *out,
                   char *err, size_t errsz)
{
    struct stat st;
    int fd, rc;

    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (err) snprintf(err, errsz, "CANNOT OPEN IFS IMAGE");
        return -1;
    }
    if (fstat(fd, &st) != 0 || st.st_size <= 0) {
        close(fd);
        if (err) snprintf(err, errsz, "CANNOT STAT IFS IMAGE");
        return -1;
    }
    rc = inspect_fd(fd, (unsigned long long)st.st_size, out, err, errsz);
    close(fd);
    return rc;
}

static int verify_checksum_fd(int fd, unsigned long long size,
                              unsigned int *csum_out, char *err, size_t errsz)
{
    unsigned char buf[65536];
    unsigned long long left;
    uint32_t sum = 0;
    unsigned char tail[4];
    uint32_t stored;

    if (size < 4 || (size & 3ULL) != 0) {
        if (err) snprintf(err, errsz, "BAD IFS SIZE FOR CHECKSUM");
        return -1;
    }
    left = size - 4;
    {
        unsigned long long off = 0;
        while (left > 0) {
            size_t want = left < sizeof(buf) ? (size_t)left : sizeof(buf);
            size_t i;
            if (read_at(fd, off, buf, want) != 0) {
                if (err) snprintf(err, errsz, "READ FAILED DURING CHECKSUM");
                return -1;
            }
            for (i = 0; i + 4 <= want; i += 4) sum += le32(buf + i);
            off += want;
            left -= want;
        }
    }
    if (read_at(fd, size - 4, tail, 4) != 0) {
        if (err) snprintf(err, errsz, "CANNOT READ IFS CHECKSUM");
        return -1;
    }
    stored = le32(tail);
    if (csum_out) *csum_out = stored;
    if ((uint32_t)(0u - sum) != stored) {
        if (err) snprintf(err, errsz, "IFS CHECKSUM MISMATCH");
        return -1;
    }
    return 0;
}

int oe_ifs_verify_checksum(const char *path, char *err, size_t errsz)
{
    struct stat st;
    int fd, rc;
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (err) snprintf(err, errsz, "CANNOT OPEN IFS IMAGE");
        return -1;
    }
    if (fstat(fd, &st) != 0 || st.st_size <= 0) {
        close(fd);
        if (err) snprintf(err, errsz, "CANNOT STAT IFS IMAGE");
        return -1;
    }
    rc = verify_checksum_fd(fd, (unsigned long long)st.st_size, NULL, err,
                            errsz);
    close(fd);
    return rc;
}

static int copy_raw(const char *src, const char *dst,
                    oe_ifs_progress_fn progress, void *ctx,
                    char *err, size_t errsz, int pct_base, int pct_span)
{
    unsigned char buf[256 * 1024];
    struct stat st;
    int in = -1, out = -1;
    unsigned long long sent = 0, total;
    long long last_pct = -1;
    int rc = -1;

    in = open(src, O_RDONLY);
    if (in < 0) {
        if (err) snprintf(err, errsz, "CANNOT OPEN SOURCE IFS");
        return -1;
    }
    if (fstat(in, &st) != 0 || st.st_size <= 0) {
        if (err) snprintf(err, errsz, "CANNOT STAT SOURCE IFS");
        close(in);
        return -1;
    }
    total = (unsigned long long)st.st_size;
    out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        if (err) snprintf(err, errsz, "CANNOT CREATE DESTINATION IFS");
        close(in);
        return -1;
    }
    if (progress)
        progress(ctx, pct_base, "COPYING IFS IMAGE", dst);
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            if (err) snprintf(err, errsz, "READ FAILED COPYING IFS");
            goto done;
        }
        if (n == 0) break;
        {
            size_t off = 0;
            while (off < (size_t)n) {
                ssize_t w = write(out, buf + off, (size_t)n - off);
                if (w < 0) {
                    if (errno == EINTR) continue;
                    if (err) snprintf(err, errsz, "WRITE FAILED COPYING IFS");
                    goto done;
                }
                if (w == 0) {
                    if (err) snprintf(err, errsz, "SHORT WRITE COPYING IFS");
                    goto done;
                }
                off += (size_t)w;
            }
        }
        sent += (unsigned long long)n;
        if (progress && total > 0) {
            long long pct = pct_base +
                            (long long)((sent * (unsigned long long)pct_span) /
                                        total);
            if (pct != last_pct) {
                progress(ctx, (int)pct, "COPYING IFS IMAGE", dst);
                last_pct = pct;
            }
        }
    }
    if (sent != total) {
        if (err) snprintf(err, errsz, "SHORT COPY OF IFS IMAGE");
        goto done;
    }
    if (fsync(out) != 0) {
        if (err) snprintf(err, errsz, "FLUSH FAILED FOR IFS IMAGE");
        goto done;
    }
    rc = 0;
done:
    if (out >= 0) close(out);
    if (in >= 0) close(in);
    if (rc != 0) unlink(dst);
    return rc;
}

int oe_ifs_copy_image(const char *src_path, const char *dst_path,
                      oe_ifs_progress_fn progress, void *ctx,
                      char *err, size_t errsz)
{
    struct oe_ifs_info info;
    unsigned int csum = 0;
    int fd;

    if (oe_ifs_inspect(src_path, &info, err, errsz) != 0) return -1;
    if (copy_raw(src_path, dst_path, progress, ctx, err, errsz, 0, 85) != 0)
        return -1;
    fd = open(dst_path, O_RDWR);
    if (fd < 0) {
        if (err) snprintf(err, errsz, "CANNOT REOPEN STAGED IFS");
        unlink(dst_path);
        return -1;
    }
    if (verify_checksum_fd(fd, info.image_size, &csum, err, errsz) != 0) {
        close(fd);
        unlink(dst_path);
        return -1;
    }
    close(fd);
    if (progress) progress(ctx, 100, "IFS IMAGE VERIFIED", dst_path);
    return 0;
}

static size_t trim_comments(const unsigned char *in, size_t len,
                            unsigned char *out, size_t cap)
{
    size_t pos = 0, outlen = 0;
    int first = 1;
    while (pos < len && outlen < cap) {
        size_t start = pos, end;
        unsigned char *dst;
        size_t linelen, q = 0;
        while (pos < len && in[pos] != '\n') pos++;
        if (pos < len && in[pos] == '\n') pos++;
        start = start;
        end = pos;
        linelen = end - start;
        if (linelen > 0) {
            int keep_marker = 0;
            size_t mi;
            static const char marker[] = "OpenEntune persistent hook";
            if (linelen >= sizeof(marker) - 1) {
                for (mi = 0; mi + sizeof(marker) - 1 <= linelen; mi++) {
                    if (memcmp(in + start + mi, marker, sizeof(marker) - 1) == 0) {
                        keep_marker = 1;
                        break;
                    }
                }
            }
            while (q < linelen && (in[start + q] == ' ' || in[start + q] == '\t'))
                q++;
            if (first && q + 2 <= linelen && in[start + q] == '#' &&
                in[start + q + 1] == '!') {
                /* keep shebang */
            } else if (!keep_marker && (q >= linelen || in[start + q] == '#')) {
                first = 0;
                continue;
            }
        }
        if (outlen + linelen > cap) return cap + 1;
        dst = out + outlen;
        memcpy(dst, in + start, linelen);
        outlen += linelen;
        first = 0;
    }
    return outlen;
}

int oe_ifs_build_hooked(const char *src_path, const char *dst_path,
                        oe_ifs_progress_fn progress, void *ctx,
                        char *err, size_t errsz)
{
    struct oe_ifs_info info, check;
    unsigned char *sh = NULL, *tmp = NULL, *patched = NULL, *trimmed = NULL;
    size_t sh_cap, patched_len;
    size_t anchor_off = 0;
    int anchors = 0;
    unsigned long long off;
    int fd = -1;
    int rc = -1;
    uint32_t sum = 0;
    unsigned char tail[4];

    if (oe_ifs_inspect(src_path, &info, err, errsz) != 0) return -1;
    if (info.hooked) {
        if (err) snprintf(err, errsz, "SOURCE IFS IS ALREADY HOOKED");
        return -1;
    }
    if (copy_raw(src_path, dst_path, progress, ctx, err, errsz, 0, 55) != 0)
        return -1;

    sh_cap = info.start_size;
    sh = (unsigned char *)malloc(sh_cap);
    patched = (unsigned char *)malloc(sh_cap * 2 + 2048);
    tmp = (unsigned char *)malloc(sh_cap * 2 + 2048);
    trimmed = (unsigned char *)malloc(sh_cap * 2 + 2048);
    if (!sh || !patched || !tmp || !trimmed) {
        if (err) snprintf(err, errsz, "OUT OF MEMORY");
        goto done;
    }
    fd = open(dst_path, O_RDWR);
    if (fd < 0) {
        if (err) snprintf(err, errsz, "CANNOT REOPEN STAGED IFS");
        goto done;
    }
    if (read_at(fd, info.start_offset, sh, info.start_size) != 0) {
        if (err) snprintf(err, errsz, "CANNOT READ START.SH FROM STAGED IFS");
        goto done;
    }
    /* Find a safe top-level insertion point without assuming one exact stock
     * script.  Prefer the USB launcher boundary; if a firmware revision moves
     * it, fall back to the stable `cd /fs/sd0` startup line.  Indented copies
     * in sleep/retry blocks are ignored.  If neither is uniquely identifiable,
     * fail closed and leave the boot image untouched. */
    {
        size_t pos = 0;
        size_t cd_end = 0;
        int cds = 0;
        while (pos < sh_cap) {
            size_t linestart = pos;
            size_t q = pos;
            size_t lineend;
            while (pos < sh_cap && sh[pos] != '\n') pos++;
            lineend = pos;
            while (q < lineend && (sh[q] == ' ' || sh[q] == '\t')) q++;
            if (q == linestart) {
                size_t len = lineend - q;
                if (len >= strlen(ANCHOR_PREFIX) &&
                    memcmp(sh + q, ANCHOR_PREFIX, strlen(ANCHOR_PREFIX)) == 0) {
                    anchors++;
                    anchor_off = linestart;
                } else if (len == strlen(ANCHOR_CD) &&
                           memcmp(sh + q, ANCHOR_CD, strlen(ANCHOR_CD)) == 0) {
                    cds++;
                    cd_end = (pos < sh_cap) ? pos + 1 : pos;
                }
            }
            if (pos < sh_cap) pos++;
        }
        if (anchors != 1) {
            if (anchors == 0 && cds == 1) {
                anchor_off = cd_end;
            } else {
                if (err)
                    snprintf(err, errsz,
                             "IFS HOOK ANCHOR NOT FOUND OR NOT UNIQUE");
                goto done;
            }
        }
    }
    {
        const char *block = HOOK_BLOCK;
        size_t block_len = strlen(block);
        size_t before = anchor_off;
        size_t after = sh_cap - anchor_off;
        memcpy(patched, sh, before);
        memcpy(patched + before, block, block_len);
        memcpy(patched + before + block_len, sh + anchor_off, after);
        patched_len = before + block_len + after;
    }
    if (patched_len > sh_cap) {
        size_t tlen = trim_comments(patched, patched_len, trimmed,
                                    sh_cap * 2 + 2048);
        if (tlen > sh_cap) {
            if (err)
                snprintf(err, errsz,
                         "PATCHED START.SH DOES NOT FIT ORIGINAL SLOT");
            goto done;
        }
        memcpy(patched, trimmed, tlen);
        patched_len = tlen;
    }
    while (patched_len < sh_cap) patched[patched_len++] = '\n';
    if (write_at(fd, info.start_offset, patched, sh_cap) != 0) {
        if (err) snprintf(err, errsz, "CANNOT WRITE PATCHED START.SH");
        goto done;
    }
    if (progress) progress(ctx, 65, "COMPUTING IFS CHECKSUM", dst_path);
    off = 0;
    {
        unsigned long long left = info.image_size - 4;
        unsigned char buf[65536];
        while (left > 0) {
            size_t want = left < sizeof(buf) ? (size_t)left : sizeof(buf);
            size_t i;
            if (read_at(fd, off, buf, want) != 0) {
                if (err) snprintf(err, errsz, "READ FAILED DURING CHECKSUM");
                goto done;
            }
            /* Guard against a read chunk split in the middle of a word. */
            if ((want & 3u) != 0) {
                if (err) snprintf(err, errsz, "BAD CHECKSUM CHUNK");
                goto done;
            }
            for (i = 0; i + 4 <= want; i += 4) sum += le32(buf + i);
            off += want;
            left -= want;
        }
    }
    put_le32(tail, (uint32_t)(0u - sum));
    if (write_at(fd, info.image_size - 4, tail, 4) != 0) {
        if (err) snprintf(err, errsz, "CANNOT WRITE IFS CHECKSUM");
        goto done;
    }
    if (fsync(fd) != 0) {
        if (err) snprintf(err, errsz, "FLUSH FAILED FOR HOOKED IFS");
        goto done;
    }
    close(fd);
    fd = -1;
    if (oe_ifs_inspect(dst_path, &check, err, errsz) != 0 ||
        !check.hooked || check.start_size != info.start_size) {
        if (err && !err[0]) snprintf(err, errsz, "HOOK NOT PRESENT AFTER PATCH");
        goto done;
    }
    if (oe_ifs_verify_checksum(dst_path, err, errsz) != 0) goto done;
    if (progress) progress(ctx, 90, "HOOKED IFS IMAGE VERIFIED", dst_path);
    rc = 0;
done:
    if (fd >= 0) close(fd);
    free(sh);
    free(patched);
    free(tmp);
    free(trimmed);
    if (rc != 0) unlink(dst_path);
    return rc;
}
