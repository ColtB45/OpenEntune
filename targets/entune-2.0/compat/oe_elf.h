#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OE_ELF_MAX_SEGMENTS 16

struct oe_elf_segment {
    uint32_t type;
    uint32_t offset;
    uint32_t vaddr;
    uint32_t filesz;
    uint32_t memsz;
    uint32_t flags;
};

struct oe_elf_file {
    unsigned char *data;
    size_t size;
    uint16_t type;
    uint16_t machine;
    uint32_t entry;
    struct oe_elf_segment segs[OE_ELF_MAX_SEGMENTS];
    int nsegs;

    /* Dynamic table values (virtual addresses). */
    int have_dynamic;
    uint32_t symtab;
    uint32_t strtab;
    uint32_t strsz;
    uint32_t syment;
    uint32_t hash;
    uint32_t jmprel;
    uint32_t jmprelsz;
    uint32_t pltrel;
    uint32_t relent;
};

typedef int (*oe_elf_jump_slot_cb)(void *ctx, uint32_t got_vaddr,
                                   const char *name);

int oe_elf_open(const char *path, struct oe_elf_file *out,
                char *err, size_t errsz);
void oe_elf_close(struct oe_elf_file *f);

int oe_elf_find_symbol_value(const struct oe_elf_file *f, const char *name,
                             uint32_t *value);
int oe_elf_walk_jump_slots(const struct oe_elf_file *f,
                           oe_elf_jump_slot_cb cb, void *ctx);
int oe_elf_symbol_count(const struct oe_elf_file *f, uint32_t *out);

#ifdef __cplusplus
}
#endif
