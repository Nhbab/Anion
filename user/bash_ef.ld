EF_CLASS      = 1;        /* 1 = 32-bit */
EF_DATA       = 1;        /* 1 = Little-Endian */
EF_OSABI      = 0;
EF_ABIVERSION = 0;

EF_TYPE       = 2;        /* 2 = ET_EXEC (.ef executable) */
EF_MACHINE    = 0x03;     /* EM_386 */
EF_VERSION    = 1;
EF_FLAGS      = 0;
EF_EHSIZE     = 64;
EF_PHENTSIZE  = 56;
EF_PHNUM      = 2;        /* Phdr[0]: PT_LOAD, Phdr[1]: PT_TLS */
EF_SHENTSIZE  = 64;
EF_SHNUM      = 1;
EF_SHSTRNDX   = 0;

ENTRY(_efl_start)

SECTIONS
{
    . = 0x00400000;
    PROVIDE_HIDDEN(__ehdr_start = .);

    .ef_header : {
        BYTE(0x45) BYTE(0x46) BYTE(0x2B) BYTE(0x65) BYTE(0x66) BYTE(0x5F) /* "EF+ef_" */
        BYTE(EF_CLASS) BYTE(EF_DATA) BYTE(EF_VERSION) BYTE(EF_OSABI)
        BYTE(EF_ABIVERSION) BYTE(0) BYTE(0) BYTE(0) BYTE(0) BYTE(0)

        SHORT(EF_TYPE)
        SHORT(EF_MACHINE)
        LONG(EF_VERSION)
        QUAD(ABSOLUTE(_efl_start))
        QUAD(__phdr_start - __ehdr_start)
        QUAD(0)
        LONG(EF_FLAGS)
        SHORT(EF_EHSIZE)
        SHORT(EF_PHENTSIZE)
        SHORT(EF_PHNUM)
        SHORT(EF_SHENTSIZE)
        SHORT(EF_SHNUM)
        SHORT(EF_SHSTRNDX)
    }

    __phdr_start = .;
    .ef_phdr : {
        /* Phdr[0]: PT_LOAD (p_type=1, p_flags=7 RWX) */
        LONG(1) LONG(7)
        QUAD(0)
        QUAD(__ehdr_start)
        QUAD(__ehdr_start)
        QUAD(__data_end - __ehdr_start)
        QUAD(__bss_end - __ehdr_start)
        QUAD(0x1000)

        /* Phdr[1]: PT_TLS (p_type=7, p_flags=4 R) */
        LONG(7) LONG(4)
        QUAD(__tls_start - __ehdr_start)
        QUAD(__tls_start)
        QUAD(__tls_start)
        QUAD(__tls_tdata_end - __tls_start)
        QUAD(__tls_end - __tls_start)
        QUAD(16)
    }

    . = ALIGN(16);
    "*.text_" : {
        *(.text.startup)
        *(.text .text.*)
    }

    . = ALIGN(16);
    "*.rodata_" : {
        *(.rodata .rodata.*)
    }

    . = ALIGN(4);
    .init_array : {
        PROVIDE_HIDDEN(__preinit_array_start = .);
        KEEP(*(.preinit_array))
        PROVIDE_HIDDEN(__preinit_array_end = .);

        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
        KEEP(*(.init_array .ctors))
        PROVIDE_HIDDEN(__init_array_end = .);

        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.dtors.*)))
        KEEP(*(.fini_array .dtors))
        PROVIDE_HIDDEN(__fini_array_end = .);
    }

    . = ALIGN(4096);
    "*.data_" : {
        *(.data .data.*)
    }

    . = ALIGN(16);
    __tls_start = .;
    .tdata : {
        *(.tdata .tdata.*)
    }
    __tls_tdata_end = .;
    .tbss : {
        *(.tbss .tbss.*)
    }
    __tls_end = .;
    __data_end = .;

    . = ALIGN(4096);
    __bss_start = .;
    "*.bss_" : {
        *(.bss .bss.*)
        *(COMMON)
    }
    __bss_end = .;

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
    }
}
