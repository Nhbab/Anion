#include "kernel.h"

#define PDE_INDEX(va) (((uint32_t)(va) >> 22) & 0x3FFu)
#define PTE_INDEX(va) (((uint32_t)(va) >> 12) & 0x3FFu)
#define PTE_ADDR(x)   ((uint32_t)(x) & 0xFFFFF000u)

extern void pmm_set_paging_active(void);

static uint32_t kernel_pd_phys;
static bool     paging_is_on;

static inline uint32_t *phys_ptr(uint32_t paddr) {
    return (uint32_t *)(paging_is_on ? PHYS_TO_VIRT(paddr) : (void *)paddr);
}

void paging_init(uint32_t max_phys_addr) {
    paging_is_on = false;
    kernel_pd_phys = pmm_alloc_zero_frame();
    if (!kernel_pd_phys) kpanic("paging_init: out of physical frames");

    uint32_t *pd = (uint32_t *)kernel_pd_phys;

    /* 1. Identity-map [0x00000000 .. 0x00400000) supervisor-only (BIOS, VGA, kernel). */
    uint32_t pt0 = pmm_alloc_zero_frame();
    if (!pt0) kpanic("paging_init: out of frames for pt0");
    uint32_t *pt0_ptr = (uint32_t *)pt0;
    for (uint32_t i = 0; i < 1024u; i++) {
        pt0_ptr[i] = (i * PAGE_SIZE) | PTE_PRESENT | PTE_WRITE;
    }
    pd[0] = pt0 | PTE_PRESENT | PTE_WRITE;

    /* 2. Direct physical map at KERNEL_PHYS_MAP_BASE (0xC0000000+). */
    uint32_t map_end = PAGE_UP(max_phys_addr);
    if (map_end > 256u * 1024u * 1024u)
        map_end = 256u * 1024u * 1024u;
    uint32_t num_pts = (map_end + (4u * 1024u * 1024u - 1u)) / (4u * 1024u * 1024u);
    uint32_t base_pde = PDE_INDEX(KERNEL_PHYS_MAP_BASE);

    for (uint32_t t = 0; t < num_pts; t++) {
        uint32_t pt = pmm_alloc_zero_frame();
        if (!pt) kpanic("paging_init: out of frames for phys map");
        uint32_t *pt_ptr = (uint32_t *)pt;
        for (uint32_t i = 0; i < 1024u; i++) {
            uint32_t pa = (t * 1024u + i) * PAGE_SIZE;
            if (pa < map_end)
                pt_ptr[i] = pa | PTE_PRESENT | PTE_WRITE;
        }
        pd[base_pde + t] = pt | PTE_PRESENT | PTE_WRITE;
    }

    /* 3. Pre-allocate PDEs for KERNEL_HEAP_BASE (16 MiB) so all user PDs share them. */
    uint32_t heap_pdes = KERNEL_HEAP_MAX_SIZE / (4u * 1024u * 1024u);
    uint32_t heap_base_pde = PDE_INDEX(KERNEL_HEAP_BASE);
    for (uint32_t i = 0; i < heap_pdes; i++) {
        uint32_t pt = pmm_alloc_zero_frame();
        if (!pt) kpanic("paging_init: out of frames for heap pts");
        pd[heap_base_pde + i] = pt | PTE_PRESENT | PTE_WRITE;
    }

    /* Enable paging: load CR3 and set CR0.PG */
    write_cr3(kernel_pd_phys);
    uint32_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u;
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0) : "memory");

    paging_is_on = true;
    pmm_set_paging_active();
}

uint32_t vmm_kernel_pd(void) {
    return kernel_pd_phys;
}

uint32_t vmm_create_user_pd(void) {
    uint32_t pd_phys = pmm_alloc_zero_frame();
    if (!pd_phys) return 0;

    uint32_t *dst = phys_ptr(pd_phys);
    const uint32_t *src = phys_ptr(kernel_pd_phys);

    /* Share PDE[0] (0..4 MiB kernel) and PDE[768..1023] (0xC0000000+ kernel map & heap). */
    dst[0] = src[0];
    for (uint32_t i = PDE_INDEX(KERNEL_PHYS_MAP_BASE); i < 1024u; i++) {
        dst[i] = src[i];
    }
    return pd_phys;
}

