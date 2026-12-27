#include "kernel.h"

#define KHEAP_MAGIC 0xA110CA7Eu

typedef struct kheap_block {
    uint32_t magic;
    size_t   size;              /* payload size in bytes */
    bool     free;
    struct kheap_block *next;
    struct kheap_block *prev;
} __attribute__((aligned(16))) kheap_block_t;

static kheap_block_t *heap_head;
static kheap_block_t *heap_tail;
static uint32_t       heap_end_va;
static size_t         heap_mapped_bytes;
static size_t         heap_used_bytes;

static bool kheap_expand(size_t min_bytes) {
    size_t pages = (min_bytes + sizeof(kheap_block_t) + PAGE_SIZE - 1u) / PAGE_SIZE;
    if (pages < 16u) pages = 16u; /* grow in >= 64 KiB chunks */
    size_t add_bytes = pages * PAGE_SIZE;
    if (heap_mapped_bytes + add_bytes > KERNEL_HEAP_MAX_SIZE)
        return false;

    uint32_t start_va = heap_end_va;
    for (size_t i = 0; i < pages; i++) {
        uint32_t pa = pmm_alloc_zero_frame();
        if (!pa) return false;
        if (!vmm_map_page(vmm_kernel_pd(), heap_end_va, pa, PTE_PRESENT | PTE_WRITE)) {
            pmm_free_frame(pa);
            return false;
        }
        heap_end_va += PAGE_SIZE;
        heap_mapped_bytes += PAGE_SIZE;
    }

    kheap_block_t *blk = (kheap_block_t *)start_va;
    blk->magic = KHEAP_MAGIC;
    blk->size  = add_bytes - sizeof(kheap_block_t);
    blk->free  = true;
    blk->next  = NULL;
    blk->prev  = heap_tail;

    if (heap_tail) {
        heap_tail->next = blk;
        if (heap_tail->free) {
            heap_tail->size += sizeof(kheap_block_t) + blk->size;
            heap_tail->next = NULL;
            return true;
        }
    } else {
        heap_head = blk;
    }
    heap_tail = blk;
    return true;
}

void kheap_init(void) {
    heap_head = NULL;
    heap_tail = NULL;
    heap_end_va = KERNEL_HEAP_BASE;
    heap_mapped_bytes = 0;
    heap_used_bytes = 0;
    if (!kheap_expand(256u * 1024u))
        kpanic("kheap_init: failed to map initial heap");
}

void *kmalloc(size_t size) {
    if (size == 0) size = 16;
    size = (size + 15u) & ~(size_t)15u;

    uint32_t flags = cpu_save_flags_cli();
    for (int attempt = 0; attempt < 2; attempt++) {
        for (kheap_block_t *b = heap_head; b; b = b->next) {
            if (b->free && b->size >= size) {
                if (b->size >= size + sizeof(kheap_block_t) + 16u) {
                    kheap_block_t *split = (kheap_block_t *)((uint8_t *)(b + 1) + size);
                    split->magic = KHEAP_MAGIC;
                    split->size  = b->size - size - sizeof(kheap_block_t);
                    split->free  = true;
                    split->prev  = b;
                    split->next  = b->next;
                    if (b->next) b->next->prev = split;
                    else         heap_tail = split;
                    b->next = split;
                    b->size = size;
                }
                b->free = false;
                heap_used_bytes += b->size;
                cpu_restore_flags(flags);
                return (void *)(b + 1);
            }
        }
        if (!kheap_expand(size))
            break;
    }
    cpu_restore_flags(flags);
    return NULL;
}

void *kzalloc(size_t size) {
    void *p = kmalloc(size);
    if (p) k_memset(p, 0, size);
    return p;
}

void kfree(void *ptr) {
    if (!ptr) return;
    uint32_t flags = cpu_save_flags_cli();

    kheap_block_t *b = ((kheap_block_t *)ptr) - 1;
    if (b->magic != KHEAP_MAGIC || b->free) {
        cpu_restore_flags(flags);
        return;
    }

    b->free = true;
    heap_used_bytes -= b->size;

    if (b->next && b->next->free) {
        kheap_block_t *nxt = b->next;
        b->size += sizeof(kheap_block_t) + nxt->size;
        b->next = nxt->next;
        if (b->next) b->next->prev = b;
        else         heap_tail = b;
    }
    if (b->prev && b->prev->free) {
        kheap_block_t *prv = b->prev;
        prv->size += sizeof(kheap_block_t) + b->size;
        prv->next = b->next;
        if (prv->next) prv->next->prev = prv;
        else           heap_tail = prv;
    }
    cpu_restore_flags(flags);
}

void *krealloc(void *ptr, size_t new_size) {
    if (!ptr) return kmalloc(new_size);
    if (new_size == 0) {
        kfree(ptr);
        return NULL;
    }
    kheap_block_t *b = ((kheap_block_t *)ptr) - 1;
    if (b->size >= new_size)
        return ptr;
    void *np = kmalloc(new_size);
    if (!np) return NULL;
    k_memcpy(np, ptr, b->size);
    kfree(ptr);
    return np;
}

void mem_report(void) {
    uint32_t total = pmm_total_frames();
    uint32_t free_f = pmm_free_frames();
    uint32_t used_f = total - free_f;
    kprintf("  Physical RAM : %u MiB (%u / %u 4K frames used)\n",
            (unsigned)((total * PAGE_SIZE) / (1024u * 1024u)),
            (unsigned)used_f, (unsigned)total);
    kprintf("  Kernel heap  : %u / %u bytes used\n",
            (unsigned)heap_used_bytes, (unsigned)heap_mapped_bytes);
}
