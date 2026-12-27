#ifndef EFOS_USER_H
#define EFOS_USER_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SYS_EXIT    1
#define SYS_WRITE   2
#define SYS_READ    3
#define SYS_OPEN    4
#define SYS_CLOSE   5
#define SYS_STAT    6
#define SYS_READDIR 7
#define SYS_BRK     8
#define SYS_SBRK    9
#define SYS_GETPID  10
#define SYS_SLEEP   11
#define SYS_TICKS   12
#define SYS_YIELD   13
#define SYS_SPAWN   14
#define SYS_WAIT    15
#define SYS_DLOPEN  16
#define SYS_DLSYM   17
#define SYS_DLCLOSE 18
#define SYS_PS      19
#define SYS_MKDIR   20
#define SYS_UNLINK  21
#define SYS_CHDIR   22
#define SYS_GETCWD  23
#define SYS_KILL    24

#define O_RDONLY 0x0000
#define O_WRONLY 0x0001
#define O_RDWR   0x0002
#define O_CREAT  0x0040
#define O_TRUNC  0x0200
#define O_APPEND 0x0400

#define VFS_FILE 1u
#define VFS_DIR  2u

struct ef_stat {
    uint32_t type;
    uint32_t size;
};

struct ef_dirent {
    char     name[64];
    uint32_t type;
    uint32_t size;
};

struct ef_task_info {
    int      pid;
    int      ppid;
    uint32_t state;
    char     name[32];
};

static inline int32_t _syscall0(uint32_t num) {
    int32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num) : "memory");
    return ret;
}

static inline int32_t _syscall1(uint32_t num, uint32_t a1) {
    int32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(a1) : "memory");
    return ret;
}

static inline int32_t _syscall2(uint32_t num, uint32_t a1, uint32_t a2) {
    int32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(a1), "c"(a2) : "memory");
    return ret;
}

static inline int32_t _syscall3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3) {
    int32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(a1), "c"(a2), "d"(a3) : "memory");
    return ret;
}

__attribute__((noreturn)) static inline void exit(int code) {
    _syscall1(SYS_EXIT, (uint32_t)code);
    for (;;) {}
}

static inline int write(int fd, const void *buf, size_t len) {
    return _syscall3(SYS_WRITE, (uint32_t)fd, (uint32_t)buf, (uint32_t)len);
}

static inline int read(int fd, void *buf, size_t len) {
    return _syscall3(SYS_READ, (uint32_t)fd, (uint32_t)buf, (uint32_t)len);
}

static inline int open(const char *path, int flags) {
    return _syscall2(SYS_OPEN, (uint32_t)path, (uint32_t)flags);
}

static inline int close(int fd) {
    return _syscall1(SYS_CLOSE, (uint32_t)fd);
}

static inline int stat(const char *path, struct ef_stat *st) {
    return _syscall2(SYS_STAT, (uint32_t)path, (uint32_t)st);
}

static inline int readdir(const char *path, uint32_t idx, struct ef_dirent *de) {
    return _syscall3(SYS_READDIR, (uint32_t)path, idx, (uint32_t)de);
}

static inline void *sbrk(int32_t delta) {
    return (void *)_syscall1(SYS_SBRK, (uint32_t)delta);
}

static inline int getpid(void) {
    return _syscall0(SYS_GETPID);
}

static inline void sleep_ms(uint32_t ms) {
    _syscall1(SYS_SLEEP, ms);
}

static inline uint32_t ticks(void) {
    return (uint32_t)_syscall0(SYS_TICKS);
}

static inline void yield(void) {
    _syscall0(SYS_YIELD);
}

static inline int spawn(const char *path, int argc, char **argv) {
    return _syscall3(SYS_SPAWN, (uint32_t)path, (uint32_t)argc, (uint32_t)argv);
}

static inline int waitpid(int pid, int *status) {
    return _syscall2(SYS_WAIT, (uint32_t)pid, (uint32_t)status);
}

static inline int dlopen(const char *path) {
    return _syscall1(SYS_DLOPEN, (uint32_t)path);
}

static inline void *dlsym(int handle, const char *name) {
    return (void *)(uint32_t)_syscall2(SYS_DLSYM, (uint32_t)handle, (uint32_t)name);
}

static inline int dlclose(int handle) {
    return _syscall1(SYS_DLCLOSE, (uint32_t)handle);
}

static inline int ps(struct ef_task_info *buf, int max_n) {
    return _syscall2(SYS_PS, (uint32_t)buf, (uint32_t)max_n);
}

static inline int mkdir(const char *path) {
    return _syscall1(SYS_MKDIR, (uint32_t)path);
}

static inline int unlink(const char *path) {
    return _syscall1(SYS_UNLINK, (uint32_t)path);
}

static inline int chdir(const char *path) {
    return _syscall1(SYS_CHDIR, (uint32_t)path);
}

static inline int getcwd(char *buf, size_t sz) {
    return _syscall2(SYS_GETCWD, (uint32_t)buf, (uint32_t)sz);
}

static inline int kill(int pid) {
    return _syscall1(SYS_KILL, (uint32_t)pid);
}

/* User libc helpers implemented in libef.c */
size_t strlen(const char *s);
int    strcmp(const char *a, const char *b);
char  *strcpy(char *dst, const char *src);
void  *memcpy(void *dst, const void *src, size_t n);
void  *memset(void *dst, int c, size_t n);
int    atoi(const char *s);
int    putchar(int c);
int    puts(const char *s);
int    printf(const char *fmt, ...);
void  *malloc(size_t size);
void   free(void *ptr);

#endif
