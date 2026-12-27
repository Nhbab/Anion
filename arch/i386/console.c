#include "kernel.h"

#define VGA_ADDR   0xB8000
#define VGA_WIDTH  80
#define VGA_HEIGHT 25
#define COM1_PORT  0x3F8

static volatile uint16_t *const vga_buffer = (volatile uint16_t *)VGA_ADDR;
static size_t  cursor_row;
static size_t  cursor_col;
static uint8_t current_color;

static void serial_init(void) {
    outb(COM1_PORT + 1, 0x00); // Disable interrupts
    outb(COM1_PORT + 3, 0x80); // Enable DLAB
    outb(COM1_PORT + 0, 0x03); // 38400 baud (lo)
    outb(COM1_PORT + 1, 0x00); // (hi)
    outb(COM1_PORT + 3, 0x03); // 8 bits, no parity, 1 stop bit
    outb(COM1_PORT + 2, 0xC7); // Enable FIFO
    outb(COM1_PORT + 4, 0x0B); // IRQs enabled, RTS/DSR set
    outb(COM1_PORT + 1, 0x01); // Enable Received Data Available interrupt
}

static void serial_putc(char c) {
    if (c == '\n') {
        while ((inb(COM1_PORT + 5) & 0x20) == 0);
        outb(COM1_PORT, '\r');
    }
    while ((inb(COM1_PORT + 5) & 0x20) == 0);
    outb(COM1_PORT, (uint8_t)c);
}

static void update_hw_cursor(void) {
    uint16_t pos = (uint16_t)(cursor_row * VGA_WIDTH + cursor_col);
    outb(0x3D4, 0x0F);
    outb(0x3D5, (uint8_t)(pos & 0xFF));
    outb(0x3D4, 0x0E);
    outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

static void scroll(void) {
    uint16_t blank = ((uint16_t)current_color << 8) | ' ';
    for (size_t r = 1; r < VGA_HEIGHT; r++) {
        for (size_t c = 0; c < VGA_WIDTH; c++) {
            vga_buffer[(r - 1) * VGA_WIDTH + c] = vga_buffer[r * VGA_WIDTH + c];
        }
    }
    for (size_t c = 0; c < VGA_WIDTH; c++) {
        vga_buffer[(VGA_HEIGHT - 1) * VGA_WIDTH + c] = blank;
    }
    cursor_row = VGA_HEIGHT - 1;
}

void console_set_color(uint8_t color) {
    current_color = color;
}

void console_clear(void) {
    uint16_t blank = ((uint16_t)current_color << 8) | ' ';
    for (size_t i = 0; i < VGA_WIDTH * VGA_HEIGHT; i++) {
        vga_buffer[i] = blank;
    }
    cursor_row = 0;
    cursor_col = 0;
    update_hw_cursor();
}

void console_init(void) {
    serial_init();
    current_color = VGA_COLOR(COLOR_LIGHT_GREY, COLOR_BLACK);
    console_clear();
}

void console_putc(char c) {
    serial_putc(c);

    if (c == '\n') {
        cursor_col = 0;
        cursor_row++;
    } else if (c == '\r') {
        cursor_col = 0;
    } else if (c == '\b') {
        if (cursor_col > 0) {
            cursor_col--;
        } else if (cursor_row > 0) {
            cursor_row--;
            cursor_col = VGA_WIDTH - 1;
        }
    } else {
        vga_buffer[cursor_row * VGA_WIDTH + cursor_col] =
            ((uint16_t)current_color << 8) | (uint8_t)c;
        cursor_col++;
        if (cursor_col >= VGA_WIDTH) {
            cursor_col = 0;
            cursor_row++;
        }
    }

    if (cursor_row >= VGA_HEIGHT) {
        scroll();
    }
    update_hw_cursor();
}
