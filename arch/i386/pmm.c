#include "kernel.h"

#define MAX_FRAMES (65536u) /* 256 MiB of 4 KiB frames */

extern uint8_t _kernel_start[];
extern uint8_t _kernel_end[];

static uint32_t bitmap[MAX_FRAMES / 32u];
static uint32_t total_frames;
static uint32_t free_frames;
static uint32_t max_phys;
static uint32_t alloc_hint;
static bool     paging_active;

static inline void frame_set_used(uint32_t idx) {
    if (!(bitmap[idx >> 5] & (1u << (idx & 31u)))) {
        bitmap[idx >> 5] |= (1u << (idx & 31u));
        if (free_frames > 0) free_frames--;
    }
}

static inline void frame_set_free(uint32_t idx) {
    if (bitmap[idx >> 5] & (1u << (idx & 31u))) {
        bitmap[idx >> 5] &= ~(1u << (idx & 31u));
        free_frames++;
    }
}

static inline bool frame_is_used(uint32_t idx) {
    return (bitmap[idx >> 5] & (1u << (idx & 31u))) != 0;
}

static void reserve_range(uint32_t start, uint32_t end) {
    if (end <= start) return;
    uint32_t first = start / PAGE_SIZE;
    uint32_t last  = (end + PAGE_SIZE - 1u) / PAGE_SIZE;
    if (last > total_frames) last = total_frames;
    for (uint32_t f = first; f < last; f++)
        frame_set_used(f);
}

void pmm_set_paging_active(void) {
    paging_active = true;
}

void pmm_init(const struct multiboot_info *mbi) {
    uint32_t upper_bytes = (mbi->flags & 0x01u) ? (mbi->mem_upper * 1024u) : (16u * 1024u * 1024u);
    max_phys = 0x100000u + upper_bytes;
    if (max_phys > MAX_FRAMES * PAGE_SIZE)
        max_phys = MAX_FRAMES * PAGE_SIZE;
    max_phys = PAGE_DOWN(max_phys);

    total_frames = max_phys / PAGE_SIZE;
    free_frames = 0;
    alloc_hint = 0x100000u / PAGE_SIZE;
    paging_active = false;

    /* Mark everything used initially, then free [1 MiB, max_phys). */
    for (uint32_t i = 0; i < MAX_FRAMES / 32u; i++)
        bitmap[i] = 0xFFFFFFFFu;

    for (uint32_t f = 0x100000u / PAGE_SIZE; f < total_frames; f++)
        frame_set_free(f);

    /* Reserve kernel image [_kernel_start, _kernel_end). */
    reserve_range((uint32_t)_kernel_start, (uint32_t)_kernel_end);

    /* Reserve multiboot info and modules. */
    reserve_range((uint32_t)mbi, (uint32_t)mbi + sizeof(*mbi));
    if ((mbi->flags & (1u << 3)) && mbi->mods_count > 0 && mbi->mods_addr != 0) {
        uint32_t mods_sz = mbi->mods_count * sizeof(struct multiboot_mod_list);
        reserve_range(mbi->mods_addr, mbi->mods_addr + mods_sz);
        const struct multiboot_mod_list *mods = (const struct multiboot_mod_list *)mbi->mods_addr;
        for (uint32_t i = 0; i < mbi->mods_count; i++)
            reserve_range(mods[i].mod_start, mods[i].mod_end);
    }
}

uint32_t pmm_alloc_frame(void) {
    uint32_t flags = cpu_save_flags_cli();
    for (uint32_t pass = 0; pass < 2; pass++) {
        uint32_t start = (pass == 0) ? alloc_hint : (0x100000u / PAGE_SIZE);
        uint32_t end   = (pass == 0) ? total_frames : alloc_hint;
        for (uint32_t f = start; f < end; f++) {
            if ((f & 31u) == 0 && bitmap[f >> 5] == 0xFFFFFFFFu) {
                f += 31u;
                continue;
            }
            if (!frame_is_used(f)) {
                frame_set_used(f);
                alloc_hint = f + 1u;
                cpu_restore_flags(flags);
                return f * PAGE_SIZE;
            }
        }
    }
    cpu_restore_flags(flags);
    return 0;
}

uint32_t pmm_alloc_zero_frame(void) {
    uint32_t p = pmm_alloc_frame();
    if (!p) return 0;
    void *va = paging_active ? PHYS_TO_VIRT(p) : (void *)p;
    k_memset(va, 0, PAGE_SIZE);
    return p;
}

void pmm_free_frame(uint32_t paddr) {
    if (paddr < 0x100000u || (paddr & (PAGE_SIZE - 1u)) != 0)
        return;
    uint32_t idx = paddr / PAGE_SIZE;
    if (idx >= total_frames) return;
    uint32_t flags = cpu_save_flags_cli();
    frame_set_free(idx);
    if (idx < alloc_hint) alloc_hint = idx;
    cpu_restore_flags(flags);
}

uint32_t pmm_total_frames(void) { return total_frames; }
uint32_t pmm_free_frames(void)  { return free_frames; }
uint32_t pmm_max_phys_addr(void) { return max_phys; }
