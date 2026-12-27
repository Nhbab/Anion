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

struct tss_entry {
    uint32_t prev_tss;
    uint32_t esp0;
    uint32_t ss0;
    uint32_t esp1, ss1, esp2, ss2;
    uint32_t cr3, eip, eflags;
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs;
    uint32_t ldt;
    uint16_t trap;
    uint16_t iomap_base;
} __attribute__((packed));

#define GDT_ENTRIES 7

static struct gdt_entry gdt[GDT_ENTRIES];
static struct gdt_ptr   gp;
static struct tss_entry tss;

extern void gdt_flush(uint32_t gdt_ptr_addr);
extern void tss_flush(uint16_t tss_sel);

static void gdt_set(int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran) {
    gdt[i].limit_low   = limit & 0xFFFF;
    gdt[i].base_low    = base & 0xFFFF;
    gdt[i].base_mid    = (base >> 16) & 0xFF;
    gdt[i].access      = access;
    gdt[i].granularity = ((limit >> 16) & 0x0F) | (gran & 0xF0);
    gdt[i].base_high   = (base >> 24) & 0xFF;
}

void gdt_init(void) {
    k_memset(&tss, 0, sizeof(tss));
    tss.ss0 = GDT_KERNEL_DS;
    tss.iomap_base = sizeof(tss);

    gdt_set(0, 0, 0,       0x00, 0x00); /* 0x00: null        */
    gdt_set(1, 0, 0xFFFFF, 0x9A, 0xCF); /* 0x08: kernel code */
    gdt_set(2, 0, 0xFFFFF, 0x92, 0xCF); /* 0x10: kernel data */
    gdt_set(3, 0, 0xFFFFF, 0xFA, 0xCF); /* 0x18: user code   */
    gdt_set(4, 0, 0xFFFFF, 0xF2, 0xCF); /* 0x20: user data   */

    uint32_t tss_base  = (uint32_t)&tss;
    uint32_t tss_limit = sizeof(tss) - 1u;
    gdt_set(5, tss_base, tss_limit, 0x89, 0x00); /* 0x28: TSS */
    gdt_set(6, 0, 0xFFFFF, 0xF2, 0xCF);          /* 0x30: user TLS */

    gp.limit = sizeof(gdt) - 1;
    gp.base  = (uint32_t)&gdt;
    gdt_flush((uint32_t)&gp);
    tss_flush(GDT_TSS_SEL);
}

void tss_set_kernel_stack(uint32_t esp0) {
    tss.esp0 = esp0;
}

void gdt_set_tls(uint32_t base, uint32_t limit) {
    gdt_set(6, base, limit, 0xF2, 0xCF);
}
