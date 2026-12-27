#ifndef ANION_EF_PARSE_H
#define ANION_EF_PARSE_H

#include "ef.h"

#define EF_MAX_LOADS 8u

typedef struct {
    uint32_t offset;
    uint32_t vaddr;
    uint32_t filesz;
    uint32_t memsz;
    uint32_t flags;
} ef_seg_t;

typedef struct {
    uint32_t    entry;
    uint32_t    phdr_vaddr;
    uint16_t    phentsize;
    uint16_t    phnum;
    unsigned    load_count;
    ef_seg_t    loads[EF_MAX_LOADS];
    bool        has_tls;
    ef_seg_t    tls;
} ef_plan_t;

static inline bool ef_is_exec(const uint8_t *buf, size_t size) {
    if (!buf || size < sizeof(Ef64_Ehdr))
        return false;
    const Ef64_Ehdr *eh = (const Ef64_Ehdr *)buf;
    if (eh->ef_ident[0] != EF_MAGIC_0 ||
        eh->ef_ident[1] != EF_MAGIC_1 ||
        eh->ef_ident[2] != EF_MAGIC_2 ||
        eh->ef_ident[3] != EF_MAGIC_3)
        return false;
    if (eh->ef_phentsize < sizeof(Ef64_Phdr) || eh->ef_phoff > size)
        return false;
    if ((uint64_t)eh->ef_phnum * eh->ef_phentsize > size - eh->ef_phoff)
        return false;
    return true;
}

static inline int ef_parse(const uint8_t *buf, size_t size, ef_plan_t *out) {
    if (!ef_is_exec(buf, size) || !out)
        return -1;
    const Ef64_Ehdr *eh = (const Ef64_Ehdr *)buf;
    k_memset(out, 0, sizeof(*out));
    out->entry     = (uint32_t)eh->ef_entry;
    out->phentsize = eh->ef_phentsize;
    out->phnum     = eh->ef_phnum;

    for (uint16_t i = 0; i < eh->ef_phnum; i++) {
        const Ef64_Phdr *ph = (const Ef64_Phdr *)(buf + eh->ef_phoff + (size_t)i * eh->ef_phentsize);
        if (ph->p_type == EF_PT_LOAD) {
            if (ph->p_memsz == 0) continue;
            if (ph->p_filesz > ph->p_memsz || ph->p_offset > size || ph->p_filesz > size - ph->p_offset)
                return -1;
            if (out->load_count >= EF_MAX_LOADS)
                return -1;
            ef_seg_t *seg = &out->loads[out->load_count++];
            seg->offset = (uint32_t)ph->p_offset;
            seg->vaddr  = (uint32_t)ph->p_vaddr;
            seg->filesz = (uint32_t)ph->p_filesz;
            seg->memsz  = (uint32_t)ph->p_memsz;
            seg->flags  = ph->p_flags;
            if (out->phdr_vaddr == 0 && ph->p_offset <= eh->ef_phoff &&
                eh->ef_phoff < ph->p_offset + ph->p_filesz) {
                out->phdr_vaddr = (uint32_t)(ph->p_vaddr + (eh->ef_phoff - ph->p_offset));
            }
        } else if (ph->p_type == EF_PT_TLS && ph->p_memsz > 0) {
            if (ph->p_filesz > ph->p_memsz || ph->p_offset > size || ph->p_filesz > size - ph->p_offset)
                return -1;
            out->has_tls    = true;
            out->tls.offset = (uint32_t)ph->p_offset;
            out->tls.vaddr  = (uint32_t)ph->p_vaddr;
            out->tls.filesz = (uint32_t)ph->p_filesz;
            out->tls.memsz  = (uint32_t)ph->p_memsz;
            out->tls.flags  = ph->p_flags;
        }
    }
    return out->load_count > 0 ? 0 : -1;
}

#endif /* ANION_EF_PARSE_H */


