#include "kernel.h"

#define HEAP_SIZE (256u * 1024u)

/* Static heap lives in .bss, so it starts zeroed. */
static uint8_t  heap[HEAP_SIZE] __attribute__((aligned(16)));
static size_t   heap_used;
static uint32_t total_kib;

void mem_init(uint32_t mem_upper_kib) {
    total_kib = mem_upper_kib;
}

void *kmalloc(size_t size) {
    size = (size + 15) & ~(size_t)15;
    if (size > HEAP_SIZE - heap_used)
        return NULL;
    void *p = &heap[heap_used];
    heap_used += size;
    return p;
}

void mem_report(void) {
    kprintf("  RAM above 1 MiB : %u KiB\n", total_kib);
    kprintf("  kernel heap     : %u / %u bytes used\n",
            (unsigned)heap_used, (unsigned)HEAP_SIZE);
}
