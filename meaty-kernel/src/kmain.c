#include "kernel.h"

static void boot_step(const char *what) {
    console_set_color(VGA_COLOR(COLOR_LIGHT_GREEN, COLOR_BLACK));
    kprintf("[ ok ] ");
    console_set_color(VGA_COLOR(COLOR_LIGHT_GREY, COLOR_BLACK));
    kprintf("%s\n", what);
}

static void banner(void) {
    console_set_color(VGA_COLOR(COLOR_LIGHT_CYAN, COLOR_BLACK));
    kprintf("  __  __  ___    _  _____ __   __\n");
    kprintf(" |  \\/  |/ _ \\  /_\\|_   _|\\ \\ / /\n");
    kprintf(" | |\\/| | |_| |/ _ \\ | |   \\ V / \n");
    kprintf(" |_|  |_|\\___//_/ \\_\\|_|    |_|  \n");
    console_set_color(VGA_COLOR(COLOR_WHITE, COLOR_BLACK));
    kprintf("  %s kernel v%s\n\n", KERNEL_NAME, KERNEL_VERSION);
    console_set_color(VGA_COLOR(COLOR_LIGHT_GREY, COLOR_BLACK));
}

void kmain(uint32_t magic, uint32_t mbi_addr) {
    console_init();
    banner();

    if (magic != MULTIBOOT_BOOTLOADER_MAGIC)
        kpanic("not loaded by a multiboot-compliant bootloader");

    const struct multiboot_info *mbi = (const struct multiboot_info *)(uintptr_t)mbi_addr;

    gdt_init();          boot_step("global descriptor table loaded");
    idt_init();          boot_step("interrupt descriptor table loaded");
    paging_init(64);     boot_step("paging enabled (identity map, 64 MiB)");
    pic_init();          boot_step("PIC remapped to vectors 32-47");
    timer_init(100);     boot_step("PIT programmed at 100 Hz");
    keyboard_init();     boot_step("keyboard + COM1 input online");
    mem_init(mbi->mem_upper);
    boot_step("memory manager initialised");
    syscall_init();      boot_step("syscall gate int 0x80 installed");

    cpu_sti();
    boot_step("interrupts enabled");

    shell_run();
}