uint32_t vmm_clone_user_pd(uint32_t src_pd_phys) {
    uint32_t dst_pd_phys = vmm_create_user_pd();
    if (!dst_pd_phys) return 0;

    uint32_t *src_pd = phys_ptr(src_pd_phys);
    uint32_t user_end_pde = PDE_INDEX(KERNEL_PHYS_MAP_BASE);

    for (uint32_t pde_i = 1; pde_i < user_end_pde; pde_i++) {
        if (!(src_pd[pde_i] & PTE_PRESENT))
            continue;
        uint32_t *src_pt = phys_ptr(PTE_ADDR(src_pd[pde_i]));
        for (uint32_t pte_i = 0; pte_i < 1024u; pte_i++) {
            uint32_t pte = src_pt[pte_i];
            if (!(pte & PTE_PRESENT))
                continue;
            uint32_t old_pa = PTE_ADDR(pte);
            uint32_t new_pa = pmm_alloc_frame();
            if (!new_pa) {
                vmm_destroy_user_pd(dst_pd_phys);
                return 0;
            }
            k_memcpy(phys_ptr(new_pa), phys_ptr(old_pa), PAGE_SIZE);
            uint32_t va = (pde_i << 22) | (pte_i << 12);
            uint32_t flags = pte & 0xFFFu;
            if (!vmm_map_page(dst_pd_phys, va, new_pa, flags)) {
                pmm_free_frame(new_pa);
                vmm_destroy_user_pd(dst_pd_phys);
                return 0;
            }
        }
    }
    return dst_pd_phys;
}

void vmm_destroy_user_pd(uint32_t pd_phys) {
    if (!pd_phys || pd_phys == kernel_pd_phys)
        return;

    uint32_t *pd = phys_ptr(pd_phys);
    uint32_t user_end_pde = PDE_INDEX(KERNEL_PHYS_MAP_BASE);

    /* Free user-space page tables and mapped physical frames (PDE[1 .. 767]). */
    for (uint32_t pde_i = 1; pde_i < user_end_pde; pde_i++) {
        if (!(pd[pde_i] & PTE_PRESENT))
            continue;
        uint32_t pt_phys = PTE_ADDR(pd[pde_i]);
        uint32_t *pt = phys_ptr(pt_phys);
        for (uint32_t pte_i = 0; pte_i < 1024u; pte_i++) {
            if (pt[pte_i] & PTE_PRESENT) {
                pmm_free_frame(PTE_ADDR(pt[pte_i]));
            }
        }
        pmm_free_frame(pt_phys);
        pd[pde_i] = 0;
    }

    pmm_free_frame(pd_phys);
}

bool vmm_map_page(uint32_t pd_phys, uint32_t vaddr, uint32_t paddr, uint32_t flags) {
    uint32_t *pd = phys_ptr(pd_phys);
    uint32_t pde_i = PDE_INDEX(vaddr);
    uint32_t pte_i = PTE_INDEX(vaddr);

    if (!(pd[pde_i] & PTE_PRESENT)) {
        uint32_t pt_phys = pmm_alloc_zero_frame();
        if (!pt_phys) return false;
        uint32_t pde_flags = PTE_PRESENT | PTE_WRITE | (flags & PTE_USER);
        pd[pde_i] = pt_phys | pde_flags;
    } else if (flags & PTE_USER) {
        pd[pde_i] |= PTE_USER;
    }

    uint32_t *pt = phys_ptr(PTE_ADDR(pd[pde_i]));
    pt[pte_i] = PTE_ADDR(paddr) | (flags & 0xFFFu) | PTE_PRESENT;

    if (read_cr3() == pd_phys)
        invlpg(vaddr);
    return true;
}

