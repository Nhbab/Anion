#include "kernel.h"
#include "task.h"

struct idt_entry {
    uint16_t base_low;
    uint16_t sel;
    uint8_t  zero;
    uint8_t  flags;
    uint16_t base_high;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

#define IDT_GATE_INT32  0x8E    /* present, ring 0, 32-bit interrupt gate */
#define IDT_GATE_USER32 0xEE    /* present, ring 3, 32-bit interrupt gate */
#define KERNEL_CS       0x08
#define NUM_STUBS       48
#define NUM_NAMED_EXC   20

static struct idt_entry idt[256];
static struct idt_ptr   idtp;
static isr_handler_t    handlers[256];

extern uint32_t isr_stub_table[NUM_STUBS];
extern void isr128(void);
extern void idt_flush(uint32_t idt_ptr_addr);

static const char *exception_names[NUM_NAMED_EXC] = {
    "Division By Zero",          "Debug",
    "Non-Maskable Interrupt",    "Breakpoint",
    "Overflow",                  "Bound Range Exceeded",
    "Invalid Opcode",            "Device Not Available",
    "Double Fault",              "Coprocessor Segment Overrun",
    "Invalid TSS",               "Segment Not Present",
    "Stack-Segment Fault",       "General Protection Fault",
    "Page Fault",                "Reserved",
    "x87 FPU Error",             "Alignment Check",
    "Machine Check",             "SIMD FPU Exception",
};

static void idt_set_flags(uint8_t n, uint32_t handler, uint8_t flags) {
    idt[n].base_low  = handler & 0xFFFF;
    idt[n].sel       = KERNEL_CS;
    idt[n].zero      = 0;
    idt[n].flags     = flags;
    idt[n].base_high = (handler >> 16) & 0xFFFF;
}

static void dump_regs(const struct regs *r) {
    kprintf("  eax=%08x ebx=%08x ecx=%08x edx=%08x\n", r->eax, r->ebx, r->ecx, r->edx);
    kprintf("  esi=%08x edi=%08x ebp=%08x\n", r->esi, r->edi, r->ebp);
    kprintf("  eip=%08x cs=%04x eflags=%08x err=%08x int=%u\n",
            r->eip, r->cs, r->eflags, r->err_code, r->int_no);
}

void isr_register_handler(uint8_t vector, isr_handler_t handler) {
    handlers[vector] = handler;
}

void idt_init(void) {
    for (int i = 0; i < NUM_STUBS; i++)
        idt_set_flags((uint8_t)i, isr_stub_table[i], IDT_GATE_INT32);

    /* Syscall gate: int 0x80 callable from ring 3 */
    idt_set_flags(0x80, (uint32_t)isr128, IDT_GATE_USER32);

    idtp.limit = sizeof(idt) - 1;
    idtp.base  = (uint32_t)&idt;
    idt_flush((uint32_t)&idtp);
}

/* Called from isr_common with a pointer to the saved register frame. */
void isr_dispatch(struct regs *r) {
    uint32_t n = r->int_no;

    if (n < 32 && !handlers[n]) {
        const char *ename = (n < NUM_NAMED_EXC) ? exception_names[n] : "Reserved exception";
        if ((r->cs & 3u) == 3u) {
            uint32_t fault_addr = (n == 14) ? read_cr2() : 0;
            task_fault_kill(n, ename, r->eip, fault_addr);
            return;
        }
        dump_regs(r);
        kpanic(ename);
    }

    if (handlers[n])
        handlers[n](r);

    if (n >= 32 && n < 48) {
        pic_send_eoi((uint8_t)(n - 32));
        if (n == 32)
            task_on_timer_tick();
    }
}
