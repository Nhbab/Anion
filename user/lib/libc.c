#include "efos.h"
#include "errno.h"
#include "ctype.h"
#include "string.h"
#include "stdlib.h"
#include "stdio.h"

int errno = 0;

/* ---------- string.h ---------- */

size_t strnlen(const char *s, size_t maxlen) {
    size_t n = 0;
    while (n < maxlen && s[n]) n++;
    return n;
}

int strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || !a[i])
            return (unsigned char)a[i] - (unsigned char)b[i];
    }
    return 0;
}

int strcasecmp(const char *a, const char *b) {
    while (*a && (tolower((unsigned char)*a) == tolower((unsigned char)*b))) {
        a++; b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

int strncasecmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int ca = tolower((unsigned char)a[i]);
        int cb = tolower((unsigned char)b[i]);
        if (ca != cb || !a[i]) return ca - cb;
    }
    return 0;
}

char *strncpy(char *dst, const char *src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i]; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = '\0';
    return dst;
}

char *strcat(char *dst, const char *src) {
    char *d = dst + strlen(dst);
    while ((*d++ = *src++));
    return dst;
}

char *strncat(char *dst, const char *src, size_t n) {
    char *d = dst + strlen(dst);
    size_t i = 0;
    while (i < n && src[i]) *d++ = src[i++];
    *d = '\0';
    return dst;
}

char *strchr(const char *s, int c) {
    while (*s) {
        if (*s == (char)c) return (char *)s;
        s++;
    }
    return (c == 0) ? (char *)s : NULL;
}

char *strrchr(const char *s, int c) {
    const char *last = NULL;
    while (*s) {
        if (*s == (char)c) last = s;
        s++;
    }
    return (c == 0) ? (char *)s : (char *)last;
}

char *strstr(const char *haystack, const char *needle) {
    if (!*needle) return (char *)haystack;
    size_t nlen = strlen(needle);
    for (; *haystack; haystack++) {
        if (*haystack == *needle && strncmp(haystack, needle, nlen) == 0)
            return (char *)haystack;
    }
    return NULL;
}

char *strdup(const char *s) {
    if (!s) return NULL;
    size_t len = strlen(s) + 1u;
    char *p = (char *)malloc(len);
    if (p) memcpy(p, s, len);
    return p;
}

static char *strtok_save;

char *strtok(char *str, const char *delim) {
    if (str) strtok_save = str;
    if (!strtok_save) return NULL;
    while (*strtok_save && strchr(delim, *strtok_save))
        strtok_save++;
    if (!*strtok_save) {
        strtok_save = NULL;
        return NULL;
    }
    char *tok = strtok_save;
    while (*strtok_save && !strchr(delim, *strtok_save))
        strtok_save++;
    if (*strtok_save) {
        *strtok_save++ = '\0';
    } else {
        strtok_save = NULL;
    }
    return tok;
}

void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d < s) {
        for (size_t i = 0; i < n; i++) d[i] = s[i];
    } else if (d > s) {
        for (size_t i = n; i > 0; i--) d[i - 1] = s[i - 1];
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    for (size_t i = 0; i < n; i++) {
        if (pa[i] != pb[i]) return (int)pa[i] - (int)pb[i];
    }
    return 0;
}

/* ---------- stdlib.h ---------- */

void *calloc(size_t nmemb, size_t size) {
    size_t total = nmemb * size;
    void *p = malloc(total);
    if (p) memset(p, 0, total);
    return p;
}

void *realloc(void *ptr, size_t size) {
    if (!ptr) return malloc(size);
    if (size == 0) { free(ptr); return NULL; }
    void *np = malloc(size);
    if (!np) return NULL;
    /* Copy up to size bytes (safe for bump/sbrk blocks in user space) */
    memcpy(np, ptr, size);
    free(ptr);
    return np;
}

long atol(const char *s) {
    return (long)atoi(s);
}

unsigned long strtoul(const char *nptr, char **endptr, int base) {
    const char *s = nptr;
    while (isspace((unsigned char)*s)) s++;
    if (*s == '+') s++;
    if (base == 0) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        else if (s[0] == '0') { base = 8; s++; }
        else base = 10;
    } else if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    unsigned long val = 0;
    while (*s) {
        int d = -1;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'z') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z') d = *s - 'A' + 10;
        if (d < 0 || d >= base) break;
        val = val * (unsigned long)base + (unsigned long)d;
        s++;
    }
    if (endptr) *endptr = (char *)s;
    return val;
}

