/* Small libc gaps that AOSP libavc expects but QNX 6.5 does not provide. */
#include <stddef.h>

size_t strnlen(const char *s, size_t maxlen) {
    size_t n = 0;
    while (n < maxlen && s[n] != '\0') n++;
    return n;
}
