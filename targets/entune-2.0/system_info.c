/* Entune 2.0 system identity/firmware reader.
 *
 * Mirrors the fields that Android-Auto-on-Entune-13.5CY/tools/start.sh
 * collects into ident.txt from the SPID NVRAM files, the version .dat files,
 * USRCONF and uname().  Shared by the stock USB menu and openentuned's
 * double-APPS selector System Info screen.
 */
#include "system_info.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>

static void trim_tail(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = '\0';
}

static void printable_prefix(const unsigned char *raw, int n,
                             char *out, size_t outsz)
{
    size_t j = 0;
    int i;
    for (i = 0; i < n && raw[i] >= 32 && raw[i] < 127; i++) {
        if (j + 1 < outsz) out[j++] = (char)raw[i];
    }
    out[j] = '\0';
    trim_tail(out);
}

static int file_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static void read_spid_field(const char *path, long off, int len,
                            char *out, size_t outsz)
{
    unsigned char raw[64];
    FILE *f;
    int n;

    out[0] = '\0';
    if (len > (int)sizeof(raw)) len = (int)sizeof(raw);
    f = fopen(path, "rb");
    if (!f) return;
    if (fseek(f, off, SEEK_SET) != 0) {
        fclose(f);
        return;
    }
    n = (int)fread(raw, 1, (size_t)len, f);
    fclose(f);
    if (n > 0) printable_prefix(raw, n, out, outsz);
}

static void set_default(char *dst, size_t dstsz, const char *fallback)
{
    if (!dst[0]) snprintf(dst, dstsz, "%s", fallback);
}

static int hex_digit(unsigned char c)
{
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10);
    return -1;
}

/* 13cymain_version.dat's last field is a firmware code whose final hex byte
 * is the release number: 01010192 -> 0146, 010101A7 -> 0167. */
static int release_from_main_fw(const char *fw, unsigned *release)
{
    size_t n = strlen(fw);
    int hi, lo;

    if (n < 2) return -1;
    hi = hex_digit((unsigned char)fw[n - 2]);
    lo = hex_digit((unsigned char)fw[n - 1]);
    if (hi < 0 || lo < 0) return -1;
    *release = (unsigned)((hi << 4) | lo);
    return 0;
}

static void set_identity(struct oe_system_info *out)
{
    unsigned release = 0;
    int have_platform = strcmp(out->platform, "UNKNOWN") != 0;
    int have_fw = strcmp(out->main_fw, "NOT FOUND") != 0;

    if (have_platform && release_from_main_fw(out->main_fw, &release) == 0) {
        snprintf(out->identity, sizeof(out->identity), "%s_%04u (%s)",
                 out->platform, release, out->main_fw);
    } else if (have_platform) {
        snprintf(out->identity, sizeof(out->identity), "%s", out->platform);
    } else if (have_fw) {
        snprintf(out->identity, sizeof(out->identity), "%s", out->main_fw);
    } else {
        snprintf(out->identity, sizeof(out->identity), "UNKNOWN");
    }
}

static void read_all_first_field(const char *path, int field_index,
                                 char *out, size_t outsz)
{
    char line[512];
    char *p, *end;
    int field = 1;
    FILE *f = fopen(path, "rb");

    out[0] = '\0';
    if (!f) return;
    if (!fgets(line, sizeof(line), f)) {
        fclose(f);
        return;
    }
    fclose(f);

    p = line;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        end = p;
        while (*end && !isspace((unsigned char)*end)) end++;
        if (field == field_index) {
            char tmp[256];
            int n = (int)(end - p);
            if (n > (int)sizeof(tmp) - 1) n = (int)sizeof(tmp) - 1;
            memcpy(tmp, p, (size_t)n);
            tmp[n] = '\0';
            printable_prefix((const unsigned char *)tmp, n, out, outsz);
            return;
        }
        field++;
        if (!*end) break;
        p = end + 1;
    }
}

