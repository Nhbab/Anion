#include "kernel.h"

static int put_unsigned(uint32_t v, unsigned base, bool upper, int width, char pad) {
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
    for (int i = len; i < width; i++) { console_putc(pad); n++; }
    while (len) { console_putc(buf[--len]); n++; }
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

        char pad = ' ';
        int width = 0;
        if (*fmt == '0') { pad = '0'; fmt++; }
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
            while (*s) { console_putc(*s++); total++; }
            break;
        }
        case 'd':
        case 'i': {
            int v = va_arg(ap, int);
            uint32_t u = (uint32_t)v;
            if (v < 0) { console_putc('-'); total++; u = 0u - u; }
            total += put_unsigned(u, 10, false, width, pad);
            break;
        }
        case 'u':
            total += put_unsigned(va_arg(ap, unsigned int), 10, false, width, pad);
            break;
        case 'x':
            total += put_unsigned(va_arg(ap, unsigned int), 16, false, width, pad);
            break;
        case 'X':
            total += put_unsigned(va_arg(ap, unsigned int), 16, true, width, pad);
            break;
        case 'p':
            console_puts("0x");
            total += 2 + put_unsigned(va_arg(ap, unsigned int), 16, false, 8, '0');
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
