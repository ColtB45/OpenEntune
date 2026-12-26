#include <pwd.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static struct passwd root_pw;
static char root_name[] = "root";
static char root_passwd[] = "";
static char root_gecos[] = "root";
static char root_dir[] = "/tmp/root";
static char root_shell_ksh[] = "/proc/boot/ksh";
static char root_shell_sh[] = "/bin/sh";

struct passwd *getpwnam(const char *name) {
    if (name != NULL && strcmp(name, "root") == 0) {
        root_pw.pw_name = root_name;
        root_pw.pw_passwd = root_passwd;
        root_pw.pw_uid = 0;
        root_pw.pw_gid = 0;
        root_pw.pw_gecos = root_gecos;
        root_pw.pw_dir = root_dir;
        root_pw.pw_shell = (access("/bin/sh", X_OK) == 0) ? root_shell_sh : root_shell_ksh;
        return &root_pw;
    }
    return NULL;
}

struct passwd *getpwuid(uid_t uid) {
    if (uid == 0) {
        return getpwnam("root");
    }
    return NULL;
}

int vasprintf(char **strp, const char *fmt, va_list ap) {
    va_list ap_copy;
    va_copy(ap_copy, ap);
    int len = vsnprintf(NULL, 0, fmt, ap_copy);
    va_end(ap_copy);
    if (len < 0) {
        *strp = NULL;
        return -1;
    }
    char *buf = (char *)malloc((size_t)len + 1);
    if (!buf) {
        *strp = NULL;
        return -1;
    }
    int ret = vsnprintf(buf, (size_t)len + 1, fmt, ap);
    if (ret < 0) {
        free(buf);
        *strp = NULL;
        return -1;
    }
    *strp = buf;
    return ret;
}