static void read_j5_version(char *out, size_t outsz)
{
    unsigned char raw[128];
    int n;
    FILE *f = fopen("/fs/sd0/j5_version.dat", "rb");

    out[0] = '\0';
    if (!f) return;
    n = (int)fread(raw, 1, sizeof(raw), f);
    fclose(f);
    if (n > 0) printable_prefix(raw, n, out, outsz);
}

static void read_nav_version(char *out, size_t outsz)
{
    char line[512];
    FILE *f = fopen("/fs/sd0/usrconf/USRCONF", "rb");

    out[0] = '\0';
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "NAV_APL_VERSION")) {
            {
                char *p = line;
                while (*p && isspace((unsigned char)*p)) p++;
                while (*p && !isspace((unsigned char)*p)) p++; /* name */
                while (*p && isspace((unsigned char)*p)) p++;
                {
                    char tmp[128];
                    char *e = p;
                    int n;
                    while (*e && !isspace((unsigned char)*e)) e++;
                    n = (int)(e - p);
                    if (n > (int)sizeof(tmp) - 1) n = (int)sizeof(tmp) - 1;
                    memcpy(tmp, p, (size_t)n);
                    tmp[n] = '\0';
                    printable_prefix((const unsigned char *)tmp, n, out, outsz);
                }
            }
            break;
        }
    }
    fclose(f);
}

int oe_read_system_info(struct oe_system_info *out)
{
    const char *srid;
    char mainp[256], serp[256];
    struct utsname uts;

    if (!out) return -1;
    memset(out, 0, sizeof(*out));

    if (file_exists("/fs/sd0/p3/sys/srid/SPID_0120"))
        srid = "/fs/sd0/p3/sys/srid";
    else if (file_exists("/fs/backup/SPID_0120"))
        srid = "/fs/backup";
    else
        srid = "/fs/sd0/p3/sys/srid";

    snprintf(mainp, sizeof(mainp), "%s/SPID_0120", srid);
    snprintf(serp, sizeof(serp), "%s/SPID_0092", srid);

    read_spid_field(mainp, 24, 11, out->dist, sizeof(out->dist));
    read_spid_field(mainp, 45, 11, out->part, sizeof(out->part));
    read_spid_field(mainp, 60, 11, out->model, sizeof(out->model));
    read_spid_field(mainp, 97, 15, out->vehicle, sizeof(out->vehicle));
    read_spid_field(mainp, 193, 13, out->platform, sizeof(out->platform));
    read_spid_field(serp, 24, 16, out->serial, sizeof(out->serial));

    if (!strcmp(out->dist, "BAD")) out->dist[0] = '\0';
    set_default(out->dist, sizeof(out->dist), "UNKNOWN");
    set_default(out->part, sizeof(out->part), "UNKNOWN");
    set_default(out->model, sizeof(out->model), "UNKNOWN");
    set_default(out->platform, sizeof(out->platform), "UNKNOWN");
    set_default(out->vehicle, sizeof(out->vehicle), "UNKNOWN");
    set_default(out->serial, sizeof(out->serial), "UNKNOWN");

    read_all_first_field("/fs/sd0/13cymain_version.dat", 4,
                         out->main_fw, sizeof(out->main_fw));
    read_j5_version(out->j5_fw, sizeof(out->j5_fw));
    read_nav_version(out->nav_fw, sizeof(out->nav_fw));

    set_default(out->main_fw, sizeof(out->main_fw), "NOT FOUND");
    set_default(out->j5_fw, sizeof(out->j5_fw), "NOT FOUND");
    set_default(out->nav_fw, sizeof(out->nav_fw), "NOT FOUND");
    set_identity(out);

    if (uname(&uts) == 0) {
        snprintf(out->os_sys, sizeof(out->os_sys), "%s", uts.sysname);
        snprintf(out->os_release, sizeof(out->os_release), "%s", uts.release);
        snprintf(out->os_version, sizeof(out->os_version), "%s", uts.version);
    } else {
        snprintf(out->os_sys, sizeof(out->os_sys), "UNKNOWN");
        snprintf(out->os_release, sizeof(out->os_release), "UNKNOWN");
        snprintf(out->os_version, sizeof(out->os_version), "UNKNOWN");
    }
    return 0;
}
