#include "ef.h"
#include "task.h"
#include "vfs.h"
#include "ef_parse.h"

static bool map_user_range(uint32_t pd_phys, uint32_t vstart, uint32_t vend, uint32_t flags) {
    uint32_t va = PAGE_DOWN(vstart);
    uint32_t end = PAGE_UP(vend);
    for (; va < end; va += PAGE_SIZE) {
        if (vmm_get_phys(pd_phys, va) != 0)
            continue;
        uint32_t pa = pmm_alloc_zero_frame();
        if (!pa) return false;
        if (!vmm_map_page(pd_phys, va, pa, flags)) {
            pmm_free_frame(pa);
            return false;
        }
    }
    return true;
}

static bool write_user_u32(uint32_t pd_phys, uint32_t va, uint32_t val) {
    return vmm_copy_to_user(pd_phys, va, &val, sizeof(val));
}

static bool read_user_u32(uint32_t pd_phys, uint32_t va, uint32_t *out) {
    uint32_t pa = vmm_get_phys(pd_phys, va);
    if (!pa || (va & 0xFFFu) > PAGE_SIZE - 4u)
        return false;
    *out = *(const uint32_t *)PHYS_TO_VIRT(pa);
    return true;
}

bool ef_validate(const uint8_t *buf, size_t size, uint16_t expected_type) {
    if (!buf || size < sizeof(Ef64_Ehdr))
        return false;
    const Ef64_Ehdr *eh = (const Ef64_Ehdr *)buf;
    if (eh->ef_ident[0] != EF_MAGIC_0 || eh->ef_ident[1] != EF_MAGIC_1 ||
        eh->ef_ident[2] != EF_MAGIC_2 || eh->ef_ident[3] != EF_MAGIC_3 ||
        eh->ef_ident[4] != EF_MAGIC_4 || eh->ef_ident[5] != EF_MAGIC_5)
        return false;
    if (eh->ef_ident[6] != EF_CLASS_32 || eh->ef_ident[7] != EF_DATA_LSB)
        return false;
    if (expected_type != 0 && eh->ef_type != expected_type)
        return false;
    if (eh->ef_type != EF_ET_EXEC && eh->ef_type != EF_ET_DYN)
        return false;
    if (eh->ef_machine != EF_EM_386)
        return false;
    if (eh->ef_phentsize < sizeof(Ef64_Phdr) || eh->ef_phoff > size)
        return false;
    if ((uint64_t)eh->ef_phnum * eh->ef_phentsize > size - eh->ef_phoff)
        return false;
    return true;
}

bool ef_load_executable(const uint8_t *buf, size_t size, uint32_t pd_phys, ef_exec_info_t *out) {
    if (!ef_validate(buf, size, EF_ET_EXEC) || !out)
        return false;

    const Ef64_Ehdr *eh = (const Ef64_Ehdr *)buf;
    k_memset(out, 0, sizeof(*out));
    out->entry = (uint32_t)eh->ef_entry;
    out->max_vaddr = USER_SPACE_START;

    bool loaded_any = false;
    for (uint16_t i = 0; i < eh->ef_phnum; i++) {
        const Ef64_Phdr *ph = (const Ef64_Phdr *)(buf + eh->ef_phoff + (size_t)i * eh->ef_phentsize);
        if (ph->p_type == EF_PT_LOAD) {
            if (ph->p_memsz == 0) continue;
            if (ph->p_vaddr < USER_SPACE_START || ph->p_vaddr + ph->p_memsz >= USER_LIB_BASE)
                return false;
            if (ph->p_filesz > ph->p_memsz || ph->p_offset + ph->p_filesz > size)
                return false;

            uint32_t vstart = (uint32_t)ph->p_vaddr;
            uint32_t vend   = vstart + (uint32_t)ph->p_memsz;
            if (!map_user_range(pd_phys, vstart, vend, PTE_PRESENT | PTE_WRITE | PTE_USER))
                return false;

            if (!vmm_zero_user(pd_phys, vstart, (size_t)ph->p_memsz))
                return false;
            if (ph->p_filesz > 0 &&
                !vmm_copy_to_user(pd_phys, vstart, buf + ph->p_offset, (size_t)ph->p_filesz))
                return false;

            if (vend > out->max_vaddr)
                out->max_vaddr = vend;
            loaded_any = true;
        } else if (ph->p_type == EF_PT_TLS && ph->p_memsz > 0) {
            if (ph->p_filesz > ph->p_memsz || ph->p_offset + ph->p_filesz > size)
                return false;
            /* Place initial thread TLS block at 0x0FE00000 (user-accessible). */
            uint32_t tls_va = 0x0FE00000u;
            uint32_t tls_sz = (uint32_t)ph->p_memsz;
            if (!map_user_range(pd_phys, tls_va, tls_va + tls_sz + 16u, PTE_PRESENT | PTE_WRITE | PTE_USER))
                return false;
            vmm_zero_user(pd_phys, tls_va, tls_sz + 16u);
            if (ph->p_filesz > 0)
                vmm_copy_to_user(pd_phys, tls_va, buf + ph->p_offset, (size_t)ph->p_filesz);
            out->tls_base = tls_va;
            out->tls_size = tls_sz;
        }
    }

    return loaded_any;
}

