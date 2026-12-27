/* app.ld - Complete EF+ef_ Executable Format Linker Script */
ENTRY(_efl_start)

/* EF+ef_ Header Constants (32-bit Little-Endian x86 by default) */
EF_CLASS      = 1;        /* 1 = 32-bit, 2 = 64-bit */
EF_DATA       = 1;        /* 1 = Little-Endian, 2 = Big-Endian */
EF_OSABI      = 0;        /* 0 = EF+ef_ Bare-Metal / System V */
EF_ABIVERSION = 0;

EF_TYPE       = 2;        /* 2 = ET_EXEC (Executable) */
EF_MACHINE    = 0x03;     /* 0x03 = EM_386 (x86), 0x3E = EM_X86_64 */
EF_VERSION    = 1;        /* Current format version */
EF_FLAGS      = 0;        /* Architecture-specific flags */
EF_EHSIZE     = 64;       /* Size of Ef64_Ehdr (64 bytes) */
EF_PHENTSIZE  = 56;       /* Size of Ef64_Phdr (56 bytes) */
EF_PHNUM      = 2;        /* Number of Program Headers (LOAD + TLS) */
EF_SHENTSIZE  = 64;       /* Size of Ef64_Shdr (64 bytes) */
EF_SHNUM      = 8;        /* Number of Section Headers */
EF_SHSTRNDX   = 7;        /* Section Header String Table Index */

