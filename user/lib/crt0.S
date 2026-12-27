/* User-space C runtime entry point for .ef (EF+ef_) executables. */
.section .text
.global _efl_start
_efl_start:
    xor  %ebp, %ebp
    mov  (%esp), %eax          /* argc */
    lea  4(%esp), %ebx         /* argv */
    lea  8(%esp,%eax,4), %ecx  /* envp */
1:
    mov  (%ecx), %edx
    add  $4, %ecx
    test %edx, %edx
    jnz  1b                    /* %ecx now points to auxv */
    push %ecx                  /* auxv */
    push %ebx                  /* argv */
    push %eax                  /* argc */
    call __ef_start_c
2:
    jmp  2b
