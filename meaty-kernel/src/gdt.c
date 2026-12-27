#include "kernel.h"

struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
} __attribute__((packed));

struct gdt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

/* 32-bit Task State Segment. Only ss0/esp0 are used: they tell the CPU where to
 * switch stacks when a trap or interrupt arrives while running in ring 3. */
struct tss {
    uint32_t prev_tss;
    uint32_t esp0, ss0, esp1, ss1, esp2, ss2;
    uint32_t cr3, eip, eflags;
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs;
    uint32_t ldt;
    uint16_t trap, iomap_base;
} __attribute__((packed));

/* Selectors. RPL 3 is OR'd onto the user ones. */
#define SEL_KCODE  0x08
#define SEL_KDATA  0x10
#define SEL_UCODE  0x1B   /* 0x18 | 3 */
#define SEL_UDATA  0x23   /* 0x20 | 3 */
#define SEL_TSS    0x28

#define GDT_ENTRIES 6

static struct gdt_entry gdt[GDT_ENTRIES];
static struct gdt_ptr   gp;
static struct tss       tss;

extern void gdt_flush(uint32_t gdt_ptr_addr);
extern void tss_flush(void);

static void gdt_set(int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran) {
    gdt[i].limit_low   = limit & 0xFFFF;
    gdt[i].base_low    = base & 0xFFFF;
    gdt[i].base_mid    = (base >> 16) & 0xFF;
    gdt[i].access      = access;
    gdt[i].granularity = ((limit >> 16) & 0x0F) | (gran & 0xF0);
    gdt[i].base_high   = (base >> 24) & 0xFF;
}

void gdt_init(void) {
    gdt_set(0, 0, 0,       0x00, 0x00);   /* null                       */
    gdt_set(1, 0, 0xFFFFF, 0x9A, 0xCF);   /* kernel code, DPL 0         */
    gdt_set(2, 0, 0xFFFFF, 0x92, 0xCF);   /* kernel data, DPL 0         */
    gdt_set(3, 0, 0xFFFFF, 0xFA, 0xCF);   /* user code,   DPL 3         */
    gdt_set(4, 0, 0xFFFFF, 0xF2, 0xCF);   /* user data,   DPL 3         */

    memset(&tss, 0, sizeof tss);
    tss.ss0 = SEL_KDATA;
    tss.iomap_base = sizeof tss;          /* no I/O permission bitmap */
    gdt_set(5, (uint32_t)(uintptr_t)&tss, sizeof tss - 1, 0x89, 0x00);   /* available 32-bit TSS */

    gp.limit = sizeof gdt - 1;
    gp.base  = (uint32_t)(uintptr_t)&gdt;
    gdt_flush((uint32_t)(uintptr_t)&gp);
    tss_flush();
}

void tss_set_esp0(uint32_t esp0) {
    tss.esp0 = esp0;
}
