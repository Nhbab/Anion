#include <stddef.h>
#include <stdint.h>

typedef void (*init_fn_t)(void);

extern init_fn_t __preinit_array_start[];
extern init_fn_t __preinit_array_end[];
extern init_fn_t __init_array_start[];
extern init_fn_t __init_array_end[];
extern init_fn_t __fini_array_start[];
extern init_fn_t __fini_array_end[];

extern uintptr_t __libc[];
extern int __init_tp(void *p);
extern void _Exit(int status) __attribute__((noreturn));
extern int main(int argc, char **argv);

/* Minimal i386 musl TCB/TLS block; self-pointer sits at offset 0x0 for %gs:0x0
 * and keeps %gs:0x10 readable if set_thread_area is stubbed. */
static struct {
    void *self;
    void *dtv;
    void *prev;
    void *next;
    uintptr_t sysinfo;
    uintptr_t canary;
    uint8_t pad[64];
} __attribute__((aligned(16))) ef_tcb;

static void ef_init_tls(void) {
    ef_tcb.self = &ef_tcb;
    __init_tp(&ef_tcb);
}

void __ef_start_c(int argc, char **argv, size_t *auxv) {
    if (auxv) {
        __libc[2] = (uintptr_t)auxv; /* libc.auxv on i386 (0x4fd2e8 = 0x4fd2e0 + 8) */
    }

    ef_init_tls();

    for (init_fn_t *fn = __preinit_array_start; fn < __preinit_array_end; fn++) {
        if (*fn) (*fn)();
    }
    for (init_fn_t *fn = __init_array_start; fn < __init_array_end; fn++) {
        if (*fn) (*fn)();
    }

    int ret = main(argc, argv);

    for (init_fn_t *fn = __fini_array_end; fn > __fini_array_start; fn--) {
        if (fn[-1]) (fn[-1])();
    }

    _Exit(ret);
}