long strtol(const char *nptr, char **endptr, int base) {
    const char *s = nptr;
    while (isspace((unsigned char)*s)) s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    unsigned long u = strtoul(s, endptr, base);
    return neg ? -(long)u : (long)u;
}

#define MAX_ENV_VARS 64
static char *env_keys[MAX_ENV_VARS];
static char *env_vals[MAX_ENV_VARS];

char *getenv(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < MAX_ENV_VARS; i++) {
        if (env_keys[i] && strcmp(env_keys[i], name) == 0)
            return env_vals[i];
    }
    return NULL;
}

int setenv(const char *name, const char *value, int overwrite) {
    if (!name || !*name || !value) return -1;
    for (int i = 0; i < MAX_ENV_VARS; i++) {
        if (env_keys[i] && strcmp(env_keys[i], name) == 0) {
            if (!overwrite) return 0;
            free(env_vals[i]);
            env_vals[i] = strdup(value);
            return env_vals[i] ? 0 : -1;
        }
    }
    for (int i = 0; i < MAX_ENV_VARS; i++) {
        if (!env_keys[i]) {
            env_keys[i] = strdup(name);
            env_vals[i] = strdup(value);
            return (env_keys[i] && env_vals[i]) ? 0 : -1;
        }
    }
    return -1;
}

int unsetenv(const char *name) {
    if (!name) return -1;
    for (int i = 0; i < MAX_ENV_VARS; i++) {
        if (env_keys[i] && strcmp(env_keys[i], name) == 0) {
            free(env_keys[i]);
            free(env_vals[i]);
            env_keys[i] = NULL;
            env_vals[i] = NULL;
            return 0;
        }
    }
    return 0;
}

__attribute__((noreturn)) void abort(void) {
    printf("Aborted\n");
    exit(134);
}

/* ---------- stdio.h ---------- */

static FILE _stdin_f  = { 0, 0, 0, O_RDONLY };
static FILE _stdout_f = { 1, 0, 0, O_WRONLY };
static FILE _stderr_f = { 2, 0, 0, O_WRONLY };

FILE *stdin  = &_stdin_f;
FILE *stdout = &_stdout_f;
FILE *stderr = &_stderr_f;

FILE *fopen(const char *path, const char *mode) {
    if (!path || !mode) return NULL;
    int flags = O_RDONLY;
    if (mode[0] == 'r') {
        flags = (mode[1] == '+') ? O_RDWR : O_RDONLY;
    } else if (mode[0] == 'w') {
        flags = O_CREAT | O_TRUNC | ((mode[1] == '+') ? O_RDWR : O_WRONLY);
    } else if (mode[0] == 'a') {
        flags = O_CREAT | O_APPEND | ((mode[1] == '+') ? O_RDWR : O_WRONLY);
    } else {
        errno = EINVAL;
        return NULL;
    }
    int fd = open(path, flags);
    if (fd < 0) { errno = ENOENT; return NULL; }
    FILE *f = (FILE *)malloc(sizeof(FILE));
    if (!f) { close(fd); errno = ENOMEM; return NULL; }
    f->fd = fd;
    f->eof = 0;
    f->err = 0;
    f->flags = flags;
    return f;
}

int fclose(FILE *stream) {
    if (!stream) return EOF;
    if (stream->fd >= 3) {
        close(stream->fd);
        free(stream);
    }
    return 0;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream) {
    if (!stream || !ptr || size == 0 || nmemb == 0) return 0;
    size_t total = size * nmemb;
    int n = read(stream->fd, ptr, total);
    if (n < 0) { stream->err = 1; return 0; }
    if (n == 0) { stream->eof = 1; return 0; }
    return (size_t)n / size;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream) {
    if (!stream || !ptr || size == 0 || nmemb == 0) return 0;
    size_t total = size * nmemb;
    int n = write(stream->fd, ptr, total);
    if (n < 0) { stream->err = 1; return 0; }
    return (size_t)n / size;
}

int fgetc(FILE *stream) {
    unsigned char c = 0;
    int n = read(stream->fd, &c, 1);
    if (n <= 0) {
        if (n == 0) stream->eof = 1;
        else        stream->err = 1;
        return EOF;
    }
    return (int)c;
}

int getchar(void) {
    return fgetc(stdin);
}

