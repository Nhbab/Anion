/* Drop-in MMIO mapping helper for arch/i386/devfs.c.
 * Keeps /dev/fb0 dormant (g_fb.enabled = false) at boot until ANION_FBIOENABLE (-fb).
 * Note: 32-bit PHYS_TO_VIRT (0xC0000000+) cannot map high PCI/VBE LFBs >= 0x40000000;
 * return NULL there until a dedicated MMIO VA window is reserved.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "kernel.h"

#ifndef PTE_PWT
#define PTE_PWT 0x008u
#endif
#ifndef PTE_PCD
#define PTE_PCD 0x010u
#endif

static inline void invlpg_va(uint32_t va) {
    __asm__ volatile ("invlpg (%0)" : : "r"(va) : "memory");
}

static void *fb_map_mmio_safe(uint32_t phys, uint32_t size) {
    if (phys == 0u || size == 0u) return NULL;

    uint32_t start = phys & ~0xFFFu;
    uint32_t end   = (phys + size + 0xFFFu) & ~0xFFFu;
    if (end < start) return NULL;

    /* Reject addresses that overflow the 0xC0000000 direct-map window */
    if (start >= (0xFFFFFFFFu - KERNEL_PHYS_MAP_BASE) ||
        end   >= (0xFFFFFFFFu - KERNEL_PHYS_MAP_BASE)) {
        return NULL;
    }

    uint32_t pd_phys = vmm_kernel_pd();
    uint32_t flags   = PTE_PRESENT | PTE_WRITE | PTE_PWT | PTE_PCD;

    for (uint32_t off = 0u; off < (end - start); off += 0x1000u) {
        uint32_t pa = start + off;
        uint32_t va = pa + KERNEL_PHYS_MAP_BASE;
        if (!vmm_map_page(pd_phys, va, pa, flags))
            return NULL;
        invlpg_va(va);
    }

    return (void *)(uintptr_t)(phys + KERNEL_PHYS_MAP_BASE);
}
