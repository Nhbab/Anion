#ifndef EF_H
#define EF_H
/* EF+ef_ container format (as defined by program_port.ld / libaries_port.ld).
 * All header structures use 64-bit-wide fields ("Ef64_*") regardless of EF_CLASS. */
#include <stdint.h>

#define EF_MAGIC        "EF+ef_"
#define EF_MAGIC_LEN    6
#define EF_CLASS32      1
#define EF_CLASS64      2
#define EF_DATA_LE      1
#define EFT_EXEC        2          /* .ef  (ET_EXEC) */
#define EFT_LIB         3          /* .efl (ET_DYN)  */
#define EF_MACH_386     0x03
#define EF_MACH_X86_64  0x3E

#define EF_PT_LOAD      1
#define EF_PT_TLS       7

#define EF_SHT_STRTAB   3
#define EF_SHT_RELA     4
#define EF_SHT_REL      9
#define EF_SHT_DYNSYM   11

struct ef_ehdr {                    /* 64 bytes */
    uint8_t  ident[16];             /* "EF+ef_", class, data, version, osabi, abiversion, pad */
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
} __attribute__((packed));

struct ef_phdr {                    /* 56 bytes */
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
} __attribute__((packed));

struct ef_shdr {                    /* 64 bytes */
    uint32_t name, type;
    uint64_t flags, addr, offset, size;
    uint32_t link, info;
    uint64_t addralign, entsize;
} __attribute__((packed));

/* 32-bit-class dynamic tables, as produced by `ld -m elf_i386 -shared` */
struct ef_sym32 { uint32_t name, value, size; uint8_t info, other; uint16_t shndx; } __attribute__((packed));
struct ef_rel32 { uint32_t offset, info; } __attribute__((packed));

#define EF_ST_BIND(i)   ((i) >> 4)
#define EF_STB_WEAK     2
#define EF_SHN_UNDEF    0
#define EF_SHN_ABS      0xFFF1

#define EF_R_386_NONE      0
#define EF_R_386_32        1
#define EF_R_386_GLOB_DAT  6
#define EF_R_386_JMP_SLOT  7
#define EF_R_386_RELATIVE  8

#endif
