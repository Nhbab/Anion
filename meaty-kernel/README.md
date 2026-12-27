# Meaty Kernel

A small but complete 32-bit x86 hobby kernel skeleton booted by GRUB (multiboot v1).

## Features
- Multiboot v1 entry, 64 KiB boot stack, `kmain(magic, mbi)`
- Flat GDT (null / code / data)
- Full 256-entry IDT with 32 exception stubs and 16 IRQ stubs
- Panic handler with register dump
- PIC remapped to vectors 32-47, PIT timer at 100 Hz
- PS/2 keyboard driver with ring buffer and shift support
- VGA text console with scrolling and hardware cursor, mirrored to COM1
- `kprintf` with `%c %s %d %i %u %x %X %p` and zero-pad widths
- Bump allocator over a static 256 KiB heap
- Interactive shell: help, clear, ver, echo, ticks, uptime, mem, sleep, panic, reboot

## Layout
    linker.ld            kernel linker script (loads at 1 MiB)
    include/kernel.h     shared types, port I/O, prototypes
    src/boot.S           multiboot header + _start
    src/interrupts.S     ISR/IRQ stubs, isr_common, GDT/IDT loaders
    src/*.c              kernel modules
    iso/boot/grub/       GRUB config for the bootable ISO

## Build and run
Requirements: gcc with 32-bit support (gcc-multilib), binutils, grub-pc-bin,
xorriso, mtools, qemu-system-x86.

    make          # build build/meaty.elf
    make run      # build ISO and boot it in QEMU (serial output on your terminal)
    make debug    # boot paused, waiting for gdb on :1234
    make clean

## Extending
Register an interrupt handler with `isr_register_handler(vector, fn)`, unmask
its IRQ with `pic_clear_mask(irq)`, and add commands to the table in `src/shell.c`.

## Status (0.2.0)

- Ring 3 user mode, per-process address spaces (4 MiB slot at 0x400000), user fault isolation.
- EF+ef_ `.ef` loader, int 0x80 syscalls (custom numbers), embedded ramdisk at 32 MiB.
- `/bin/bash` (bash 5.2.37, static i386, musl 1.2.5) is included in the image.
  It is NOT runnable yet: `run /bin/bash` is rejected by the loader (not an EF+ef_ file),
  and the kernel does not implement the Linux syscall ABI bash needs.
  See `docs/bash-requirements.md` and `bash-musl-i386/BUILD.md`.
- Not yet implemented: fork/exec/wait, pipes, writable filesystem, `.efl` libraries,
  the Linux syscall ABI, job control.
