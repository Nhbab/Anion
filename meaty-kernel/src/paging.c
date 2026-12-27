#include "kernel.h"

#define PDE_PRESENT  0x001
#define PDE_RW       0x002
#define PDE_US       0x004      /* user-accessible */
#define PDE_PS       0x080      /* 4 MiB page */
#define CR4_PSE      0x010

static uint32_t page_directory[1024] __attribute__((aligned(4096)));

/* Kernel address space: identity map (virtual == physical), supervisor-only. */
void paging_init(uint32_t mib) {
    uint32_t pages = mib / 4;
    if (pages > 1024) pages = 1024;

    for (uint32_t i = 0; i < 1024; i++)
        page_directory[i] = 0;
    for (uint32_t i = 0; i < pages; i++)
        page_directory[i] = (i << 22) | PDE_PS | PDE_RW | PDE_PRESENT;

    uint32_t cr4, cr0;
    __asm__ volatile ("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= CR4_PSE;
    __asm__ volatile ("mov %0, %%cr4" : : "r"(cr4));

    paging_switch((uint32_t)(uintptr_t)page_directory);

    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u;
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0));
}

uint32_t paging_kernel_cr3(void) {
    return (uint32_t)(uintptr_t)page_directory;
}

void paging_switch(uint32_t pd_phys) {
    __asm__ volatile ("mov %0, %%cr3" : : "r"(pd_phys) : "memory");
}

/* A process sees the kernel mapping (supervisor-only) everywhere, except that its
 * user window at USER_BASE is backed by its own physical 4 MiB slot. */
void paging_build_user(uint32_t *pd, uint32_t phys_slot) {
    for (uint32_t i = 0; i < 1024; i++)
        pd[i] = page_directory[i];
    pd[USER_BASE >> 22] = phys_slot | PDE_PS | PDE_US | PDE_RW | PDE_PRESENT;
}
