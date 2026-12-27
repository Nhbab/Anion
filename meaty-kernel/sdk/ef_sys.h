#ifndef EF_SYS_H
#define EF_SYS_H
/* Shared by the kernel and EF programs. Keep the numbers in sync with the ABI in syscall.c. */
#include <stdint.h>

enum {
    SYS_EXIT  = 0,   /* exit(code)            */
    SYS_WRITE = 1,   /* write(fd, buf, len)   fd 1 = stdout, 2 = stderr */
    SYS_READ  = 2,   /* read(fd, buf, max)    fd 0 = stdin, blocks until '\n' */
    SYS_TICKS = 3    /* ticks() -> 100 Hz    */
};

static inline int32_t ef_syscall3(uint32_t n, uint32_t b, uint32_t c, uint32_t d) {
    int32_t ret;
    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"(n), "b"(b), "c"(c), "d"(d)
                      : "memory");
    return ret;
}

static inline int32_t ef_write(int fd, const void *buf, uint32_t len) {
    return ef_syscall3(SYS_WRITE, (uint32_t)fd, (uint32_t)(uintptr_t)buf, len);
}

static inline int32_t ef_read(int fd, void *buf, uint32_t max) {
    return ef_syscall3(SYS_READ, (uint32_t)fd, (uint32_t)(uintptr_t)buf, max);
}

static inline uint32_t ef_ticks(void) {
    return (uint32_t)ef_syscall3(SYS_TICKS, 0, 0, 0);
}

static inline void ef_exit(int code) __attribute__((noreturn));
static inline void ef_exit(int code) {
    ef_syscall3(SYS_EXIT, (uint32_t)code, 0, 0);
    for (;;) ;
}

#endif
