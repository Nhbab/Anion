/* Multiboot v1 entry point. GRUB loads us in 32-bit protected mode at 1 MiB. */

.set MB_MAGIC,    0x1BADB002
.set MB_FLAGS,    0x00000003          /* page-align modules + request memory map */
.set MB_CHECKSUM, -(MB_MAGIC + MB_FLAGS)

.section .multiboot, "a"
.align 4
    .long MB_MAGIC
    .long MB_FLAGS
    .long MB_CHECKSUM

.section .bss
.align 16
stack_bottom:
    .skip 65536                       /* 64 KiB kernel stack */
stack_top:

.section .text
.global _start
.type _start, @function
_start:
    cli
    mov  $stack_top, %esp
    xor  %ebp, %ebp
    cld
    push %ebx                         /* arg2: multiboot info pointer */
    push %eax                         /* arg1: multiboot magic        */
    call kmain
    cli
.Lhang:
    hlt
    jmp  .Lhang
.size _start, . - _start
