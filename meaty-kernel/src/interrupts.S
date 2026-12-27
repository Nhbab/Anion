/* Interrupt entry stubs, common trampoline, descriptor loaders and ring-3 entry/exit. */

.set USER_STACK_TOP, 0x7FFF00        /* top of the user window (inside 0x400000-0x7FFFFF) */
.set USER_DS,        0x23            /* 0x20 | RPL 3 */
.set USER_CS,        0x1B            /* 0x18 | RPL 3 */
.set KERNEL_DS,      0x10

.macro ISR_NOERR num
    .global isr\num
isr\num:
    push $0
    push $\num
    jmp  isr_common
.endm

.macro ISR_ERR num
    .global isr\num
isr\num:
    push $\num
    jmp  isr_common
.endm

.section .text

/* CPU exceptions 0-31 */
ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_NOERR 21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_NOERR 29
ISR_ERR   30
ISR_NOERR 31

/* Hardware IRQs 0-15 remapped to vectors 32-47 */
ISR_NOERR 32
ISR_NOERR 33
ISR_NOERR 34
ISR_NOERR 35
ISR_NOERR 36
ISR_NOERR 37
ISR_NOERR 38
ISR_NOERR 39
ISR_NOERR 40
ISR_NOERR 41
ISR_NOERR 42
ISR_NOERR 43
ISR_NOERR 44
ISR_NOERR 45
ISR_NOERR 46
ISR_NOERR 47

/* int 0x80: syscall entry, installed as a DPL 3 trap gate */
ISR_NOERR 128

isr_common:
    pusha
    push %ds
    push %es
    push %fs
    push %gs
    mov  $KERNEL_DS, %ax
    mov  %ax, %ds
    mov  %ax, %es
    mov  %ax, %fs
    mov  %ax, %gs
    push %esp                         /* struct regs * */
    call isr_dispatch
    add  $4, %esp
    pop  %gs
    pop  %fs
    pop  %es
    pop  %ds
    popa
    add  $8, %esp                     /* drop int_no and err_code */
    iret                              /* pops useresp/ss too when returning to ring 3 */

/* Table of stub addresses consumed by idt_init() */
.section .data
.global isr_stub_table
isr_stub_table:
    .long isr0,  isr1,  isr2,  isr3,  isr4,  isr5,  isr6,  isr7
    .long isr8,  isr9,  isr10, isr11, isr12, isr13, isr14, isr15
    .long isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23
    .long isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
    .long isr32, isr33, isr34, isr35, isr36, isr37, isr38, isr39
    .long isr40, isr41, isr42, isr43, isr44, isr45, isr46, isr47

.section .text
.global gdt_flush
gdt_flush:
    mov  4(%esp), %eax
    lgdt (%eax)
    mov  $KERNEL_DS, %ax
    mov  %ax, %ds
    mov  %ax, %es
    mov  %ax, %fs
    mov  %ax, %gs
    mov  %ax, %ss
    ljmp $0x08, $.Lgdt_reload
.Lgdt_reload:
    ret

.global idt_flush
idt_flush:
    mov  4(%esp), %eax
    lidt (%eax)
    ret

.global tss_flush
tss_flush:
    mov  $0x28, %ax                   /* TSS selector */
    ltr  %ax
    ret

/* int ef_call(uint32_t entry)
 * Enters ring 3 at entry with the user stack at USER_STACK_TOP. Returns the
 * exit code when the program leaves through process_leave(), which points
 * the trap frame at ef_resume. The caller's CR3 must already be the process's. */
.global ef_call
ef_call:
    push %ebp
    push %ebx
    push %esi
    push %edi
    mov  %esp, ef_saved_esp
    pushl ef_saved_esp
    call tss_set_esp0                 /* traps from ring 3 land below this frame */
    add  $4, %esp
    mov  20(%esp), %ecx               /* entry: 4 saved regs + return address */
    mov  $USER_DS, %ax
    mov  %ax, %ds
    mov  %ax, %es
    mov  %ax, %fs
    mov  %ax, %gs
    pushl $USER_DS                    /* ss    */
    pushl $USER_STACK_TOP             /* esp   */
    pushl $0x202                      /* eflags: IF set */
    pushl $USER_CS                    /* cs    */
    pushl %ecx                        /* eip   */
    iret

.global ef_resume
ef_resume:
    mov  ef_saved_esp, %esp
    pop  %edi
    pop  %esi
    pop  %ebx
    pop  %ebp
    ret

.section .bss
.align 4
ef_saved_esp:
    .skip 4