void vmm_unmap_page(uint32_t pd_phys, uint32_t vaddr, bool free_phys) {
    uint32_t *pd = phys_ptr(pd_phys);
    uint32_t pde_i = PDE_INDEX(vaddr);
    if (!(pd[pde_i] & PTE_PRESENT)) return;

    uint32_t *pt = phys_ptr(PTE_ADDR(pd[pde_i]));
    uint32_t pte_i = PTE_INDEX(vaddr);
    if (pt[pte_i] & PTE_PRESENT) {
        if (free_phys)
            pmm_free_frame(PTE_ADDR(pt[pte_i]));
        pt[pte_i] = 0;
        if (read_cr3() == pd_phys)
            invlpg(vaddr);
    }
}

uint32_t vmm_get_pte(uint32_t pd_phys, uint32_t vaddr) {
    uint32_t *pd = phys_ptr(pd_phys);
    uint32_t pde_i = PDE_INDEX(vaddr);
    if (!(pd[pde_i] & PTE_PRESENT)) return 0;
    uint32_t *pt = phys_ptr(PTE_ADDR(pd[pde_i]));
    return pt[PTE_INDEX(vaddr)];
}

uint32_t vmm_get_phys(uint32_t pd_phys, uint32_t vaddr) {
    uint32_t pte = vmm_get_pte(pd_phys, vaddr);
    if (!(pte & PTE_PRESENT)) return 0;
    return PTE_ADDR(pte) | (vaddr & 0xFFFu);
}

void vmm_switch_pd(uint32_t pd_phys) {
    if (read_cr3() != pd_phys)
        write_cr3(pd_phys);
}

bool vmm_copy_to_user(uint32_t pd_phys, uint32_t user_vaddr, const void *src, size_t len) {
    const uint8_t *s = (const uint8_t *)src;
    while (len > 0) {
        uint32_t pa = vmm_get_phys(pd_phys, user_vaddr);
        if (!pa) return false;
        uint32_t page_off = user_vaddr & 0xFFFu;
        size_t chunk = PAGE_SIZE - page_off;
        if (chunk > len) chunk = len;
        k_memcpy(PHYS_TO_VIRT(pa), s, chunk);
        user_vaddr += (uint32_t)chunk;
        s += chunk;
        len -= chunk;
    }
    return true;
}

bool vmm_zero_user(uint32_t pd_phys, uint32_t user_vaddr, size_t len) {
    while (len > 0) {
        uint32_t pa = vmm_get_phys(pd_phys, user_vaddr);
        if (!pa) return false;
        uint32_t page_off = user_vaddr & 0xFFFu;
        size_t chunk = PAGE_SIZE - page_off;
        if (chunk > len) chunk = len;
        k_memset(PHYS_TO_VIRT(pa), 0, chunk);
        user_vaddr += (uint32_t)chunk;
        len -= chunk;
    }
    return true;
}

bool vmm_validate_user_buf(uint32_t pd_phys, uint32_t user_vaddr, size_t len, bool write) {
    if (len == 0) return true;
    if (user_vaddr < USER_SPACE_START || user_vaddr >= USER_STACK_TOP)
        return false;
    if (len > USER_STACK_TOP - user_vaddr)
        return false;

    uint32_t start = PAGE_DOWN(user_vaddr);
    uint32_t end   = PAGE_UP(user_vaddr + len);
    for (uint32_t va = start; va < end; va += PAGE_SIZE) {
        uint32_t pte = vmm_get_pte(pd_phys, va);
        if (!(pte & PTE_PRESENT) || !(pte & PTE_USER))
            return false;
        if (write && !(pte & PTE_WRITE))
            return false;
    }
    return true;
}

bool vmm_validate_user_str(uint32_t pd_phys, uint32_t user_vaddr, size_t max_len) {
    if (user_vaddr < USER_SPACE_START || user_vaddr >= USER_STACK_TOP)
        return false;

    for (size_t i = 0; i < max_len; i++) {
        uint32_t va = user_vaddr + (uint32_t)i;
        if (va >= USER_STACK_TOP) return false;
        if (i == 0 || (va & 0xFFFu) == 0) {
            uint32_t pte = vmm_get_pte(pd_phys, va);
            if (!(pte & PTE_PRESENT) || !(pte & PTE_USER))
                return false;
        }
        if (*(const char *)va == '\0')
            return true;
    }
    return false;
}
