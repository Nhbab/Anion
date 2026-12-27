#include "kernel.h"

#define KBD_DATA  0x60
#define COM1      0x3F8
#define BUF_SIZE  64

/* Scancode set 1, make codes only (US layout, unshifted). */
static const char scancode_map[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b', '\t',
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n', 0,
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\',
    'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' '
};

static volatile char     ring[BUF_SIZE];
static volatile uint32_t head, tail;
static bool shift_down;

static void push_char(char c) {
    uint32_t next = (head + 1) % BUF_SIZE;
    if (next == tail)
        return;                    /* full: drop */
    ring[head] = c;
    head = next;
}

static void keyboard_irq(struct regs *r) {
    (void)r;
    uint8_t sc = inb(KBD_DATA);

    if (sc == 0x2A || sc == 0x36) { shift_down = true;  return; }
    if (sc == 0xAA || sc == 0xB6) { shift_down = false; return; }
    if (sc & 0x80)                 return;     /* key release */

    char c = scancode_map[sc];
    if (!c) return;
    if (shift_down && c >= 'a' && c <= 'z')
        c = (char)(c - 32);
    push_char(c);
}

/* COM1 receive: lets `make test` or a serial terminal drive the shell. */
static void serial_irq(struct regs *r) {
    (void)r;
    while (inb(COM1 + 5) & 0x01) {
        uint8_t c = inb(COM1);
        if (c == '\r')      c = '\n';
        else if (c == 0x7F) c = '\b';
        push_char((char)c);
    }
}

void keyboard_init(void) {
    isr_register_handler(33, keyboard_irq);
    pic_clear_mask(1);

    isr_register_handler(36, serial_irq);   /* IRQ4 = COM1 */
    outb(COM1 + 1, 0x01);                   /* IER: received-data interrupt */
    pic_clear_mask(4);
}

int keyboard_getc(void) {
    while (head == tail)
        cpu_hlt();
    char c = ring[tail];
    tail = (tail + 1) % BUF_SIZE;
    return (unsigned char)c;
}
