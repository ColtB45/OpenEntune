#include "oe_elf.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Minimal ELF32 little-endian reader.  QNX 6.5 firmware binaries are stripped
 * and usually have no section headers, so everything here comes from the ELF
 * program headers and PT_DYNAMIC. */
#define EI_CLASS 4
#define EI_DATA 5
#define ELFCLASS32 1
#define ELFDATA2LSB 1
#define EM_ARM 40
#define PT_LOAD 1
#define PT_DYNAMIC 2
#define PF_W 2
#define R_ARM_JUMP_SLOT 22

static uint16_t rd16(const unsigned char *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void set_err(char *err, size_t errsz, const char *msg)
{
    if (err && errsz) snprintf(err, errsz, "%s", msg);
}

static int cstr_fits(const char *s, size_t maxlen)
{
    size_t i;
    for (i = 0; i < maxlen; i++)
        if (s[i] == '\0') return 1;
    return 0;
}

static int read_file(const char *path, unsigned char **data, size_t *size,
                     char *err, size_t errsz)
{
    struct stat st;
    int fd;
    unsigned char *buf;
    size_t got = 0;

    fd = open(path, O_RDONLY);
    if (fd < 0) {
        set_err(err, errsz, "cannot open ELF file");
        return -1;
    }
    if (fstat(fd, &st) != 0 || st.st_size <= 0) {
        close(fd);
        set_err(err, errsz, "cannot stat ELF file");
        return -1;
    }
    buf = (unsigned char *)malloc((size_t)st.st_size);
    if (!buf) {
        close(fd);
        set_err(err, errsz, "out of memory reading ELF");
        return -1;
    }
    while (got < (size_t)st.st_size) {
        ssize_t n = read(fd, buf + got, (size_t)st.st_size - got);
        if (n < 0) {
            if (errno == EINTR) continue;
            free(buf);
            close(fd);
            set_err(err, errsz, "read failed for ELF file");
            return -1;
        }
        if (n == 0) break;
        got += (size_t)n;
    }
    close(fd);
    if (got != (size_t)st.st_size) {
        free(buf);
        set_err(err, errsz, "short read for ELF file");
        return -1;
    }
    *data = buf;
    *size = got;
    return 0;
}

static int vaddr_to_off(const struct oe_elf_file *f, uint32_t vaddr,
                        uint32_t *off)
{
    int i;
    for (i = 0; i < f->nsegs; i++) {
        const struct oe_elf_segment *s = &f->segs[i];
        if (s->type != PT_LOAD) continue;
        if (vaddr >= s->vaddr && vaddr - s->vaddr < s->filesz) {
            *off = s->offset + (vaddr - s->vaddr);
            return 0;
        }
    }
    return -1;
}

void oe_elf_close(struct oe_elf_file *f)
{
    if (!f) return;
    free(f->data);
    memset(f, 0, sizeof(*f));
}

int oe_elf_open(const char *path, struct oe_elf_file *out,
                char *err, size_t errsz)
{
    struct oe_elf_file f;
    uint32_t phoff, phentsize, phnum;
    uint16_t etype, emach, phnum16;
    uint32_t i;
    const unsigned char *d;

    if (!path || !out) {
        set_err(err, errsz, "invalid ELF argument");
        return -1;
    }
    memset(out, 0, sizeof(*out));
    memset(&f, 0, sizeof(f));
    if (read_file(path, &f.data, &f.size, err, errsz) != 0) return -1;
    if (f.size < 52 || memcmp(f.data, "\x7f""ELF", 4) != 0 ||
        f.data[EI_CLASS] != ELFCLASS32 || f.data[EI_DATA] != ELFDATA2LSB) {
        set_err(err, errsz, "not a little-endian ELF32 file");
        oe_elf_close(&f);
        return -1;
    }
    etype = rd16(f.data + 16);
    emach = rd16(f.data + 18);
    if (emach != EM_ARM) {
        set_err(err, errsz, "ELF is not ARM");
        oe_elf_close(&f);
        return -1;
    }
    f.type = etype;
    f.machine = emach;
    f.entry = rd32(f.data + 24);
    phoff = rd32(f.data + 28);
    phentsize = rd16(f.data + 42);
    phnum16 = rd16(f.data + 44);
    phnum = phnum16;
    if (phoff > f.size || phentsize < 32 || phnum == 0 ||
        (uint64_t)phoff + (uint64_t)phentsize * phnum > f.size) {
        set_err(err, errsz, "invalid ELF program header table");
        oe_elf_close(&f);
        return -1;
    }

    d = f.data;
    for (i = 0; i < phnum && f.nsegs < OE_ELF_MAX_SEGMENTS; i++) {
        const unsigned char *p = d + phoff + i * phentsize;
        struct oe_elf_segment s;
        s.type = rd32(p + 0);
        s.offset = rd32(p + 4);
        s.vaddr = rd32(p + 8);
        s.filesz = rd32(p + 16);
        s.memsz = rd32(p + 20);
        s.flags = rd32(p + 24);
        if (s.type == PT_LOAD && (s.offset > f.size ||
                                  s.filesz > f.size - s.offset)) {
            set_err(err, errsz, "ELF PT_LOAD exceeds file size");
            oe_elf_close(&f);
            return -1;
        }
        f.segs[f.nsegs++] = s;
        if (s.type == PT_DYNAMIC) {
            uint32_t off = s.offset;
            uint32_t end = s.offset + s.filesz;
            while (off + 8 <= end && off + 8 <= f.size) {
                int32_t tag = (int32_t)rd32(d + off);
                uint32_t val = rd32(d + off + 4);
                if (tag == 0) break;
                switch (tag) {
                case 5: f.strtab = val; break;
                case 6: f.symtab = val; break;
                case 10: f.strsz = val; break;
                case 11: f.syment = val; break;
                case 4: f.hash = val; break;
                case 23: f.jmprel = val; break;
                case 2: f.jmprelsz = val; break;
                case 20: f.pltrel = val; break;
                case 19: f.relent = val; break;
                default: break;
                }
                f.have_dynamic = 1;
                off += 8;
            }
        }
    }
    *out = f;
    return 0;
}

int oe_elf_symbol_count(const struct oe_elf_file *f, uint32_t *out)
{
    uint32_t off;
    if (!f || !out || !f->have_dynamic || !f->hash) return -1;
    if (vaddr_to_off(f, f->hash, &off) != 0 || off + 8 > f->size) return -1;
    *out = rd32(f->data + off + 4); /* DT_HASH: nbucket, nchain */
    return 0;
}

int oe_elf_find_symbol_value(const struct oe_elf_file *f, const char *name,
                             uint32_t *value)
{
    uint32_t nchain = 0, symoff, stroff;
    uint32_t i, syment;
    const unsigned char *d;

    if (!f || !name || !value || !f->have_dynamic) return -1;
    if (oe_elf_symbol_count(f, &nchain) != 0 || f->syment < 16) return -1;
    if (vaddr_to_off(f, f->symtab, &symoff) != 0 ||
        vaddr_to_off(f, f->strtab, &stroff) != 0) return -1;
    if (f->strsz && stroff > f->size) return -1;
    syment = f->syment;
    d = f->data;
    for (i = 1; i < nchain; i++) {
        uint64_t entry = (uint64_t)symoff + (uint64_t)i * syment;
        uint32_t nameoff, stval;
        size_t maxlen;
        if (entry + 16 > f->size) break;
        nameoff = rd32(d + entry);
        stval = rd32(d + entry + 4);
        if (nameoff >= f->size - stroff) continue;
        maxlen = f->size - (stroff + nameoff);
        if (f->strsz && nameoff >= f->strsz) continue;
        if (!cstr_fits((const char *)d + stroff + nameoff, maxlen))
            continue;
        if (strcmp((const char *)d + stroff + nameoff, name) == 0) {
            *value = stval;
            return 0;
        }
    }
    return -1;
}

int oe_elf_walk_jump_slots(const struct oe_elf_file *f,
                           oe_elf_jump_slot_cb cb, void *ctx)
{
    uint32_t reloff, symoff, stroff, syment, i;
    uint32_t relent;

    if (!f || !cb || !f->have_dynamic || !f->jmprel || !f->jmprelsz)
        return -1;
    if (f->pltrel != 17 /* DT_REL */) return -1;
    if (vaddr_to_off(f, f->jmprel, &reloff) != 0 ||
        vaddr_to_off(f, f->symtab, &symoff) != 0 ||
        vaddr_to_off(f, f->strtab, &stroff) != 0)
        return -1;
    syment = f->syment >= 16 ? f->syment : 16;
    relent = f->relent >= 8 ? f->relent : 8;
    if (reloff > f->size || f->jmprelsz > f->size - reloff) return -1;

    for (i = 0; i + relent <= f->jmprelsz; i += relent) {
        const unsigned char *r = f->data + reloff + i;
        uint32_t r_offset = rd32(r);
        uint32_t r_info = rd32(r + 4);
        uint32_t rtype = r_info & 0xffu;
        uint32_t rsym = r_info >> 8;
        uint64_t sym_entry, name_addr;
        uint32_t nameoff;
        size_t maxlen;
        const char *name;

        if (rtype != R_ARM_JUMP_SLOT) continue;
        sym_entry = (uint64_t)symoff + (uint64_t)rsym * syment;
        if (sym_entry + 16 > f->size) continue;
        nameoff = rd32(f->data + sym_entry);
        if (f->strsz && nameoff >= f->strsz) continue;
        name_addr = (uint64_t)stroff + nameoff;
        if (name_addr >= f->size) continue;
        maxlen = f->size - (size_t)name_addr;
        if (!cstr_fits((const char *)f->data + name_addr, maxlen))
            continue;
        name = (const char *)f->data + name_addr;
        if (cb(ctx, r_offset, name) != 0) return 1;
    }
    return 0;
}
