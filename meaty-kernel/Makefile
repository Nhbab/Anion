# Meaty Kernel build system
CC      ?= gcc
LD      := ld
NAME    := meaty
BUILD   := build
KERNEL  := $(BUILD)/$(NAME).elf
ISOFILE := $(BUILD)/$(NAME).iso
ISODIR  := $(BUILD)/isodir

SRC_C := $(wildcard src/*.c)
SRC_S := $(wildcard src/*.S)
OBJS  := $(patsubst src/%.c,$(BUILD)/%.o,$(SRC_C)) \
         $(patsubst src/%.S,$(BUILD)/%.o,$(SRC_S)) \
         $(BUILD)/rootfs_image.o $(BUILD)/rootfs_blob.o
DEPS  := $(OBJS:.o=.d)

USER_SRC     := $(wildcard user/bin/*.c)
USER_EF      := $(patsubst user/bin/%.c,rootfs/bin/%.ef,$(USER_SRC))
ROOTFS_ALL   := $(shell find rootfs -type f 2>/dev/null)

CFLAGS  := -m32 -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter \
           -ffreestanding -fno-stack-protector -fno-pic -fno-builtin -fno-common \
           -fno-tree-loop-distribute-patterns \
           -Iinclude -Isdk -MMD -MP
ASFLAGS := -m32 -ffreestanding -g -MMD -MP
LDFLAGS := -m32 -nostdlib -static -no-pie -T linker.ld \
           -Wl,-z,max-page-size=0x1000 -Wl,-z,noexecstack -Wl,--build-id=none

UCFLAGS := -m32 -std=gnu11 -O2 -Wall -Wextra -ffreestanding -fno-pic \
           -fno-stack-protector -fno-builtin -fno-tree-loop-distribute-patterns -Isdk

.PHONY: all iso run debug test clean

all: $(KERNEL) $(USER_EF)

$(BUILD):
	mkdir -p $(BUILD)/user

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: src/%.S | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

# User programs: compile, link with the EF program script, flatten to a .ef image.
rootfs/bin/%.ef: user/bin/%.c sdk/ef_sys.h ld/program_port.ld | $(BUILD)
	mkdir -p rootfs/bin
	$(CC) $(UCFLAGS) -c $< -o $(BUILD)/user/$*.o
	$(LD) -m elf_i386 -nostdlib -static --no-warn-rwx-segments \
	      -T ld/program_port.ld -o $(BUILD)/user/$*.elf $(BUILD)/user/$*.o
	objcopy -O binary $(BUILD)/user/$*.elf $@

# Embed rootfs/ into the kernel.
$(BUILD)/rootfs_image.c $(BUILD)/rootfs_blob.S: tools/mkramdisk.py $(USER_EF) $(ROOTFS_ALL) | $(BUILD)
	python3 tools/mkramdisk.py rootfs $(BUILD)/rootfs_image.c $(BUILD)/rootfs_blob.S

$(BUILD)/rootfs_image.o: $(BUILD)/rootfs_image.c
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/rootfs_blob.o: $(BUILD)/rootfs_blob.S
	$(CC) $(ASFLAGS) -c $< -o $@

$(KERNEL): $(OBJS) linker.ld
	$(CC) $(LDFLAGS) -o $@ $(OBJS)

iso: $(ISOFILE)

$(ISOFILE): $(KERNEL) iso/boot/grub/grub.cfg
	rm -rf $(ISODIR) && mkdir -p $(ISODIR)/boot/grub
	cp $(KERNEL) $(ISODIR)/boot/$(NAME).elf
	cp iso/boot/grub/grub.cfg $(ISODIR)/boot/grub/
	grub-mkrescue -o $@ $(ISODIR)

run: iso
	qemu-system-i386 -cdrom $(ISOFILE) -serial stdio -m 64M -no-reboot -no-shutdown

debug: iso
	qemu-system-i386 -cdrom $(ISOFILE) -serial stdio -m 64M -s -S

# Non-interactive smoke test: feeds commands over COM1 and prints the transcript.
test: iso
	@(sleep 4; printf 'ls\rrun hello\rworld\rrun crash\rrun hello\rnext\rcat /etc/motd\r'; sleep 7) \
	  | timeout 25 qemu-system-i386 -cdrom $(ISOFILE) -serial stdio -display none \
	      -m 64M -no-reboot || true

clean:
	rm -rf $(BUILD) $(USER_EF)

-include $(DEPS)