static const Ef64_Shdr *get_shdrs(const uint8_t *buf, size_t size, uint16_t *out_count) {
    const Ef64_Ehdr *eh = (const Ef64_Ehdr *)buf;
    if (eh->ef_shoff == 0 || eh->ef_shentsize < sizeof(Ef64_Shdr) || eh->ef_shoff >= size) {
        *out_count = 0;
        return NULL;
    }
    uint32_t max_possible = (uint32_t)((size - (size_t)eh->ef_shoff) / eh->ef_shentsize);
    uint16_t count = eh->ef_shnum;
    if (count > max_possible) count = (uint16_t)max_possible;
    *out_count = count;
    return (const Ef64_Shdr *)(buf + eh->ef_shoff);
}

static const char *get_shstr(const uint8_t *buf, size_t size, const Ef64_Shdr *shdrs,
                             uint16_t shnum, uint32_t name_off, uint16_t shstrndx) {
    if (shstrndx >= shnum) return NULL;
    const Ef64_Shdr *st = &shdrs[shstrndx];
    if (st->sh_offset + st->sh_size > size || name_off >= st->sh_size)
        return NULL;
    return (const char *)(buf + st->sh_offset + name_off);
}

static uint32_t resolve_external_sym(task_t *task, int skip_handle, const char *name) {
    if (!name || !*name) return 0;
    for (int i = 0; i < MAX_LIBS; i++) {
        if (i == skip_handle || !task->libs[i].used) continue;
        uint32_t addr = ef_lookup_symbol(task, i + 1, name);
        if (addr != 0) return addr;
    }
    return 0;
}

