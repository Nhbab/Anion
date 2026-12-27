#include "kernel.h"
#include "task.h"

#define PIT_CH0   0x40
#define PIT_CMD   0x43
#define PIT_BASE  1193182u

static volatile uint32_t ticks;

static void timer_irq(struct regs *r) {
    (void)r;
    ticks++;
}

void timer_init(uint32_t hz) {
    uint32_t divisor = PIT_BASE / hz;
    outb(PIT_CMD, 0x36);                       /* channel 0, lo/hi, mode 3 */
    outb(PIT_CH0, divisor & 0xFF);
    outb(PIT_CH0, (divisor >> 8) & 0xFF);

    isr_register_handler(32, timer_irq);
    pic_clear_mask(0);
}

uint32_t timer_ticks(void) {
    return ticks;
}

void timer_sleep_ticks(uint32_t n) {
    if (task_current()) {
        task_sleep_ms(n * 10u);
        return;
    }
    uint32_t target = ticks + n;
    while ((int32_t)(ticks - target) < 0) {
        cpu_sti();
        cpu_hlt();
    }
}
