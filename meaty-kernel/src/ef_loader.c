#include "kernel.h"
#include "ef.h"

#define USER_MIN  ((uint64_t)USER_BASE)
#define USER_MAX  ((uint64_t)USER_LIMIT)

/* Returns 0 on success, negative on a malformed image. */
int ef_load(const uint8_t *img, uint32_t size, uint32_t load_phys, uint32_t *entry_out) {
    if (size < sizeof(struct ef_ehdr))
        return -1;

    const struct ef_ehdr *eh = (const struct ef_ehdr *)img;

    if (memcmp(eh->ident, EF_MAGIC, EF_MAGIC_LEN) != 0) return -2;
    if (eh->ident[6] != EF_CLASS32 || eh->ident[7] != EF_DATA_LE) return -3;
    if (eh->type != EFT_EXEC)            return -4;      /* .ef only; .efl is step 2 */
    if (eh->machine != EF_MACH_386)      return -5;
    if (eh->ehsize != sizeof(struct ef_ehdr) || eh->phentsize != sizeof(struct ef_phdr))
        return -6;
    if (eh->entry >> 32 || eh->phoff >> 32)
        return -7;

    uint64_t ph_end = eh->phoff + (uint64_t)eh->phnum * sizeof(struct ef_phdr);
    if (ph_end > size)
        return -8;

    uint32_t loaded = 0;
    for (uint32_t i = 0; i < eh->phnum; i++) {
        const struct ef_phdr *ph =
            (const struct ef_phdr *)(img + eh->phoff + i * sizeof(struct ef_phdr));

        if (ph->type != EF_PT_LOAD)
            continue;

        if (ph->filesz > ph->memsz)                          return -9;
        if (ph->offset > size || ph->filesz > size - ph->offset) return -10;
        if (ph->vaddr < USER_MIN || ph->vaddr > USER_MAX)    return -11;
        if (ph->memsz > USER_MAX - ph->vaddr)                return -12;

        uint32_t va  = (uint32_t)ph->vaddr;
        uint32_t fsz = (uint32_t)ph->filesz;
        uint32_t msz = (uint32_t)ph->memsz;

        /* Write straight into this process's physical slot: vaddr USER_BASE is at load_phys. */
        uint32_t dst = load_phys + (va - USER_BASE);
        memcpy((void *)(uintptr_t)dst, img + (uint32_t)ph->offset, fsz);
        memset((void *)(uintptr_t)(dst + fsz), 0, msz - fsz);   /* .bss */
        loaded++;
    }

    if (loaded == 0)
        return -13;
    if (eh->entry < USER_MIN || eh->entry >= USER_MAX)
        return -14;

    *entry_out = (uint32_t)eh->entry;
    return 0;
}
