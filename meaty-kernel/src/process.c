#include "kernel.h"

#define USER_SLOTS   4
#define SLOT_BYTES   (4u * 1024u * 1024u)
#define SLOT0_PHYS   (8u * 1024u * 1024u)   /* physical RAM above the kernel's 4 MiB pages */

static uint32_t pd_pool[USER_SLOTS][1024] __attribute__((aligned(4096)));
static uint32_t next_slot;

extern void ef_resume(void);

/* Leave user mode for the kernel: rewrite the trap frame so the iret in
 * isr_common returns into ef_resume on the kernel stack, with kernel segments. */
void process_leave(struct regs *r, int code) {
    paging_switch(paging_kernel_cr3());
    r->cs = 0x08;
    r->ds = r->es = r->fs = r->gs = 0x10;
    r->eax = (uint32_t)code;
    r->eip = (uint32_t)(uintptr_t)ef_resume;
}

void user_fault(struct regs *r) {
    uint32_t cr2 = 0;
    if (r->int_no == 14)
        __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));

    kprintf("[ef] process killed: %s at eip 0x%x", exception_name(r->int_no), r->eip);
    if (r->int_no == 14)
        kprintf(" (address 0x%x)", cr2);
    kprintf("\n");
    process_leave(r, -1);
}

/* Returns 0 if the process ran (code_out holds its exit code), or a negative loader error. */
int process_run(const uint8_t *img, uint32_t size, int *code_out) {
    uint32_t slot = next_slot++ % USER_SLOTS;
    uint32_t phys = SLOT0_PHYS + slot * SLOT_BYTES;

    memset((void *)(uintptr_t)phys, 0, SLOT_BYTES);    /* fresh, zeroed address space */

    uint32_t entry = 0;
    int rc = ef_load(img, size, phys, &entry);
    if (rc != 0)
        return rc;

    paging_build_user(pd_pool[slot], phys);
    paging_switch((uint32_t)(uintptr_t)pd_pool[slot]);

    *code_out = ef_call(entry);

    paging_switch(paging_kernel_cr3());
    return 0;
}
