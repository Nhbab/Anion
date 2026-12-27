#include "devfs.h"
#include "ext2.h"
#include "kernel.h"
#include "vfs.h"
#include "task.h"

static void boot_step(const char *what) {
    console_set_color(VGA_COLOR(COLOR_LIGHT_GREEN, COLOR_BLACK));
    kprintf("[ ok ] ");
    console_set_color(VGA_COLOR(COLOR_LIGHT_GREY, COLOR_BLACK));
    kprintf("%s\n", what);
}

static void banner(void) {
    console_set_color(VGA_COLOR(COLOR_LIGHT_CYAN, COLOR_BLACK));
    kprintf("     _          _             ___  ____  \n");
    kprintf("    / \\   _ __ (_) ___  _ __ / _ \\/ ___| \n");
    kprintf("   / _ \\ | '_ \\| |/ _ \\| '_ \\ | | \\___ \\ \n");
    kprintf("  / ___ \\| | | | | (_) | | | | |_| |__) |\n");
    kprintf(" /_/   \\_\\_| |_|_|\\___/|_| |_|\\___/____/ \n");
    console_set_color(VGA_COLOR(COLOR_WHITE, COLOR_BLACK));
    kprintf("  %s OS v%s (EF+ef_ .ef / .efl)\n\n", KERNEL_NAME, KERNEL_VERSION);
    console_set_color(VGA_COLOR(COLOR_LIGHT_GREY, COLOR_BLACK));
}

void kmain(uint32_t magic, uint32_t mbi_addr) {
    console_init();
    banner();

    if (magic != MULTIBOOT_BOOTLOADER_MAGIC)
        kpanic("not loaded by a multiboot-compliant bootloader");

    const struct multiboot_info *mbi_phys = (const struct multiboot_info *)mbi_addr;

    gdt_init();          boot_step("GDT + Ring 3 + TSS loaded");
    idt_init();          boot_step("IDT + int 0x80 syscall gate loaded");
    pic_init();          boot_step("PIC remapped to vectors 32-47");

    pmm_init(mbi_phys);  boot_step("physical memory manager initialised");
    paging_init(pmm_max_phys_addr());
    boot_step("32-bit paging & virtual memory enabled");
    kheap_init();        boot_step("kernel dynamic heap initialised");

    /* Access multiboot info and optional initrd module through direct phys map */
    const struct multiboot_info *mbi = (const struct multiboot_info *)PHYS_TO_VIRT(mbi_addr);
    const void *initrd_data = NULL;
    size_t initrd_size = 0;
    if ((mbi->flags & (1u << 3)) && mbi->mods_count > 0 && mbi->mods_addr != 0) {
        const struct multiboot_mod_list *mods =
            (const struct multiboot_mod_list *)PHYS_TO_VIRT(mbi->mods_addr);
        if (mods[0].mod_end > mods[0].mod_start) {
            initrd_data = PHYS_TO_VIRT(mods[0].mod_start);
            initrd_size = (size_t)(mods[0].mod_end - mods[0].mod_start);
        }
    }

    vfs_init(initrd_data, initrd_size);
    bool ext2_mounted = false;
    if (initrd_size == 0) {
        ext2_mounted = ext2_mount_ata_root(vfs_root());
        if (ext2_mounted) devfs_init_devices(vfs_root(), NULL, 0, NULL);
    }

    if ((mbi->flags & (1u << 12)) != 0) {
        const multiboot_fb_info_t *mbi_fb = (const multiboot_fb_info_t *)mbi;
        if (mbi_fb->framebuffer_addr != 0 &&
            mbi_fb->framebuffer_addr <= 0xFFFFFFFFULL &&
            mbi_fb->framebuffer_pitch > 0 &&
            mbi_fb->framebuffer_height > 0) {
            anion_fb_info_t fb = {
                .phys_addr = (uint32_t)mbi_fb->framebuffer_addr,
                .width     = mbi_fb->framebuffer_width,
                .height    = mbi_fb->framebuffer_height,
                .pitch     = mbi_fb->framebuffer_pitch,
                .bpp       = mbi_fb->framebuffer_bpp,
            };
            vfs_set_framebuffer((const struct anion_fb_info *)&fb);
        }
    }
    if (initrd_size > 0)
        boot_step("VFS + initrd mounted (/bin/*.ef, /lib/*.efl)");
    else if (ext2_mounted)
        boot_step("VFS + ext2 root disk mounted (hd0,msdos1 -> /)");
    else
        boot_step("VFS RAMFS mounted");

    task_init();         boot_step("multitasking scheduler online");
    syscall_init();      boot_step("system call dispatcher ready");
    timer_init(100);     boot_step("PIT programmed at 100 Hz");
    keyboard_init();     boot_step("PS/2 + COM1 serial input online");

    cpu_sti();
    boot_step("interrupts enabled");

    if (vfs_resolve(vfs_root(), "/bin/bash")) {
        char *autorun_argv[] = { "/bin/bash", "-i", NULL };
        boot_step("autorun: starting /bin/bash");
        task_spawn_ef("/bin/bash", 2, autorun_argv, true, NULL);
    } else if (vfs_resolve(vfs_root(), "/bin/bash.ef")) {
        char *autorun_argv[] = { "bash.ef", NULL };
        boot_step("autorun: starting /bin/bash.ef");
        task_spawn_ef("/bin/bash.ef", 1, autorun_argv, true, NULL);
    }

    shell_run();
}
