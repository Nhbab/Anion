/* Context switch between kernel stacks of tasks.
 * void switch_context(uint32_t **old_esp_ptr, uint32_t *new_esp);
 */
.section .text
.global switch_context
switch_context:
    mov  4(%esp), %eax      /* old_esp_ptr */
    mov  8(%esp), %edx      /* new_esp */

    push %ebp
    push %ebx
    push %esi
    push %edi

    mov  %esp, (%eax)
    mov  %edx, %esp

    pop  %edi
    pop  %esi
    pop  %ebx
    pop  %ebp
    ret