SECTIONS
{
    . = 0x400000;
    PROVIDE_HIDDEN(__ehdr_start = .);

    /* =====================================================================
     * 1. Ef64_Ehdr (64-Byte Executable Header)
     * ===================================================================== */
    .ef_header : {
        /* ef_ident[0..5]: Magic "EF+ef_" */
        BYTE(0x45) BYTE(0x46) BYTE(0x2B) BYTE(0x65) BYTE(0x66) BYTE(0x5F)
        /* ef_ident[6..9]: Class, Data, Version, OSABI */
        BYTE(EF_CLASS) BYTE(EF_DATA) BYTE(EF_VERSION) BYTE(EF_OSABI)
        /* ef_ident[10..15]: ABI Version + Padding */
        BYTE(EF_ABIVERSION) BYTE(0) BYTE(0) BYTE(0) BYTE(0) BYTE(0)

        SHORT(EF_TYPE)          /* ef_type      (offset 0x10) */
        SHORT(EF_MACHINE)       /* ef_machine   (offset 0x12) */
        LONG(EF_VERSION)        /* ef_version   (offset 0x14) */
        QUAD(_efl_start)        /* ef_entry     (offset 0x18) */
        QUAD(__phdr_start - __ehdr_start) /* ef_phoff (offset 0x20) */
        QUAD(__shdr_start - __ehdr_start) /* ef_shoff (offset 0x28) */
        LONG(EF_FLAGS)          /* ef_flags     (offset 0x30) */
        SHORT(EF_EHSIZE)        /* ef_ehsize    (offset 0x34) */
        SHORT(EF_PHENTSIZE)     /* ef_phentsize (offset 0x36) */
        SHORT(EF_PHNUM)         /* ef_phnum     (offset 0x38) */
        SHORT(EF_SHENTSIZE)     /* ef_shentsize (offset 0x3A) */
        SHORT(EF_SHNUM)         /* ef_shnum     (offset 0x3C) */
        SHORT(EF_SHSTRNDX)      /* ef_shstrndx  (offset 0x3E) */
    }

    /* =====================================================================
     * 2. Program Headers (Ef64_Phdr Table)
     * ===================================================================== */
    __phdr_start = .;
    .ef_phdr : {
        /* Phdr[0]: PT_LOAD (p_type=1, p_flags=7 RWX) */
        LONG(1) LONG(7)
        QUAD(0)
        QUAD(__ehdr_start)
        QUAD(__ehdr_start)
        QUAD(__bss_start - __ehdr_start)
        QUAD(__bss_end - __ehdr_start)
        QUAD(0x1000)

        /* Phdr[1]: PT_TLS (p_type=7, p_flags=4 R) */
        LONG(7) LONG(4)
        QUAD(__tdata_start - __ehdr_start)
        QUAD(__tdata_start)
        QUAD(__tdata_start)
        QUAD(__tdata_end - __tdata_start)
        QUAD(__tbss_end - __tdata_start)
        QUAD(16)
    }

    /* =====================================================================
     * 3. Code & Read-Only Sections (*.<name>_)
     * ===================================================================== */
    __text_start = .;
    "*.init_" : { KEEP(*(SORT_NONE(.init))) }
    "*.plt_"  : { *(.plt) *(.plt.*) *(.iplt) }
    "*.text_" : { *(.text .text.*) }
    "*.fini_" : { KEEP(*(SORT_NONE(.fini))) }
    __text_end = .;

    . = ALIGN(16);
    __rodata_start = .;
    "*.rodata_"   : { *(.rodata .rodata.*) }
    "*.eh_frame_" : { KEEP(*(.eh_frame)) *(.eh_frame.*) }
    __rodata_end = .;

    /* =====================================================================
     * 4. Constructors / Destructors & Thread-Local Storage (TLS)
     * ===================================================================== */
    . = ALIGN(16);
    "*.preinit_array_" : {
        PROVIDE_HIDDEN(__preinit_array_start = .);
        KEEP(*(.preinit_array))
        PROVIDE_HIDDEN(__preinit_array_end = .);
    }

    "*.init_array_" : {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
        KEEP(*(.init_array))
        PROVIDE_HIDDEN(__init_array_end = .);
    }

    "*.fini_array_" : {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*)))
        KEEP(*(.fini_array))
        PROVIDE_HIDDEN(__fini_array_end = .);
    }

    . = ALIGN(16);
    __tdata_start = .;
    "*.tdata_" : { *(.tdata .tdata.*) }
    __tdata_end = .;

    . = ALIGN(16);
    __tbss_start = .;
    "*.tbss_" : { *(.tbss .tbss.*) *(.tcommon) }
    __tbss_end = .;

    /* =====================================================================
     * 5. Writable Data & BSS Sections
     * ===================================================================== */
    . = ALIGN(16);
    __data_start = .;
    "*.got_"  : { *(.got) *(.got.plt) *(.igot.plt) }
    "*.data_" : { *(.data .data.*) }
    __data_end = .;

    . = ALIGN(16);
    __bss_start = .;
    "*.bss_" : { *(.bss .bss.*) *(COMMON) }
    __bss_end = .;

    /* =====================================================================
     * 6. Section Header String Table (*.shstrtab_) & Section Headers
     * ===================================================================== */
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
        /* 34: "*.tdata_" */
        BYTE(0x2A) BYTE(0x2E) BYTE(0x74) BYTE(0x64) BYTE(0x61) BYTE(0x74) BYTE(0x61) BYTE(0x5F) BYTE(0)
        /* 43: "*.tbss_" */
        BYTE(0x2A) BYTE(0x2E) BYTE(0x74) BYTE(0x62) BYTE(0x73) BYTE(0x73) BYTE(0x5F) BYTE(0)
        /* 51: "*.shstrtab_" */
        BYTE(0x2A) BYTE(0x2E) BYTE(0x73) BYTE(0x68) BYTE(0x73) BYTE(0x74) BYTE(0x72) BYTE(0x74) BYTE(0x61) BYTE(0x62) BYTE(0x5F) BYTE(0)
    }
    __shstrtab_end = .;

    . = ALIGN(8);
    __shdr_start = .;
    .ef_shdr : {
        /* Shdr[0]: SHT_NULL */
        LONG(0) LONG(0) QUAD(0) QUAD(0) QUAD(0) QUAD(0) LONG(0) LONG(0) QUAD(0) QUAD(0)

        /* Shdr[1]: "*.text_" (SHT_PROGBITS=1, SHF_ALLOC|SHF_EXECINSTR=6) */
        LONG(1) LONG(1) QUAD(6) QUAD(__text_start) QUAD(__text_start - __ehdr_start)
        QUAD(__text_end - __text_start) LONG(0) LONG(0) QUAD(16) QUAD(0)

        /* Shdr[2]: "*.rodata_" (SHT_PROGBITS=1, SHF_ALLOC=2) */
        LONG(9) LONG(1) QUAD(2) QUAD(__rodata_start) QUAD(__rodata_start - __ehdr_start)
        QUAD(__rodata_end - __rodata_start) LONG(0) LONG(0) QUAD(16) QUAD(0)

        /* Shdr[3]: "*.data_" (SHT_PROGBITS=1, SHF_WRITE|SHF_ALLOC=3) */
        LONG(19) LONG(1) QUAD(3) QUAD(__data_start) QUAD(__data_start - __ehdr_start)
        QUAD(__data_end - __data_start) LONG(0) LONG(0) QUAD(16) QUAD(0)

        /* Shdr[4]: "*.bss_" (SHT_NOBITS=8, SHF_WRITE|SHF_ALLOC=3) */
        LONG(27) LONG(8) QUAD(3) QUAD(__bss_start) QUAD(__bss_start - __ehdr_start)
        QUAD(__bss_end - __bss_start) LONG(0) LONG(0) QUAD(16) QUAD(0)

        /* Shdr[5]: "*.tdata_" (SHT_PROGBITS=1, SHF_WRITE|SHF_ALLOC|SHF_TLS=0x403) */
        LONG(34) LONG(1) QUAD(0x403) QUAD(__tdata_start) QUAD(__tdata_start - __ehdr_start)
        QUAD(__tdata_end - __tdata_start) LONG(0) LONG(0) QUAD(16) QUAD(0)

        /* Shdr[6]: "*.tbss_" (SHT_NOBITS=8, SHF_WRITE|SHF_ALLOC|SHF_TLS=0x403) */
        LONG(43) LONG(8) QUAD(0x403) QUAD(__tbss_start) QUAD(__tbss_start - __ehdr_start)
        QUAD(__tbss_end - __tbss_start) LONG(0) LONG(0) QUAD(16) QUAD(0)

        /* Shdr[7]: "*.shstrtab_" (SHT_STRTAB=3, flags=0) */
        LONG(51) LONG(3) QUAD(0) QUAD(__shstrtab_start) QUAD(__shstrtab_start - __ehdr_start)
        QUAD(__shstrtab_end - __shstrtab_start) LONG(0) LONG(0) QUAD(1) QUAD(0)
    }

    /DISCARD/ : {
        *(.comment)
        *(.note*)
    }
}