int ef_load_library(task_t *task, const char *path) {
    if (!task || !path) return -1;

    vfs_node_t *node = vfs_resolve(task->cwd, path);
    if (!node && path[0] != '/') {
        char alt[VFS_PATH_MAX];
        k_strcpy(alt, "/lib/");
        k_strncpy(alt + 5, path, VFS_PATH_MAX - 6u);
        node = vfs_resolve(vfs_root(), alt);
    }
    if (!node || node->type != VFS_FILE || node->size == 0)
        return -1;

    char canon_path[VFS_PATH_MAX];
    vfs_get_path(node, canon_path, sizeof(canon_path));

    /* Return existing handle if already loaded in this process */
    for (int i = 0; i < MAX_LIBS; i++) {
        if (task->libs[i].used && k_strcmp(task->libs[i].path, canon_path) == 0) {
            task->libs[i].refcount++;
            return i + 1;
        }
    }

    int slot = -1;
    for (int i = 0; i < MAX_LIBS; i++) {
        if (!task->libs[i].used) { slot = i; break; }
    }
    if (slot < 0) return -1;

    const uint8_t *buf = node->data;
    size_t size = node->size;
    if (!ef_validate(buf, size, EF_ET_DYN))
        return -1;

    const Ef64_Ehdr *eh = (const Ef64_Ehdr *)buf;

    /* Compute virtual span of PT_LOAD segments */
    uint32_t max_end = 0;
    for (uint16_t i = 0; i < eh->ef_phnum; i++) {
        const Ef64_Phdr *ph = (const Ef64_Phdr *)(buf + eh->ef_phoff + (size_t)i * eh->ef_phentsize);
        if (ph->p_type == EF_PT_LOAD && ph->p_memsz > 0) {
            if (ph->p_filesz > ph->p_memsz || ph->p_offset + ph->p_filesz > size)
                return -1;
            uint32_t seg_end = (uint32_t)(ph->p_vaddr + ph->p_memsz);
            if (seg_end > max_end) max_end = seg_end;
        }
    }
    if (max_end == 0) return -1;

    if (task->next_lib_va < USER_LIB_BASE) task->next_lib_va = USER_LIB_BASE;
    uint32_t lib_base = PAGE_UP(task->next_lib_va);
    if (lib_base < USER_LIB_BASE || lib_base + max_end >= USER_HEAP_BASE)
        return -1;

    /* Map and load segments */
    for (uint16_t i = 0; i < eh->ef_phnum; i++) {
        const Ef64_Phdr *ph = (const Ef64_Phdr *)(buf + eh->ef_phoff + (size_t)i * eh->ef_phentsize);
        if (ph->p_type != EF_PT_LOAD || ph->p_memsz == 0) continue;

        uint32_t vstart = lib_base + (uint32_t)ph->p_vaddr;
        uint32_t vend   = vstart + (uint32_t)ph->p_memsz;
        if (!map_user_range(task->pd_phys, vstart, vend, PTE_PRESENT | PTE_WRITE | PTE_USER))
            return -1;
        vmm_zero_user(task->pd_phys, vstart, (size_t)ph->p_memsz);
        if (ph->p_filesz > 0)
            vmm_copy_to_user(task->pd_phys, vstart, buf + ph->p_offset, (size_t)ph->p_filesz);
    }

    /* Parse section headers for *.dynsym_, *.dynstr_, *.rela.dyn_ */
    uint16_t shnum = 0;
    const Ef64_Shdr *shdrs = get_shdrs(buf, size, &shnum);
    const Ef64_Shdr *dynsym_sh = NULL;
    const Ef64_Shdr *dynstr_sh = NULL;
    const Ef64_Shdr *rel_sh    = NULL;

    for (uint16_t i = 0; i < shnum; i++) {
        const char *sname = get_shstr(buf, size, shdrs, shnum, shdrs[i].sh_name, eh->ef_shstrndx);
        if (shdrs[i].sh_type == EF_SHT_DYNSYM || (sname && k_strcmp(sname, "*.dynsym_") == 0))
            dynsym_sh = &shdrs[i];
        else if (sname && k_strcmp(sname, "*.dynstr_") == 0)
            dynstr_sh = &shdrs[i];
        else if (shdrs[i].sh_type == EF_SHT_RELA || shdrs[i].sh_type == EF_SHT_REL ||
                 (sname && k_strcmp(sname, "*.rela.dyn_") == 0))
            rel_sh = &shdrs[i];
    }

    if (!dynstr_sh && dynsym_sh && dynsym_sh->sh_link < shnum)
        dynstr_sh = &shdrs[dynsym_sh->sh_link];

    ef_lib_t *lib = &task->libs[slot];
    k_memset(lib, 0, sizeof(*lib));

    if (dynsym_sh && dynsym_sh->sh_size > 0 && dynsym_sh->sh_offset + dynsym_sh->sh_size <= size) {
        lib->dynsym_size = (uint32_t)dynsym_sh->sh_size;
        lib->dynsym = (uint8_t *)kmalloc(lib->dynsym_size);
        if (!lib->dynsym) return -1;
        k_memcpy(lib->dynsym, buf + dynsym_sh->sh_offset, lib->dynsym_size);
    }
    if (dynstr_sh && dynstr_sh->sh_size > 0 && dynstr_sh->sh_offset + dynstr_sh->sh_size <= size) {
        lib->dynstr_size = (uint32_t)dynstr_sh->sh_size;
        lib->dynstr = (char *)kmalloc(lib->dynstr_size);
        if (!lib->dynstr) {
            kfree(lib->dynsym);
            return -1;
        }
        k_memcpy(lib->dynstr, buf + dynstr_sh->sh_offset, lib->dynstr_size);
    }

    /* Apply 32-bit dynamic relocations */
    if (rel_sh && rel_sh->sh_size > 0 && rel_sh->sh_offset + rel_sh->sh_size <= size) {
        bool is_rela = (rel_sh->sh_type == EF_SHT_RELA && rel_sh->sh_entsize == sizeof(Elf32_Rela));
        size_t esz = is_rela ? sizeof(Elf32_Rela) : sizeof(Elf32_Rel);
        size_t count = (size_t)rel_sh->sh_size / esz;
        const uint8_t *rp = buf + rel_sh->sh_offset;
        size_t nsyms = lib->dynsym_size / sizeof(Elf32_Sym);
        const Elf32_Sym *syms = (const Elf32_Sym *)lib->dynsym;

        for (size_t i = 0; i < count; i++) {
            uint32_t r_off, r_info;
            int32_t  r_add = 0;
            if (is_rela) {
                const Elf32_Rela *ra = (const Elf32_Rela *)(rp + i * esz);
                r_off = ra->r_offset; r_info = ra->r_info; r_add = ra->r_addend;
            } else {
                const Elf32_Rel *rl = (const Elf32_Rel *)(rp + i * esz);
                r_off = rl->r_offset; r_info = rl->r_info;
            }

            uint32_t target_va = lib_base + r_off;
            uint32_t sym_idx   = ELF32_R_SYM(r_info);
            uint8_t  rtype     = ELF32_R_TYPE(r_info);

            uint32_t sym_val = 0;
            if (sym_idx < nsyms && syms) {
                const Elf32_Sym *s = &syms[sym_idx];
                if (s->st_shndx != 0) {
                    sym_val = (s->st_shndx == 0xFFF1u) ? s->st_value : (lib_base + s->st_value);
                } else if (lib->dynstr && s->st_name < lib->dynstr_size) {
                    sym_val = resolve_external_sym(task, slot, lib->dynstr + s->st_name);
                }
            }

            uint32_t cur = 0;
            if (!read_user_u32(task->pd_phys, target_va, &cur))
                continue;

            if (rtype == R_386_RELATIVE) {
                write_user_u32(task->pd_phys, target_va, is_rela ? (lib_base + (uint32_t)r_add) : (cur + lib_base));
            } else if (rtype == R_386_GLOB_DAT || rtype == R_386_JMP_SLOT) {
                write_user_u32(task->pd_phys, target_va, sym_val);
            } else if (rtype == R_386_32) {
                write_user_u32(task->pd_phys, target_va, sym_val + (is_rela ? (uint32_t)r_add : cur));
            } else if (rtype == R_386_PC32) {
                write_user_u32(task->pd_phys, target_va, sym_val + (is_rela ? (uint32_t)r_add : cur) - target_va);
            }
        }
    }

    lib->used       = true;
    lib->refcount   = 1;
    lib->base_vaddr = lib_base;
    lib->mem_size   = PAGE_UP(max_end);
    k_strcpy(lib->path, canon_path);
    task->next_lib_va = PAGE_UP(lib_base + max_end);

    return slot + 1;
}

