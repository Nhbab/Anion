#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef vsscanf
#undef vfscanf
extern int vsscanf(const char *s, const char *fmt, va_list ap);
extern int vfscanf(FILE *f, const char *fmt, va_list ap);
#include <unistd.h>

/* --- glibc _chk, LFS & C23 shims for musl-i386 --- */
void *__memcpy_chk(void *d, const void *s, size_t n, size_t dn) { (void)dn; return memcpy(d, s, n); }
void *__memmove_chk(void *d, const void *s, size_t n, size_t dn) { (void)dn; return memmove(d, s, n); }
void *__memset_chk(void *d, int c, size_t n, size_t dn) { (void)dn; return memset(d, c, n); }
char *__strncpy_chk(char *d, const char *s, size_t n, size_t dn) { (void)dn; return strncpy(d, s, n); }
size_t __strlcpy_chk(char *d, const char *s, size_t n, size_t dn) {
    (void)dn;
    size_t i = 0;
    if (n) {
        while (i + 1 < n && s[i]) { d[i] = s[i]; i++; }
        d[i] = '\0';
    }
    while (s[i]) i++;
    return i;
}
int __snprintf_chk(char *s, size_t n, int flag, size_t slen, const char *fmt, ...) {
    (void)flag; (void)slen;
    va_list ap; va_start(ap, fmt);
    int r = vsnprintf(s, n, fmt, ap);
    va_end(ap);
    return r;
}
int __vsnprintf_chk(char *s, size_t n, int flag, size_t slen, const char *fmt, va_list ap) {
    (void)flag; (void)slen;
    return vsnprintf(s, n, fmt, ap);
}
int __fprintf_chk(FILE *f, int flag, const char *fmt, ...) {
    (void)flag;
    va_list ap; va_start(ap, fmt);
    int r = vfprintf(f, fmt, ap);
    va_end(ap);
    return r;
}
int __vfprintf_chk(FILE *f, int flag, const char *fmt, va_list ap) {
    (void)flag;
    return vfprintf(f, fmt, ap);
}
void __explicit_bzero_chk(void *s, size_t n, size_t dn) {
    (void)dn;
    volatile unsigned char *p = (volatile unsigned char *)s;
    while (n--) *p++ = 0;
}
void __longjmp_chk(jmp_buf env, int val) {
    longjmp(env, val);
}
FILE *fopen64(const char *path, const char *mode) {
    return fopen(path, mode);
}
off_t lseek64(int fd, off_t offset, int whence) {
    return lseek(fd, offset, whence);
}
long __isoc23_strtol(const char *nptr, char **endptr, int base) { return strtol(nptr, endptr, base); }
int __isoc23_sscanf(const char *s, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int r = vsscanf(s, fmt, ap);
    va_end(ap);
    return r;
}
int __isoc23_fscanf(FILE *f, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int r = vfscanf(f, fmt, ap);
    va_end(ap);
    return r;
}

/* --- Xdmcp RNG shim --- */
void arc4random_buf(void *buf, size_t n) {
    unsigned char *p = (unsigned char *)buf;
    static uint32_t state = 0x9e3779b9u;
    for (size_t i = 0; i < n; i++) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        p[i] = (unsigned char)(state & 0xffu);
    }
}

/* --- Minimal EVP SHA1 stubs (bring-up only) --- */
void *EVP_MD_fetch(void *ctx, const char *name, const char *props) { (void)ctx; (void)name; (void)props; return (void *)1; }
void *EVP_MD_CTX_new(void) { return calloc(1, 8); }
void EVP_MD_CTX_free(void *ctx) { free(ctx); }
int EVP_DigestInit_ex2(void *ctx, const void *type, void *params) { (void)ctx; (void)type; (void)params; return 1; }
int EVP_DigestUpdate(void *ctx, const void *d, size_t cnt) { (void)ctx; (void)d; (void)cnt; return 1; }
int EVP_DigestFinal_ex(void *ctx, unsigned char *md, unsigned int *s) {
    (void)ctx;
    if (md) memset(md, 0, 20);
    if (s) *s = 20;
    return 1;
}

/* --- Optional FreeType decoder stubs (bring-up only) --- */
#define STUB_FN(name) int name(void) { return -1; }
STUB_FN(BrotliDecoderDecompress)
STUB_FN(png_create_read_struct) STUB_FN(png_create_info_struct) STUB_FN(png_set_longjmp_fn)
STUB_FN(png_destroy_read_struct) STUB_FN(png_set_read_fn) STUB_FN(png_read_info)
STUB_FN(png_get_IHDR) STUB_FN(png_set_expand_gray_1_2_4_to_8) STUB_FN(png_get_valid)
STUB_FN(png_set_interlace_handling) STUB_FN(png_set_filler) STUB_FN(png_read_update_info)
STUB_FN(png_set_read_user_transform_fn) STUB_FN(png_read_image) STUB_FN(png_read_end)
STUB_FN(png_set_tRNS_to_alpha) STUB_FN(png_set_gray_to_rgb) STUB_FN(png_set_packing)
STUB_FN(png_set_strip_16) STUB_FN(png_set_palette_to_rgb) STUB_FN(png_get_error_ptr)
STUB_FN(png_get_io_ptr) STUB_FN(png_error)
