#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct oe_sha256_ctx {
    uint32_t state[8];
    uint64_t bitlen;
    unsigned char data[64];
    size_t datalen;
};

void oe_sha256_init(struct oe_sha256_ctx *ctx);
void oe_sha256_update(struct oe_sha256_ctx *ctx, const void *data, size_t len);
void oe_sha256_final(struct oe_sha256_ctx *ctx, unsigned char out[32]);
void oe_sha256_to_hex(const unsigned char digest[32], char out[65]);

/* Hash a file and return lowercase hex.  Returns 0 on success. */
int oe_sha256_file(const char *path, char hex[65], char *err, size_t errsz);

#ifdef __cplusplus
}
#endif
