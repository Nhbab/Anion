#ifndef MEATY_KERNEL_H
#define MEATY_KERNEL_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KERNEL_NAME    "Anion OS"
#define KERNEL_VERSION "0.9.2"

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002

#define PAGE_SIZE  4096u
#define PAGE_MASK  0xFFFFF000u
#define PAGE_DOWN(x) ((uint32_t)(x) & PAGE_MASK)
#define PAGE_UP(x)   (((uint32_t)(x) + PAGE_SIZE - 1u) & PAGE_MASK)

/* Direct physical memory map window (supervisor-only) */
#define KERNEL_PHYS_MAP_BASE 0xC0000000u
#define KERNEL_HEAP_BASE     0xD0000000u
#define KERNEL_HEAP_MAX_SIZE (16u * 1024u * 1024u)

#define USER_SPACE_START     0x00400000u
#define USER_LIB_BASE        0x10000000u
#define USER_HEAP_BASE       0x20000000u
#define USER_STACK_TOP       0xC0000000u
#define USER_STACK_PAGES     16u /* 64 KiB user stack */

#define PHYS_TO_VIRT(p) ((void *)((uint32_t)(p) + KERNEL_PHYS_MAP_BASE))
#define VIRT_TO_PHYS(v) ((uint32_t)(v) - KERNEL_PHYS_MAP_BASE)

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

static inline uint32_t cpu_save_flags_cli(void) {
    uint32_t flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void cpu_restore_flags(uint32_t flags) {
    __asm__ volatile ("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}

static inline uint32_t read_cr2(void) {
    uint32_t val;
    __asm__ volatile ("mov %%cr2, %0" : "=r"(val));
    return val;
}

static inline uint32_t read_cr3(void) {
    uint32_t val;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(val));
    return val;
}

static inline void write_cr3(uint32_t val) {
    __asm__ volatile ("mov %0, %%cr3" : : "r"(val) : "memory");
}

static inline void invlpg(uint32_t vaddr) {
    __asm__ volatile ("invlpg (%0)" : : "r"(vaddr) : "memory");
}

/* ---------- multiboot ---------- */

struct multiboot_info {
    uint32_t flags;
    uint32_t mem_lower;   /* KiB below 1 MiB */
    uint32_t mem_upper;   /* KiB above 1 MiB */
    uint32_t boot_device;
    uint32_t cmdline;
    uint32_t mods_count;
    uint32_t mods_addr;
    uint32_t syms[4];
    uint32_t mmap_length;
    uint32_t mmap_addr;
} __attribute__((packed));

struct multiboot_mod_list {
    uint32_t mod_start;
    uint32_t mod_end;
    uint32_t cmdline;
    uint32_t pad;
} __attribute__((packed));

/* ---------- interrupt register frame (matches isr_common in interrupts.S) ---------- */

struct regs {
    uint32_t gs, fs, es, ds;                          /* pushed by isr_common */
    uint32_t edi, esi, ebp, useless_esp, ebx, edx, ecx, eax; /* pusha */
    uint32_t int_no, err_code;                        /* pushed by stubs */
    uint32_t eip, cs, eflags;                         /* pushed by CPU */
    uint32_t useresp, ss;                             /* pushed by CPU on CPL 3 -> 0 */
} __attribute__((packed));

typedef void (*isr_handler_t)(struct regs *r);

/* ---------- console (VGA text + COM1 serial) ---------- */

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

/* ---------- formatted output ---------- */

int kprintf(const char *fmt, ...);
int kvprintf(const char *fmt, va_list ap);

/* ---------- panic ---------- */

__attribute__((noreturn)) void kpanic(const char *msg);

/* ---------- descriptor tables & TSS ---------- */

#define GDT_KERNEL_CS 0x08
#define GDT_KERNEL_DS 0x10
#define GDT_USER_CS   0x1B
#define GDT_USER_DS   0x23
#define GDT_TSS_SEL   0x28
#define GDT_USER_TLS  0x33

void gdt_init(void);
void tss_set_kernel_stack(uint32_t esp0);
void gdt_set_tls(uint32_t base, uint32_t limit);
void idt_init(void);
void isr_register_handler(uint8_t vector, isr_handler_t handler);

/* ---------- PIC / PIT / keyboard / serial ---------- */

void pic_init(void);
void pic_clear_mask(uint8_t irq);
void pic_set_mask(uint8_t irq);
void pic_send_eoi(uint8_t irq);

void timer_init(uint32_t hz);
uint32_t timer_ticks(void);
void timer_sleep_ticks(uint32_t ticks);

void keyboard_init(void);
void keyboard_push_char(char c);
int  keyboard_getc(void);          /* blocks until a key is available */
bool keyboard_has_char(void);

/* ---------- physical memory, paging & kernel heap ---------- */

#define PTE_PRESENT 0x001u
#define PTE_WRITE   0x002u
#define PTE_USER    0x004u

void     pmm_init(const struct multiboot_info *mbi);
uint32_t pmm_alloc_frame(void);
uint32_t pmm_alloc_zero_frame(void);
void     pmm_free_frame(uint32_t paddr);
uint32_t pmm_total_frames(void);
uint32_t pmm_free_frames(void);
uint32_t pmm_max_phys_addr(void);

void     paging_init(uint32_t max_phys_addr);
uint32_t vmm_kernel_pd(void);
uint32_t vmm_create_user_pd(void);
uint32_t vmm_clone_user_pd(uint32_t src_pd_phys);
void     vmm_destroy_user_pd(uint32_t pd_phys);
bool     vmm_map_page(uint32_t pd_phys, uint32_t vaddr, uint32_t paddr, uint32_t flags);
void     vmm_unmap_page(uint32_t pd_phys, uint32_t vaddr, bool free_phys);
uint32_t vmm_get_phys(uint32_t pd_phys, uint32_t vaddr);
uint32_t vmm_get_pte(uint32_t pd_phys, uint32_t vaddr);
void     vmm_switch_pd(uint32_t pd_phys);
bool     vmm_copy_to_user(uint32_t pd_phys, uint32_t user_vaddr, const void *src, size_t len);
bool     vmm_zero_user(uint32_t pd_phys, uint32_t user_vaddr, size_t len);
bool     vmm_validate_user_buf(uint32_t pd_phys, uint32_t user_vaddr, size_t len, bool write);
bool     vmm_validate_user_str(uint32_t pd_phys, uint32_t user_vaddr, size_t max_len);

void  kheap_init(void);
void *kmalloc(size_t size);
void *kzalloc(size_t size);
void *krealloc(void *ptr, size_t new_size);
void  kfree(void *ptr);
void  mem_report(void);

/* ---------- minimal string/memory helpers ---------- */

size_t k_strlen(const char *s);
int    k_strcmp(const char *a, const char *b);
int    k_strncmp(const char *a, const char *b, size_t n);
char  *k_strcpy(char *dst, const char *src);
char  *k_strncpy(char *dst, const char *src, size_t n);
void  *k_memcpy(void *dst, const void *src, size_t n);
void  *k_memset(void *dst, int c, size_t n);
int    k_memcmp(const void *a, const void *b, size_t n);

/* ---------- syscalls & shell ---------- */

void syscall_init(void);
void shell_run(void) __attribute__((noreturn));

#endif