uint32_t ef_lookup_symbol(task_t *task, int handle, const char *name) {
    if (!task || !name || !*name || handle < 1 || handle > MAX_LIBS)
        return 0;
    ef_lib_t *lib = &task->libs[handle - 1];
    if (!lib->used || !lib->dynsym || !lib->dynstr)
        return 0;

    size_t count = lib->dynsym_size / sizeof(Elf32_Sym);
    const Elf32_Sym *syms = (const Elf32_Sym *)lib->dynsym;

    for (size_t i = 0; i < count; i++) {
        if (syms[i].st_shndx == 0 || syms[i].st_shndx == 0xFFF1u)
            continue;
        if (syms[i].st_name >= lib->dynstr_size)
            continue;
        const char *sname = lib->dynstr + syms[i].st_name;
        if (k_strcmp(sname, name) == 0)
            return lib->base_vaddr + syms[i].st_value;
    }
    return 0;
}

int ef_unload_library(task_t *task, int handle) {
    if (!task || handle < 1 || handle > MAX_LIBS)
        return -1;
    ef_lib_t *lib = &task->libs[handle - 1];
    if (!lib->used)
        return -1;
    lib->refcount--;
    if (lib->refcount > 0)
        return 0;

    for (uint32_t va = lib->base_vaddr; va < lib->base_vaddr + lib->mem_size; va += PAGE_SIZE)
        vmm_unmap_page(task->pd_phys, va, true);

    if (lib->dynsym) kfree(lib->dynsym);
    if (lib->dynstr) kfree(lib->dynstr);
    k_memset(lib, 0, sizeof(*lib));
    return 0;
}

