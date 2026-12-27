#ifndef MEATY_KERNEL_H
#define MEATY_KERNEL_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KERNEL_NAME    "Meaty"
#define KERNEL_VERSION "0.2.0"

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002

/* ---------- port I/O and CPU helpers ---------- */

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static inline void io_wait(void)  { outb(0x80, 0); }
static inline void cpu_cli(void)  { __asm__ volatile ("cli"); }
static inline void cpu_sti(void)  { __asm__ volatile ("sti"); }
static inline void cpu_hlt(void)  { __asm__ volatile ("hlt"); }

/* ---------- multiboot ---------- */

struct multiboot_info {
    uint32_t flags;
    uint32_t mem_lower;   /* KiB below 1 MiB */
    uint32_t mem_upper;   /* KiB above 1 MiB */
} __attribute__((packed));

/* ---------- interrupt register frame (matches isr_common in interrupts.S) ---------- */

struct regs {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, useless_esp, ebx, edx, ecx, eax;   /* pusha order */
    uint32_t int_no, err_code;
    uint32_t eip, cs, eflags;
    uint32_t useresp, ss;                       /* only valid when cs.RPL == 3 */
} __attribute__((packed));

typedef void (*isr_handler_t)(struct regs *r);

/* ---------- console ---------- */

#define VGA_COLOR(fg, bg) ((uint8_t)(((bg) << 4) | (fg)))
enum {
    COLOR_BLACK, COLOR_BLUE, COLOR_GREEN, COLOR_CYAN,
    COLOR_RED, COLOR_MAGENTA, COLOR_BROWN, COLOR_LIGHT_GREY,
    COLOR_DARK_GREY, COLOR_LIGHT_BLUE, COLOR_LIGHT_GREEN, COLOR_LIGHT_CYAN,
    COLOR_LIGHT_RED, COLOR_PINK, COLOR_YELLOW, COLOR_WHITE
};

void console_init(void);
void console_putc(char c);
void console_puts(const char *s);
void console_clear(void);
void console_set_color(uint8_t color);

/* ---------- formatted output and panic ---------- */

int  kprintf(const char *fmt, ...);
int  kvprintf(const char *fmt, va_list ap);
__attribute__((noreturn)) void kpanic(const char *msg);

/* ---------- descriptor tables ---------- */

void gdt_init(void);
void idt_init(void);
void idt_set_gate(uint8_t vector, uint32_t handler, uint8_t flags);
void isr_register_handler(uint8_t vector, isr_handler_t handler);

/* ---------- paging ---------- */

void paging_init(uint32_t mib);   /* identity-map the first `mib` MiB with 4 MiB pages */

/* ---------- PIC / PIT / keyboard + COM1 input ---------- */

void pic_init(void);
void pic_clear_mask(uint8_t irq);
void pic_set_mask(uint8_t irq);
void pic_send_eoi(uint8_t irq);

void timer_init(uint32_t hz);
uint32_t timer_ticks(void);
void timer_sleep_ticks(uint32_t ticks);

void keyboard_init(void);
int  keyboard_getc(void);         /* blocks; reads PS/2 keyboard and COM1 input */

/* ---------- memory ---------- */

void  mem_init(uint32_t mem_upper_kib);
void *kmalloc(size_t size);       /* bump allocator, zeroed, no free yet */
void  mem_report(void);

/* ---------- syscalls (int 0x80) ---------- */

void syscall_init(void);

/* ---------- EF+ef_ program loader ---------- */

/* Loads a .ef image so that its vaddr USER_BASE lands at physical address load_phys. */
int ef_load(const uint8_t *image, uint32_t size, uint32_t load_phys, uint32_t *entry_out);
int ef_call(uint32_t entry);      /* enters ring 3 at entry; returns exit code (asm) */

/* ---------- user mode and processes ---------- */

#define USER_BASE   0x400000u     /* user window: one 4 MiB page, virtual == linked address */
#define USER_LIMIT  0x800000u

void     tss_set_esp0(uint32_t esp0);
void     paging_switch(uint32_t pd_phys);
uint32_t paging_kernel_cr3(void);
void     paging_build_user(uint32_t *pd, uint32_t phys_slot);
int      process_run(const uint8_t *img, uint32_t size, int *code_out);
void     process_leave(struct regs *r, int code);
void     user_fault(struct regs *r);
const char *exception_name(uint32_t n);

/* ---------- embedded root filesystem ---------- */

struct ramdisk_file {
    const char    *path;
    const uint8_t *data;
    uint32_t       size;
};
extern const struct ramdisk_file ramdisk_files[];
extern const uint32_t            ramdisk_count;
const struct ramdisk_file *ramdisk_lookup(const char *path);

/* ---------- freestanding libc subset ---------- */

void  *memcpy(void *dst, const void *src, size_t n);
void  *memset(void *dst, int c, size_t n);
int    memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int    strcmp(const char *a, const char *b);

/* ---------- shell ---------- */

void shell_run(void) __attribute__((noreturn));

#endif
