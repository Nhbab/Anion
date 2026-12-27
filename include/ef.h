#ifndef ANION_EF_H
#define ANION_EF_H

#include "kernel.h"

#define EF_MAGIC_0 0x45 /* 'E' */
#define EF_MAGIC_1 0x46 /* 'F' */
#define EF_MAGIC_2 0x2B /* '+' */
#define EF_MAGIC_3 0x65 /* 'e' */
#define EF_MAGIC_4 0x66 /* 'f' */
#define EF_MAGIC_5 0x5F /* '_' */

#define EF_CLASS_32 1
#define EF_CLASS_64 2
#define EF_DATA_LSB 1
#define EF_VER_CUR  1

#define EF_ET_EXEC  2   /* .ef  Executable */
#define EF_ET_DYN   3   /* .efl Shared Library */
#define EF_EM_386   0x03

#define EF_PT_LOAD  1
#define EF_PT_TLS   7

#define EF_SHT_NULL     0
#define EF_SHT_PROGBITS 1
#define EF_SHT_STRTAB   3
#define EF_SHT_RELA     4
#define EF_SHT_NOBITS   8
#define EF_SHT_REL      9
#define EF_SHT_DYNSYM   11

#define R_386_NONE      0
#define R_386_32        1
#define R_386_PC32      2
#define R_386_GLOB_DAT  6
#define R_386_JMP_SLOT  7
#define R_386_RELATIVE  8

typedef struct {
    uint8_t  ef_ident[16];
    uint16_t ef_type;
    uint16_t ef_machine;
    uint32_t ef_version;
    uint64_t ef_entry;
    uint64_t ef_phoff;
    uint64_t ef_shoff;
    uint32_t ef_flags;
    uint16_t ef_ehsize;
    uint16_t ef_phentsize;
    uint16_t ef_phnum;
    uint16_t ef_shentsize;
    uint16_t ef_shnum;
    uint16_t ef_shstrndx;
} __attribute__((packed)) Ef64_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} __attribute__((packed)) Ef64_Phdr;

typedef struct {
    uint32_t sh_name;
    uint32_t sh_type;
    uint64_t sh_flags;
    uint64_t sh_addr;
    uint64_t sh_offset;
    uint64_t sh_size;
    uint32_t sh_link;
    uint32_t sh_info;
    uint64_t sh_addralign;
    uint64_t sh_entsize;
} __attribute__((packed)) Ef64_Shdr;

typedef struct {
    uint32_t st_name;
    uint32_t st_value;
    uint32_t st_size;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
} __attribute__((packed)) Elf32_Sym;

typedef struct {
    uint32_t r_offset;
    uint32_t r_info;
} __attribute__((packed)) Elf32_Rel;

typedef struct {
    uint32_t r_offset;
    uint32_t r_info;
    int32_t  r_addend;
} __attribute__((packed)) Elf32_Rela;

#define ELF32_R_SYM(i)  ((i) >> 8)
#define ELF32_R_TYPE(i) ((uint8_t)(i))

typedef struct {
    uint32_t entry;
    uint32_t max_vaddr;
    uint32_t tls_base;
    uint32_t tls_size;
    uint32_t phdr_vaddr;
    uint16_t phentsize;
    uint16_t phnum;
    bool     is_elf32;
} ef_exec_info_t;

struct task;

bool ef_validate(const uint8_t *buf, size_t size, uint16_t expected_type);
bool ef_load_executable(const uint8_t *buf, size_t size, uint32_t pd_phys, ef_exec_info_t *out);
int  ef_load_library(struct task *task, const char *path);
uint32_t ef_lookup_symbol(struct task *task, int handle, const char *name);
int  ef_unload_library(struct task *task, int handle);
void ef_inspect(const uint8_t *buf, size_t size);

#endif
