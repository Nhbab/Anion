/* Meaty Kernel linker script.
 * Kernel code and data load at 1 MiB (multiboot convention) and stay inside the
 * first 4 MiB page, which every address space maps supervisor-only.
 * The embedded root filesystem goes at 32 MiB, above the user process slots
 * (8-24 MiB), so large files never overlap the kernel or a user window. */
ENTRY(_start)

SECTIONS
{
    . = 1M;

    .multiboot ALIGN(4) : { KEEP(*(.multiboot)) }

    .text ALIGN(4K) : { *(.text*) }

    .rodata ALIGN(4K) : { *(.rodata*) }

    .data ALIGN(4K) : { *(.data*) }

    .bss ALIGN(4K) : {
        *(COMMON)
        *(.bss*)
    }

    _kernel_end = .;

    . = 32M;
    .ramdisk ALIGN(4K) : { KEEP(*(.ramdisk)) }

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame) }
}
