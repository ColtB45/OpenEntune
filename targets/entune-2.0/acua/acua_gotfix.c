#include "acua_gotfix.h"

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "oe_elf.h"

struct patch_ctx {
    void *handle;
    unsigned base;
    int patched;
    int failed;
    int total;
};

static int patch_one(void *arg, uint32_t got_vaddr, const char *name)
{
    struct patch_ctx *ctx = (struct patch_ctx *)arg;
    void *addr;
    const char *err;

    ctx->total++;
    dlerror();
    addr = dlsym(ctx->handle, name);
    err = dlerror();
    if (err || !addr) {
        /* libacua has no DT_NEEDED; resolve preloaded libcpp/libc symbols
         * through the global scope as well. */
        dlerror();
        addr = dlsym(RTLD_DEFAULT, name);
        err = dlerror();
    }
    if (err || !addr) {
        if (ctx->failed < 12)
            printf("  gotfix: unresolved %s (slot 0x%06x)\n", name,
                   got_vaddr);
        ctx->failed++;
        return 0;
    }
    *(uint32_t *)(uintptr_t)(ctx->base + got_vaddr) = (uint32_t)(uintptr_t)addr;
    ctx->patched++;
    return 0;
}

static int find_bias(struct oe_elf_file *elf, void *handle, unsigned *base_out)
{
    static const char *const candidates[] = {
        "_sys_GetPno",
        "_sys_SetupMM21API",
        "Backup_DataRd",
        "Backup_DataWt",
        "_sys_RcvMsg",
        "VoiceIn_AddBuffer",
        "_Z24Sw_Manager_DeliveryEntrytjhhttt",
        NULL
    };
    unsigned base = 0;
    int have = 0;
    int i;

    for (i = 0; candidates[i]; i++) {
        uint32_t stval = 0;
        void *addr;
        unsigned cand;
        if (oe_elf_find_symbol_value(elf, candidates[i], &stval) != 0)
            continue;
        dlerror();
        addr = dlsym(handle, candidates[i]);
        if (!addr || dlerror())
            continue;
        cand = (unsigned)(uintptr_t)addr - stval;
        if (!have) {
            base = cand;
            have = 1;
        } else if (cand != base) {
            fprintf(stderr,
                    "gotfix: symbol base mismatch (%s gives 0x%08x vs 0x%08x)\n",
                    candidates[i], cand, base);
            return -1;
        }
    }
    if (!have || base == 0) {
        fprintf(stderr, "gotfix: could not determine ELF load bias\n");
        return -1;
    }
    *base_out = base;
    return 0;
}

int acua_gotfix_open(void *handle, const char *path, unsigned *base_out)
{
    struct oe_elf_file elf;
    struct patch_ctx ctx;
    char err[128];
    unsigned base = 0;
    int rc;

    if (!handle || !path) return -1;
    if (oe_elf_open(path, &elf, err, sizeof(err)) != 0) {
        fprintf(stderr, "gotfix: cannot parse %s: %s\n", path, err);
        return -1;
    }
    if (find_bias(&elf, handle, &base) != 0) {
        oe_elf_close(&elf);
        return -1;
    }
    memset(&ctx, 0, sizeof(ctx));
    ctx.handle = handle;
    ctx.base = base;
    rc = oe_elf_walk_jump_slots(&elf, patch_one, &ctx);
    oe_elf_close(&elf);
    if (rc != 0 || ctx.total == 0) {
        fprintf(stderr, "gotfix: relocation walk failed for %s\n", path);
        return -1;
    }
    printf("gotfix: %d patched, %d unresolved, of %d slots\n", ctx.patched,
           ctx.failed, ctx.total);
    if (base_out) *base_out = base;
    return ctx.patched;
}