void ef_inspect(const uint8_t *buf, size_t size) {
    if (!ef_validate(buf, size, 0)) {
        kprintf("Not a valid 32-bit EF+ef_ (.ef/.efl) binary\n");
        return;
    }
    const Ef64_Ehdr *eh = (const Ef64_Ehdr *)buf;
    kprintf("Format      : EF+ef_ (%s)\n",
            eh->ef_type == EF_ET_EXEC ? ".ef Executable (ET_EXEC)" : ".efl Shared Library (ET_DYN)");
    kprintf("Machine     : 0x%02x (EM_386)  Class: %u-bit  Entry: 0x%08x\n",
            eh->ef_machine, eh->ef_ident[6] == 1 ? 32 : 64, (uint32_t)eh->ef_entry);
    kprintf("Headers     : %u Phdr @ 0x%x, %u Shdr @ 0x%x\n",
            eh->ef_phnum, (uint32_t)eh->ef_phoff, eh->ef_shnum, (uint32_t)eh->ef_shoff);

    for (uint16_t i = 0; i < eh->ef_phnum; i++) {
        const Ef64_Phdr *ph = (const Ef64_Phdr *)(buf + eh->ef_phoff + (size_t)i * eh->ef_phentsize);
        kprintf("  Phdr[%u] type=%s vaddr=0x%08x filesz=0x%x memsz=0x%x\n",
                i, ph->p_type == EF_PT_LOAD ? "PT_LOAD" : (ph->p_type == EF_PT_TLS ? "PT_TLS" : "OTHER"),
                (uint32_t)ph->p_vaddr, (uint32_t)ph->p_filesz, (uint32_t)ph->p_memsz);
    }

    uint16_t shnum = 0;
    const Ef64_Shdr *shdrs = get_shdrs(buf, size, &shnum);
    const Ef64_Shdr *dynsym_sh = NULL;
    const Ef64_Shdr *dynstr_sh = NULL;
    for (uint16_t i = 0; i < shnum; i++) {
        const char *sname = get_shstr(buf, size, shdrs, shnum, shdrs[i].sh_name, eh->ef_shstrndx);
        kprintf("  Shdr[%u] %-13s type=%u addr=0x%08x off=0x%x sz=0x%x\n",
                i, sname ? sname : "(none)", shdrs[i].sh_type,
                (uint32_t)shdrs[i].sh_addr, (uint32_t)shdrs[i].sh_offset, (uint32_t)shdrs[i].sh_size);
        if (shdrs[i].sh_type == EF_SHT_DYNSYM || (sname && k_strcmp(sname, "*.dynsym_") == 0))
            dynsym_sh = &shdrs[i];
        if (sname && k_strcmp(sname, "*.dynstr_") == 0)
            dynstr_sh = &shdrs[i];
    }

    if (dynsym_sh && dynstr_sh &&
        dynsym_sh->sh_offset + dynsym_sh->sh_size <= size &&
        dynstr_sh->sh_offset + dynstr_sh->sh_size <= size) {
        const Elf32_Sym *syms = (const Elf32_Sym *)(buf + dynsym_sh->sh_offset);
        size_t count = (size_t)dynsym_sh->sh_size / sizeof(Elf32_Sym);
        const char *strs = (const char *)(buf + dynstr_sh->sh_offset);
        size_t str_sz = (size_t)dynstr_sh->sh_size;
        kprintf("  Exported .efl symbols:\n");
        for (size_t i = 0; i < count; i++) {
            uint8_t type = syms[i].st_info & 0x0Fu;
            if (syms[i].st_shndx == 0 || syms[i].st_shndx == 0xFFF1u) continue;
            if (type != 1 && type != 2) continue; /* STT_OBJECT=1, STT_FUNC=2 */
            if (syms[i].st_name >= str_sz) continue;
            kprintf("    0x%08x %-4s %s\n", syms[i].st_value,
                    type == 2 ? "FUNC" : "OBJ", strs + syms[i].st_name);
        }
    }
}

