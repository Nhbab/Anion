#include "kernel.h"
#include "task.h"

#define KBD_DATA     0x60
#define KBD_STATUS   0x64
#define KBD_COMMAND  0x64
#define COM1_PORT    0x3F8
#define BUF_SIZE     256

static const char scancode_map[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b', '\t',
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n', 0,
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\',
    'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' '
};

static const char shift_map[128] = {
    0,   27,  '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b', '\t',
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n', 0,
    'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|',
    'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' '
};

static volatile char     ring[BUF_SIZE];
static volatile uint32_t head, tail;
static bool shift_down;
static bool ctrl_down;
static bool e0_prefix;
static bool com1_present;

static void ps2_wait_write(void) {
    int timeout = 100000;
    while ((inb(KBD_STATUS) & 0x02) && --timeout > 0)
        ;
}

static void ps2_wait_read(void) {
    int timeout = 100000;
    while (!(inb(KBD_STATUS) & 0x01) && --timeout > 0)
        ;
}

static void ps2_flush(void) {
    int timeout = 1024;
    while ((inb(KBD_STATUS) & 0x01) && --timeout > 0)
        (void)inb(KBD_DATA);
}

static void ps2_controller_init(void) {
    ps2_wait_write();
    outb(KBD_COMMAND, 0xAD);
    ps2_wait_write();
    outb(KBD_COMMAND, 0xA7);
    ps2_flush();

    ps2_wait_write();
    outb(KBD_COMMAND, 0x20);
    ps2_wait_read();
    uint8_t cfg = inb(KBD_DATA);

    cfg |= (1u << 0) | (1u << 6);
    cfg &= ~(1u << 4);

    ps2_wait_write();
    outb(KBD_COMMAND, 0x60);
    ps2_wait_write();
    outb(KBD_DATA, cfg);

    ps2_wait_write();
    outb(KBD_COMMAND, 0xAE);

    ps2_wait_write();
    outb(KBD_DATA, 0xF4);
    ps2_wait_read();
    (void)inb(KBD_DATA);
    ps2_flush();
}

void keyboard_push_char(char c) {
    uint32_t next = (head + 1u) % BUF_SIZE;
    if (next == tail)
        return;
    ring[head] = c;
    head = next;
}

static void keyboard_push_str(const char *s) {
    while (*s)
        keyboard_push_char(*s++);
}

static void keyboard_irq(struct regs *r) {
    (void)r;
    uint8_t sc = inb(KBD_DATA);

    if (sc == 0xE0) {
        e0_prefix = true;
        return;
    }

    if (e0_prefix) {
        e0_prefix = false;
        if (sc == 0x1D) { ctrl_down = true;  return; }
        if (sc == 0x9D) { ctrl_down = false; return; }
        if (sc & 0x80)  return;
        switch (sc) {
        case 0x48: keyboard_push_str("\x1b[A"); break; /* Up */
        case 0x50: keyboard_push_str("\x1b[B"); break; /* Down */
        case 0x4D: keyboard_push_str("\x1b[C"); break; /* Right */
        case 0x4B: keyboard_push_str("\x1b[D"); break; /* Left */
        case 0x47: keyboard_push_str("\x1b[H"); break; /* Home */
        case 0x4F: keyboard_push_str("\x1b[F"); break; /* End */
        case 0x49: keyboard_push_str("\x1b[5~"); break; /* PgUp */
        case 0x51: keyboard_push_str("\x1b[6~"); break; /* PgDn */
        case 0x53: keyboard_push_str("\x1b[3~"); break; /* Delete */
        default: break;
        }
        return;
    }

    if (sc == 0x2A || sc == 0x36) { shift_down = true;  return; }
    if (sc == 0xAA || sc == 0xB6) { shift_down = false; return; }
    if (sc == 0x1D)               { ctrl_down = true;   return; }
    if (sc == 0x9D)               { ctrl_down = false;  return; }
    if (sc & 0x80)                return;
    if (sc >= 128)                return;

    char c = shift_down ? shift_map[sc] : scancode_map[sc];
    if (!c) return;

    if (ctrl_down) {
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 1);
        else if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 1);
        else if (c == '[') c = 27;
        else if (c == '\\') c = 28;
        else if (c == ']') c = 29;
    }

    keyboard_push_char(c);
}

static void serial_rx_poll(void) {
    if (!com1_present)
        return;
    int limit = 64;
    while ((inb(COM1_PORT + 5) & 0x01) && --limit > 0) {
        char c = (char)inb(COM1_PORT);
        if (c == '\r') c = '\n';
        else if (c == 0x7F) c = '\b';
        keyboard_push_char(c);
    }
}

static void serial_irq(struct regs *r) {
    (void)r;
    serial_rx_poll();
}

void keyboard_init(void) {
    ps2_controller_init();
    isr_register_handler(33, keyboard_irq);
    pic_clear_mask(1);

    uint8_t lsr = inb(COM1_PORT + 5);
    if (lsr != 0xFF) {
        com1_present = true;
        isr_register_handler(36, serial_irq);
        pic_clear_mask(4);
    }
}

bool keyboard_has_char(void) {
    serial_rx_poll();
    return head != tail;
}

int keyboard_getc(void) {
    for (;;) {
        serial_rx_poll();
        if (head != tail) break;
        task_yield();
        cpu_sti();
        cpu_hlt();
    }
    uint32_t flags = cpu_save_flags_cli();
    char c = ring[tail];
    tail = (tail + 1u) % BUF_SIZE;
    cpu_restore_flags(flags);
    return (unsigned char)c;
}
