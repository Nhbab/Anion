/* lib.ld - EF+ef_ Shared Library (.efl) Linker Script
 * BUILD COPY of libaries_port.ld with two marked PATCH edits (see README). */

EF_CLASS      = 1;        /* 1 = 32-bit, 2 = 64-bit */
EF_DATA       = 1;        /* 1 = Little-Endian */
EF_OSABI      = 0;
EF_ABIVERSION = 0;

EF_TYPE       = 3;        /* 3 = ET_DYN (.efl Shared Library) */
EF_MACHINE    = 0x03;     /* 0x03 = EM_386, 0x3E = EM_X86_64 */
EF_VERSION    = 1;
EF_FLAGS      = 0;
EF_EHSIZE     = 64;
EF_PHENTSIZE  = 56;
EF_PHNUM      = 1;        /* Single PT_LOAD segment for PIC library */
EF_SHENTSIZE  = 64;
EF_SHNUM      = 9;        /* Shdr[0..8] */
EF_SHSTRNDX   = 8;        /* Shdr[8] = "*.shstrtab_" */

SECTIONS
{
    /* Base address 0x0 so the OS loader can map the .efl at any virtual address */
    . = 0x0;
    PROVIDE_HIDDEN(__ehdr_start = .);

    /* 1. Ef64_Ehdr (64-Byte Header) */
    .ef_header : {
        BYTE(0x45) BYTE(0x46) BYTE(0x2B) BYTE(0x65) BYTE(0x66) BYTE(0x5F) /* "EF+ef_" */
        BYTE(EF_CLASS) BYTE(EF_DATA) BYTE(EF_VERSION) BYTE(EF_OSABI)
        BYTE(EF_ABIVERSION) BYTE(0) BYTE(0) BYTE(0) BYTE(0) BYTE(0)

        SHORT(EF_TYPE)          /* ef_type = 3 (.efl) */
        SHORT(EF_MACHINE)
        LONG(EF_VERSION)
        QUAD(0)                 /* ef_entry = 0 (library has no main entry) */
        QUAD(__phdr_start - __ehdr_start)
        QUAD(__shdr_start - __ehdr_start)
        LONG(EF_FLAGS)
        SHORT(EF_EHSIZE)
        SHORT(EF_PHENTSIZE)
        SHORT(EF_PHNUM)
        SHORT(EF_SHENTSIZE)
        SHORT(EF_SHNUM)
        SHORT(EF_SHSTRNDX)
    }

    /* 2. Program Header (Ef64_Phdr) */
    __phdr_start = .;
    .ef_phdr : {
        /* Phdr[0]: PT_LOAD (p_type=1, p_flags=7 RWX) */
        LONG(1) LONG(7)
        QUAD(0)
        QUAD(0)
        QUAD(0)
        QUAD(__bss_start - __ehdr_start)
        QUAD(__bss_end - __ehdr_start)
        QUAD(0x1000)
    }

    /* 3. Dynamic Symbol & Relocation Tables (*.dynsym_, *.dynstr_, *.rela.dyn_) */
    . = ALIGN(16);
    __dynsym_start = .;
    "*.dynsym_"   : { *(.dynsym) }
    __dynsym_end = .;

    __dynstr_start = .;
    "*.dynstr_"   : { *(.dynstr) }
    __dynstr_end = .;

    . = ALIGN(16);
    __reladyn_start = .;
    "*.rela.dyn_" : { *(.rela.dyn) *(.rel.dyn) *(.rela.plt) *(.rel.plt) *(.rela.*) *(.rel.*) }  /* PATCH 1: also catch ld's .rel.got/.rel.data.rel/... inputs */
    __reladyn_end = .;

    /* 4. Code & Read-Only Data */
    . = ALIGN(16);
    __text_start = .;
    "*.text_"     : { *(.text .text.*) }
    __text_end = .;

    . = ALIGN(16);
    __rodata_start = .;
    "*.rodata_"   : { *(.rodata .rodata.*) }
    __rodata_end = .;

    /* 5. GOT, Writable Data & BSS */
    . = ALIGN(16);
    __data_start = .;
    "*.got_"      : { *(.got) *(.got.plt) }
    "*.data_"     : { *(.data .data.*) }
    __data_end = .;

    . = ALIGN(16);
    __bss_start = .;
    "*.bss_"      : { *(.bss .bss.*) *(COMMON) }
    __bss_end = .;

    /* 6. Section Header String Table (*.shstrtab_) */
    __shstrtab_start = .;
    "*.shstrtab_" : {
        BYTE(0)
        /* 1: "*.text_" */
        BYTE(0x2A) BYTE(0x2E) BYTE(0x74) BYTE(0x65) BYTE(0x78) BYTE(0x74) BYTE(0x5F) BYTE(0)
        /* 9: "*.rodata_" */
        BYTE(0x2A) BYTE(0x2E) BYTE(0x72) BYTE(0x6F) BYTE(0x64) BYTE(0x61) BYTE(0x74) BYTE(0x61) BYTE(0x5F) BYTE(0)
        /* 19: "*.data_" */
        BYTE(0x2A) BYTE(0x2E) BYTE(0x64) BYTE(0x61) BYTE(0x74) BYTE(0x61) BYTE(0x5F) BYTE(0)
        /* 27: "*.bss_" */
        BYTE(0x2A) BYTE(0x2E) BYTE(0x62) BYTE(0x73) BYTE(0x73) BYTE(0x5F) BYTE(0)
        /* 34: "*.dynsym_" */
        BYTE(0x2A) BYTE(0x2E) BYTE(0x64) BYTE(0x79) BYTE(0x6E) BYTE(0x73) BYTE(0x79) BYTE(0x6D) BYTE(0x5F) BYTE(0)
        /* 44: "*.dynstr_" */
        BYTE(0x2A) BYTE(0x2E) BYTE(0x64) BYTE(0x79) BYTE(0x6E) BYTE(0x73) BYTE(0x74) BYTE(0x72) BYTE(0x5F) BYTE(0)
        /* 54: "*.rela.dyn_" */
        BYTE(0x2A) BYTE(0x2E) BYTE(0x72) BYTE(0x65) BYTE(0x6C) BYTE(0x61) BYTE(0x2E) BYTE(0x64) BYTE(0x79) BYTE(0x6E) BYTE(0x5F) BYTE(0)
        /* 66: "*.shstrtab_" */
        BYTE(0x2A) BYTE(0x2E) BYTE(0x73) BYTE(0x68) BYTE(0x73) BYTE(0x74) BYTE(0x72) BYTE(0x74) BYTE(0x61) BYTE(0x62) BYTE(0x5F) BYTE(0)
    }
    __shstrtab_end = .;

    /* 7. Section Headers (Ef64_Shdr) */
    . = ALIGN(8);
    __shdr_start = .;
    .ef_shdr : {
        /* Shdr[0]: SHT_NULL */
        LONG(0) LONG(0) QUAD(0) QUAD(0) QUAD(0) QUAD(0) LONG(0) LONG(0) QUAD(0) QUAD(0)

        /* Shdr[1]: "*.text_" */
        LONG(1) LONG(1) QUAD(6) QUAD(__text_start) QUAD(__text_start)
        QUAD(__text_end - __text_start) LONG(0) LONG(0) QUAD(16) QUAD(0)

        /* Shdr[2]: "*.rodata_" */
        LONG(9) LONG(1) QUAD(2) QUAD(__rodata_start) QUAD(__rodata_start)
        QUAD(__rodata_end - __rodata_start) LONG(0) LONG(0) QUAD(16) QUAD(0)

        /* Shdr[3]: "*.data_" */
        LONG(19) LONG(1) QUAD(3) QUAD(__data_start) QUAD(__data_start)
        QUAD(__data_end - __data_start) LONG(0) LONG(0) QUAD(16) QUAD(0)

        /* Shdr[4]: "*.bss_" */
        LONG(27) LONG(8) QUAD(3) QUAD(__bss_start) QUAD(__bss_start)
        QUAD(__bss_end - __bss_start) LONG(0) LONG(0) QUAD(16) QUAD(0)

        /* Shdr[5]: "*.dynsym_" (SHT_DYNSYM=11, sh_link=6 -> *.dynstr_, entsize=24) */
        LONG(34) LONG(11) QUAD(2) QUAD(__dynsym_start) QUAD(__dynsym_start)
        QUAD(__dynsym_end - __dynsym_start) LONG(6) LONG(1) QUAD(8) QUAD(24)

        /* Shdr[6]: "*.dynstr_" (SHT_STRTAB=3) */
        LONG(44) LONG(3) QUAD(2) QUAD(__dynstr_start) QUAD(__dynstr_start)
        QUAD(__dynstr_end - __dynstr_start) LONG(0) LONG(0) QUAD(1) QUAD(0)

        /* Shdr[7]: "*.rela.dyn_" (SHT_RELA=4, sh_link=5 -> *.dynsym_, entsize=24) */
        LONG(54) LONG(4) QUAD(2) QUAD(__reladyn_start) QUAD(__reladyn_start)
        QUAD(__reladyn_end - __reladyn_start) LONG(5) LONG(0) QUAD(8) QUAD(24)

        /* Shdr[8]: "*.shstrtab_" (SHT_STRTAB=3) */
        LONG(66) LONG(3) QUAD(0) QUAD(__shstrtab_start) QUAD(__shstrtab_start)
        QUAD(__shstrtab_end - __shstrtab_start) LONG(0) LONG(0) QUAD(1) QUAD(0)
    }

    /* PATCH 2: `ld -shared` fails if .hash/.gnu.hash are discarded. Park them (and .dynamic)
     * after the section headers: outside the PT_LOAD image, ignored by the EF loader. */
    .ef_unused : { *(.gnu.hash) *(.hash) *(.dynamic) }

    /DISCARD/ : {
        *(.comment)
        *(.note*)
    }
}