/* ---- Standard static ELF32 (i386 ET_EXEC) executables ---- */
static bool elf32_load_executable(const uint8_t *buf, size_t size, uint32_t pd_phys, ef_exec_info_t *out) {
    ef_plan_t plan;
    if (!out || ef_parse(buf, size, &plan) != 0)
        return false;

    k_memset(out, 0, sizeof(*out));
    out->entry      = plan.entry;
    out->max_vaddr  = USER_SPACE_START;
    out->phdr_vaddr = plan.phdr_vaddr;
    out->phentsize  = plan.phentsize;
    out->phnum      = plan.phnum;
    out->is_elf32   = true;

    for (unsigned i = 0; i < plan.load_count; i++) {
        const ef_seg_t *seg = &plan.loads[i];
        if (seg->vaddr < USER_SPACE_START || (uint64_t)seg->vaddr + seg->memsz >= USER_LIB_BASE)
            return false;
        uint32_t vend = seg->vaddr + seg->memsz;
        if (!map_user_range(pd_phys, seg->vaddr, vend, PTE_PRESENT | PTE_WRITE | PTE_USER))
            return false;
        if (!vmm_zero_user(pd_phys, seg->vaddr, (size_t)seg->memsz))
            return false;
        if (seg->filesz > 0 &&
            !vmm_copy_to_user(pd_phys, seg->vaddr, buf + seg->offset, (size_t)seg->filesz))
            return false;
        if (vend > out->max_vaddr)
            out->max_vaddr = vend;
    }

    if (plan.has_tls) {
        uint32_t tls_va = 0x0FE00000u;
        uint32_t tls_sz = plan.tls.memsz;
        if (!map_user_range(pd_phys, tls_va, tls_va + tls_sz + 16u, PTE_PRESENT | PTE_WRITE | PTE_USER))
            return false;
        vmm_zero_user(pd_phys, tls_va, tls_sz + 16u);
        if (plan.tls.filesz > 0)
            vmm_copy_to_user(pd_phys, tls_va, buf + plan.tls.offset, (size_t)plan.tls.filesz);
        out->tls_base = tls_va;
        out->tls_size = tls_sz;
    }
    return true;
}

bool exec_load_any(const uint8_t *buf, size_t size, uint32_t pd_phys, ef_exec_info_t *out) {
    if (ef_is_exec(buf, size))
        return elf32_load_executable(buf, size, pd_phys, out);
    return ef_load_executable(buf, size, pd_phys, out);
}

bool exec_validate_any(const uint8_t *buf, size_t size) {
    return ef_is_exec(buf, size) || ef_validate(buf, size, EF_ET_EXEC);
}
