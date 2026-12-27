#include "kernel.h"
#include "ef_sys.h"

#define SYSCALL_VECTOR  0x80
#define GATE_TRAP_DPL3  0xEF   /* trap gate callable from ring 3; IF stays set so reads may block */

/* A user pointer is only valid if the whole range lies inside the user window. */
static bool user_range_ok(uint32_t p, uint32_t n) {
    return p >= USER_BASE && p < USER_LIMIT && n <= USER_LIMIT - p;
}

extern void isr128(void);      /* stub generated in interrupts.S */

/* ABI: eax = number, ebx/ecx/edx = args, return value in eax. */
static void syscall_handler(struct regs *r) {
    switch (r->eax) {

    case SYS_EXIT:
        process_leave(r, (int)r->ebx);                /* exit code -> ef_call() return */
        break;

    case SYS_WRITE: {
        if ((r->ebx != 1 && r->ebx != 2) || !user_range_ok(r->ecx, r->edx)) {
            r->eax = (uint32_t)-1;
            break;
        }
        const char *buf = (const char *)(uintptr_t)r->ecx;
        uint32_t len = r->edx;
        for (uint32_t i = 0; i < len; i++)
            console_putc(buf[i]);
        r->eax = len;
        break;
    }

    case SYS_READ: {
        if (r->ebx != 0 || !user_range_ok(r->ecx, r->edx)) {
            r->eax = (uint32_t)-1;
            break;
        }
        char *buf = (char *)(uintptr_t)r->ecx;
        uint32_t max = r->edx, n = 0;
        while (n < max) {
            int c = keyboard_getc();
            if (c == '\b') {
                if (n > 0) { n--; console_puts("\b \b"); }
                continue;
            }
            console_putc((char)c);
            buf[n++] = (char)c;
            if (c == '\n')
                break;
        }
        r->eax = n;
        break;
    }

    case SYS_TICKS:
        r->eax = timer_ticks();
        break;

    default:
        r->eax = (uint32_t)-1;
        break;
    }
}

void syscall_init(void) {
    idt_set_gate(SYSCALL_VECTOR, (uint32_t)(uintptr_t)isr128, GATE_TRAP_DPL3);
    isr_register_handler(SYSCALL_VECTOR, syscall_handler);
}
