#include "kernel.h"

#define PIC1_CMD   0x20
#define PIC1_DATA  0x21
#define PIC2_CMD   0xA0
#define PIC2_DATA  0xA1
#define PIC_EOI    0x20

static uint8_t mask_lo = 0xFF;  /* IRQ 0-7  */
static uint8_t mask_hi = 0xFF;  /* IRQ 8-15 */

static void write_mask(void) {
    outb(PIC1_DATA, mask_lo);
    outb(PIC2_DATA, mask_hi);
}

/* Remap IRQs 0-15 to vectors 32-47 so they do not collide with CPU exceptions. */
void pic_init(void) {
    outb(PIC1_CMD, 0x11); io_wait();     /* ICW1: init + ICW4 */
    outb(PIC2_CMD, 0x11); io_wait();
    outb(PIC1_DATA, 0x20); io_wait();    /* ICW2: vector offset master */
    outb(PIC2_DATA, 0x28); io_wait();    /* ICW2: vector offset slave  */
    outb(PIC1_DATA, 0x04); io_wait();    /* ICW3: slave on IRQ2        */
    outb(PIC2_DATA, 0x02); io_wait();    /* ICW3: cascade identity     */
    outb(PIC1_DATA, 0x01); io_wait();    /* ICW4: 8086 mode            */
    outb(PIC2_DATA, 0x01); io_wait();

    write_mask();                        /* everything masked until enabled */
}

void pic_clear_mask(uint8_t irq) {
    if (irq < 8) mask_lo &= (uint8_t)~(1u << irq);
    else         mask_hi &= (uint8_t)~(1u << (irq - 8));
    write_mask();
}

void pic_set_mask(uint8_t irq) {
    if (irq < 8) mask_lo |= (uint8_t)(1u << irq);
    else         mask_hi |= (uint8_t)(1u << (irq - 8));
    write_mask();
}

void pic_send_eoi(uint8_t irq) {
    if (irq >= 8)
        outb(PIC2_CMD, PIC_EOI);
    outb(PIC1_CMD, PIC_EOI);
}
