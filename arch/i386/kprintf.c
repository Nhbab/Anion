#include "kernel.h"

static int put_unsigned(uint32_t v, unsigned base, bool upper, int width, char pad, bool left) {
    static const char lo[] = "0123456789abcdef";
    static const char hi[] = "0123456789ABCDEF";
    const char *digits = upper ? hi : lo;
    char buf[32];
    int len = 0;

    do {
        buf[len++] = digits[v % base];
        v /= base;
    } while (v);

    int n = 0;
    if (!left) {
        for (int i = len; i < width; i++) { console_putc(pad); n++; }
    }
    int orig_len = len;
    while (len) { console_putc(buf[--len]); n++; }
    if (left) {
        for (int i = orig_len; i < width; i++) { console_putc(' '); n++; }
    }
    return n;
}

int kvprintf(const char *fmt, va_list ap) {
    int total = 0;

    while (*fmt) {
        if (*fmt != '%') {
            console_putc(*fmt++);
            total++;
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
            console_putc((char)va_arg(ap, int));
            total++;
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int slen = (int)k_strlen(s);
            if (!left) {
                for (int i = slen; i < width; i++) { console_putc(' '); total++; }
            }
            while (*s) { console_putc(*s++); total++; }
            if (left) {
                for (int i = slen; i < width; i++) { console_putc(' '); total++; }
            }
            break;
        }
        case 'd':
        case 'i': {
            int v = va_arg(ap, int);
            uint32_t u = (uint32_t)v;
            if (v < 0) { console_putc('-'); total++; u = 0u - u; if (width > 0) width--; }
            total += put_unsigned(u, 10, false, width, pad, left);
            break;
        }
        case 'u':
            total += put_unsigned(va_arg(ap, unsigned int), 10, false, width, pad, left);
            break;
        case 'x':
            total += put_unsigned(va_arg(ap, unsigned int), 16, false, width, pad, left);
            break;
        case 'X':
            total += put_unsigned(va_arg(ap, unsigned int), 16, true, width, pad, left);
            break;
        case 'p':
            console_puts("0x");
            total += 2 + put_unsigned(va_arg(ap, unsigned int), 16, false, 8, '0', false);
            break;
        case '%':
            console_putc('%');
            total++;
            break;
        default:
            console_putc('%');
            console_putc(*fmt);
            total += 2;
            break;
        }
        fmt++;
    }
    return total;
}

int kprintf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = kvprintf(fmt, ap);
    va_end(ap);
    return n;
}

void console_puts(const char *s) {
    while (*s) console_putc(*s++);
}

__attribute__((noreturn)) void kpanic(const char *msg) {
    cpu_cli();
    console_set_color(VGA_COLOR(COLOR_WHITE, COLOR_RED));
    kprintf("\n*** KERNEL PANIC: %s\n", msg);
    kprintf("System halted. Please power-cycle or reboot.\n");
    for (;;) cpu_hlt();
}