char *fgets(char *s, int size, FILE *stream) {
    if (!s || size <= 0 || !stream) return NULL;
    int i = 0;
    while (i < size - 1) {
        int c = fgetc(stream);
        if (c == EOF) {
            if (i == 0) return NULL;
            break;
        }
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    s[i] = '\0';
    return s;
}

int fputc(int c, FILE *stream) {
    unsigned char ch = (unsigned char)c;
    if (write(stream->fd, &ch, 1) != 1) {
        stream->err = 1;
        return EOF;
    }
    return ch;
}

int fputs(const char *s, FILE *stream) {
    size_t len = strlen(s);
    if ((size_t)write(stream->fd, s, len) != len) {
        stream->err = 1;
        return EOF;
    }
    return 0;
}

int fflush(FILE *stream) { (void)stream; return 0; }
int feof(FILE *stream)   { return stream ? stream->eof : 0; }
int ferror(FILE *stream) { return stream ? stream->err : 0; }

void perror(const char *s) {
    if (s && *s) fprintf(stderr, "%s: error %d\n", s, errno);
    else         fprintf(stderr, "error %d\n", errno);
}

static void buf_putc(char *buf, size_t size, size_t *pos, char c) {
    if (*pos + 1u < size) buf[*pos] = c;
    (*pos)++;
}

static void buf_uint(char *buf, size_t size, size_t *pos, uint32_t v, unsigned base,
                     bool upper, int width, char pad, bool left) {
    static const char lo[] = "0123456789abcdef";
    static const char hi[] = "0123456789ABCDEF";
    const char *dig = upper ? hi : lo;
    char tmp[32];
    int len = 0;
    do { tmp[len++] = dig[v % base]; v /= base; } while (v);
    int orig = len;
    if (!left) {
        for (int i = orig; i < width; i++) buf_putc(buf, size, pos, pad);
    }
    while (len) buf_putc(buf, size, pos, tmp[--len]);
    if (left) {
        for (int i = orig; i < width; i++) buf_putc(buf, size, pos, ' ');
    }
}

int vsnprintf(char *str, size_t size, const char *fmt, va_list ap) {
    size_t pos = 0;
    while (*fmt) {
        if (*fmt != '%') {
            buf_putc(str, size, &pos, *fmt++);
            continue;
        }
        fmt++;
        bool left = false;
        char pad = ' ';
        int width = 0;
        while (*fmt == '-' || *fmt == '0') {
            if (*fmt == '-') left = true;
            else if (*fmt == '0' && !left) pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        if (!*fmt) break;

        switch (*fmt) {
        case 'c':
            buf_putc(str, size, &pos, (char)va_arg(ap, int));
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int slen = (int)strlen(s);
            if (!left) for (int i = slen; i < width; i++) buf_putc(str, size, &pos, ' ');
            while (*s) buf_putc(str, size, &pos, *s++);
            if (left)  for (int i = slen; i < width; i++) buf_putc(str, size, &pos, ' ');
            break;
        }
        case 'd':
        case 'i': {
            int v = va_arg(ap, int);
            uint32_t u = (uint32_t)v;
            if (v < 0) { buf_putc(str, size, &pos, '-'); u = 0u - u; if (width > 0) width--; }
            buf_uint(str, size, &pos, u, 10, false, width, pad, left);
            break;
        }
        case 'u':
            buf_uint(str, size, &pos, va_arg(ap, unsigned int), 10, false, width, pad, left);
            break;
        case 'x':
            buf_uint(str, size, &pos, va_arg(ap, unsigned int), 16, false, width, pad, left);
            break;
        case 'X':
            buf_uint(str, size, &pos, va_arg(ap, unsigned int), 16, true, width, pad, left);
            break;
        case 'p':
            buf_putc(str, size, &pos, '0');
            buf_putc(str, size, &pos, 'x');
            buf_uint(str, size, &pos, va_arg(ap, unsigned int), 16, false, 8, '0', false);
            break;
        case '%':
            buf_putc(str, size, &pos, '%');
            break;
        default:
            buf_putc(str, size, &pos, '%');
            buf_putc(str, size, &pos, *fmt);
            break;
        }
        fmt++;
    }
    if (size > 0)
        str[(pos < size) ? pos : (size - 1u)] = '\0';
    return (int)pos;
}

int snprintf(char *str, size_t size, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(str, size, fmt, ap);
    va_end(ap);
    return n;
}

int sprintf(char *str, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(str, (size_t)0x7FFFFFFF, fmt, ap);
    va_end(ap);
    return n;
}

int fprintf(FILE *stream, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        size_t w = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1u;
        write(stream->fd, buf, w);
    }
    return n;
}

/* ---------- unistd.h ---------- */

unsigned int sleep(unsigned int seconds) {
    sleep_ms(seconds * 1000u);
    return 0;
}

int usleep(uint32_t usec) {
    sleep_ms((usec + 999u) / 1000u);
    return 0;
}

int isatty(int fd) {
    return (fd >= 0 && fd <= 2) ? 1 : 0;
}
