#include "kernel.h"

#define VGA_W        80
#define VGA_H        25
#define COM1         0x3F8

static volatile uint16_t *const vga = (volatile uint16_t *)0xB8000;
static size_t row, col;
static uint8_t color = VGA_COLOR(COLOR_LIGHT_GREY, COLOR_BLACK);

static void serial_init(void) {
    outb(COM1 + 1, 0x00);   /* no interrupts        */
    outb(COM1 + 3, 0x80);   /* enable DLAB          */
    outb(COM1 + 0, 0x03);   /* divisor lo: 38400    */
    outb(COM1 + 1, 0x00);   /* divisor hi           */
    outb(COM1 + 3, 0x03);   /* 8 bits, no parity, 1 stop */
    outb(COM1 + 2, 0xC7);   /* enable FIFO          */
    outb(COM1 + 4, 0x0B);   /* RTS/DSR set          */
}

static void serial_write(char c) {
    while (!(inb(COM1 + 5) & 0x20))
        ;
    outb(COM1, (uint8_t)c);
}

static void update_cursor(void) {
    uint16_t pos = (uint16_t)(row * VGA_W + col);
    outb(0x3D4, 0x0F);
    outb(0x3D5, pos & 0xFF);
    outb(0x3D4, 0x0E);
    outb(0x3D5, (pos >> 8) & 0xFF);
}

static uint16_t cell(char c) {
    return (uint16_t)((color << 8) | (uint8_t)c);
}

static void scroll(void) {
    for (size_t y = 1; y < VGA_H; y++)
        for (size_t x = 0; x < VGA_W; x++)
            vga[(y - 1) * VGA_W + x] = vga[y * VGA_W + x];
    for (size_t x = 0; x < VGA_W; x++)
        vga[(VGA_H - 1) * VGA_W + x] = cell(' ');
    row = VGA_H - 1;
}

void console_set_color(uint8_t c) { color = c; }

void console_clear(void) {
    for (size_t i = 0; i < VGA_W * VGA_H; i++)
        vga[i] = cell(' ');
    row = col = 0;
    update_cursor();
}

void console_init(void) {
    serial_init();
    console_clear();
}

void console_putc(char c) {
    if (c == '\n')
        serial_write('\r');
    serial_write(c);

    switch (c) {
    case '\n':
        col = 0;
        row++;
        break;
    case '\r':
        col = 0;
        break;
    case '\b':
        if (col > 0) {
            col--;
            vga[row * VGA_W + col] = cell(' ');
        }
        break;
    case '\t':
        col = (col + 8) & ~(size_t)7;
        if (col >= VGA_W) { col = 0; row++; }
        break;
    default:
        vga[row * VGA_W + col] = cell(c);
        if (++col == VGA_W) { col = 0; row++; }
        break;
    }

    if (row >= VGA_H)
        scroll();
    update_cursor();
}
