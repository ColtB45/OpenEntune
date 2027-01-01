/* acua_gotfix: repair a dlopen()ed QNX ELF library's PLT at runtime.
 *
 * libacua.so has no section headers.  When it is dlopen()ed the QNX 6.5
 * loader leaves every R_ARM_JUMP_SLOT entry pointing at the resolver
 * trampoline.  We parse the ELF dynamic tables from the library file,
 * determine its load bias from exported symbols (no fixed file offsets),
 * resolve every JUMP_SLOT symbol through dlsym(), and write the real address
 * into the GOT slot.  This works for any libacua build without a generated
 * per-firmware relocation table.
 */
#ifndef ACUA_GOTFIX_H
#define ACUA_GOTFIX_H

#ifdef __cplusplus
extern "C" {
#endif

/* handle: result of dlopen(path).  base_out: computed ELF load bias (may be
 * NULL).  Returns number of patched slots (>=0) or -1 on failure. */
int acua_gotfix_open(void *handle, const char *path, unsigned *base_out);

#ifdef __cplusplus
}
#endif

#endif /* ACUA_GOTFIX_H */
