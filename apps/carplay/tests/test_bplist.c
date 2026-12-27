/* cp-app host test: binary property list encoder/decoder (ported from the
 * GPLv3 nbt_carplay host test, Copyright (C) 2026 Valentin Radu).
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bplist/Bplist.h"

static int g_failed;
static void check(const char *what, int ok) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_failed = 1;
}

static void round_trip(const char *what, const char *name) {
    struct bp *d = bp_dict(), *back;
    unsigned char *enc;
    unsigned n = 0;
    const char *t;
    bp_set(d, "name", bp_str(name));
    enc = bp_encode(d, &n);
    back = enc ? bp_decode(enc, n) : 0;
    t = back ? bp_text(back, "name") : 0;
    check(what, t && !strcmp(t, name));
    bp_free(back);
    free(enc);
    bp_free(d);
}

static struct bp *decode_objects(const unsigned char *objs, unsigned n,
                                 const unsigned char *offsets,
                                 unsigned count) {
    unsigned char b[512];
    unsigned at = 8, i;
    memcpy(b, "bplist00", 8);
    memcpy(b + at, objs, n);
    at += n;
    {
        const unsigned table = at;
        for (i = 0; i < count; ++i) b[at++] = (unsigned char)(8 + offsets[i]);
        memset(b + at, 0, 32);
        b[at + 6] = 1;
        b[at + 7] = 1;
        b[at + 15] = (unsigned char)count;
        b[at + 23] = 0;
        b[at + 31] = (unsigned char)table;
        at += 32;
    }
    return bp_decode(b, at);
}

int main(void) {
    round_trip("ASCII name", "iPhone");
    round_trip("2-byte UTF-8 (c3 a9)", "Andr\xc3\xa9's iPhone");
    round_trip("3-byte UTF-8 (e2 82 ac)", "\xe2\x82\xac iPhone");
    round_trip("4-byte UTF-8 (emoji)", "Valentin\xf0\x9f\x9a\x97 iPhone");
    round_trip("two emoji in a row", "\xf0\x9f\x98\x80\xf0\x9f\x9a\x97");
    {
        static const unsigned char objs[] = {0x63, 0x00, 0x61, 0xd8,
                                             0x3d, 0xde, 0x97};
        static const unsigned char offs[] = {0};
        struct bp *v = decode_objects(objs, sizeof(objs), offs, 1);
        check("UTF-16 surrogate pair -> 4-byte UTF-8",
              v && v->type == BP_STR && v->n == 5 &&
                  !memcmp(v->s, "a\xf0\x9f\x9a\x97", 5));
        bp_free(v);
    }
    {
        static const unsigned char objs[] = {0x4f, 0x13, 0, 0, 0, 0,
                                             0xff, 0xff, 0xff, 0xff, 1, 2, 3};
        static const unsigned char offs[] = {0};
        struct bp *v = decode_objects(objs, sizeof(objs), offs, 1);
        check("a count larger than the data is refused", v == 0);
        bp_free(v);
    }
    {
        unsigned char objs[200], offs[64];
        unsigned i, at = 0;
        struct bp *v;
        for (i = 0; i < 40; ++i) {
            offs[i] = (unsigned char)at;
            objs[at++] = 0xa2;
            objs[at++] = (unsigned char)(i + 1);
            objs[at++] = (unsigned char)(i + 1);
        }
        offs[40] = (unsigned char)at;
        objs[at++] = 0x08;
        v = decode_objects(objs, at, offs, 41);
        check("shared references that expand without end are refused", v == 0);
        bp_free(v);
    }
    {
        static unsigned char b[300000];
        const unsigned sizes[2] = {2000, 200000}, refs[2] = {20000, 1};
        unsigned k;
        for (k = 0; k < 2; ++k) {
            unsigned at = 8, i, o1, table;
            struct bp *v;
            memcpy(b, "bplist00", 8);
            b[at++] = 0xaf;
            b[at++] = 0x11;
            b[at++] = (unsigned char)(refs[k] >> 8);
            b[at++] = (unsigned char)refs[k];
            for (i = 0; i < refs[k]; ++i) {
                b[at++] = 0;
                b[at++] = 1;
            }
            o1 = at;
            b[at++] = 0x4f;
            b[at++] = 0x12;
            b[at++] = (unsigned char)(sizes[k] >> 24);
            b[at++] = (unsigned char)(sizes[k] >> 16);
            b[at++] = (unsigned char)(sizes[k] >> 8);
            b[at++] = (unsigned char)sizes[k];
            memset(b + at, 0x5a, sizes[k]);
            at += sizes[k];
            table = at;
            memset(b + at, 0, 8);
            b[at + 3] = 8;
            b[at + 4] = (unsigned char)(o1 >> 24);
            b[at + 5] = (unsigned char)(o1 >> 16);
            b[at + 6] = (unsigned char)(o1 >> 8);
            b[at + 7] = (unsigned char)o1;
            at += 8;
            memset(b + at, 0, 32);
            b[at + 6] = 4;
            b[at + 7] = 2;
            b[at + 15] = 2;
            b[at + 28] = (unsigned char)(table >> 24);
            b[at + 29] = (unsigned char)(table >> 16);
            b[at + 30] = (unsigned char)(table >> 8);
            b[at + 31] = (unsigned char)table;
            at += 32;
            v = bp_decode(b, at);
            if (!k)
                check("shared references to a large data object are refused",
                      v == 0);
            else
                check("one 200 KB data object still decodes",
                      v && v->type == BP_ARRAY && v->n == 1 &&
                          v->items[0]->type == BP_DATA &&
                          v->items[0]->n == 200000);
            bp_free(v);
        }
    }
    printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed;
}
