define PAD_EF
	python3 -c 'import struct,sys; p=sys.argv[1]; d=bytearray(open(p,"rb").read()); _,phoff,_=struct.unpack_from("<QQQ",d,0x18); phent,phnum=struct.unpack_from("<HH",d,0x36); need=max([len(d)]+[struct.unpack_from("<IIQQQQQQ",d,phoff+i*phent)[2]+struct.unpack_from("<IIQQQQQQ",d,phoff+i*phent)[5] for i in range(phnum) if struct.unpack_from("<IIQQQQQQ",d,phoff+i*phent)[0]==1]); d.extend(b"\x00"*max(0,need-len(d))); open(p,"wb").write(d)' $(1)
endef

# Anion OS build system (Kernel + .ef programs + .efl shared libraries)
CC      ?= gcc
LD      ?= ld
OBJCOPY ?= objcopy
NAME    := meaty
BUILD   := build
KERNEL  := $(BUILD)/$(NAME).elf
INITRD  := $(BUILD)/initrd.tar
ISOFILE := $(BUILD)/$(NAME).iso
ISODIR  := $(BUILD)/isodir
RDROOT  := $(BUILD)/initrd

SRC_C := $(wildcard arch/i386/*.c)
SRC_S := $(wildcard arch/i386/*.S)
OBJS  := $(patsubst arch/i386/%.c,$(BUILD)/%.o,$(SRC_C)) $(patsubst arch/i386/%.S,$(BUILD)/%.o,$(SRC_S))
DEPS  := $(OBJS:.o=.d)

CFLAGS  := -m32 -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter \
           -ffreestanding -fno-stack-protector -fno-pic -fno-builtin -fno-common \
           -Iinclude -MMD -MP
ASFLAGS := -m32 -ffreestanding -g -MMD -MP
LDFLAGS := -m32 -nostdlib -static -no-pie -T linker.ld \
           -Wl,-z,max-page-size=0x1000 -Wl,-z,noexecstack -Wl,--build-id=none

# Userland (.ef executables via program_port.txt, .efl libraries via libaries_port.txt)
U_CFLAGS   := -m32 -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter \
              -ffreestanding -fno-stack-protector -fno-pic -fno-pie -fno-builtin -fno-common \
              -Iuser/include
LIB_CFLAGS := -m32 -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter \
              -ffreestanding -fno-stack-protector -fPIC -fno-builtin -fno-common \
              -Iuser/include

CRT_BASE := $(BUILD)/user/crt0.o
CRT_OBJ := $(CRT_BASE) $(BUILD)/user/libef.o $(BUILD)/user/libc.o
MUSL_LIBC := preinclude/musl-i386/lib/libc.a
LIBGCC_32 := $(shell $(CC) -m32 -print-libgcc-file-name)

LIB_SRCS := $(wildcard user/libs/*.c)
EFL_BINS := $(patsubst user/libs/%.c,$(RDROOT)/lib/%.efl,$(LIB_SRCS))

APP_SRCS := $(wildcard user/apps/*.c)
EF_BINS  := $(patsubst user/apps/%.c,$(RDROOT)/bin/%.ef,$(APP_SRCS))

.PHONY: all iso run debug clean userland

all: $(KERNEL) userland

$(BUILD):
	mkdir -p $(BUILD) $(BUILD)/user $(RDROOT)/bin $(RDROOT)/lib $(RDROOT)/etc

$(BUILD)/%.o: arch/i386/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: arch/i386/%.S | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

$(KERNEL): $(OBJS) linker.ld
	$(CC) $(LDFLAGS) -o $@ $(OBJS)

# Userland CRT
$(BUILD)/user/crt0.o: user/lib/crt0.S | $(BUILD)
	$(CC) -m32 -ffreestanding -c $< -o $@

$(BUILD)/user/libef.o: user/lib/libef.c user/include/efos.h | $(BUILD)
	$(CC) $(U_CFLAGS) -Ipreinclude/musl-i386/include -c $< -o $@

$(BUILD)/user/libc.o: user/lib/libc.c user/include/efos.h | $(BUILD)
	$(CC) $(U_CFLAGS) -c $< -o $@

# .efl Shared Libraries (libaries_port.txt)
$(BUILD)/user/%.lib.o: user/libs/%.c | $(BUILD)
	$(CC) $(LIB_CFLAGS) -c $< -o $@

$(BUILD)/user/%.so: $(BUILD)/user/%.lib.o libaries_port.txt
	$(LD) -m elf_i386 -shared -Bsymbolic -T libaries_port.txt $< -o $@

$(RDROOT)/lib/%.efl: $(BUILD)/user/%.so
	$(OBJCOPY) -O binary -R .eh_discard $< $@

# .ef Executables (program_port.txt)
MUSL_INC := -nostdinc -isystem preinclude/musl-i386/include -isystem $(dir $(shell $(CC) -m32 -print-file-name=include/stddef.h))

$(BUILD)/user/coreutils.app.o: U_CFLAGS := -nostdinc -isystem preinclude/musl-i386/include -isystem $(dir $(shell $(CC) -m32 -print-file-name=include/stddef.h)) -idirafter user/include -m32 -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter -ffreestanding -fno-stack-protector -fno-pic -fno-pie -fno-builtin -fno-common $(MUSL_INC) -Iuser/include

$(BUILD)/user/%.app.o: user/apps/%.c user/include/efos.h | $(BUILD)
	$(CC) $(U_CFLAGS) -nostdinc -isystem preinclude/musl-i386/include -isystem $(dir $(shell $(CC) -m32 -print-file-name=include/stddef.h)) -Iuser/include -c $< -o $@
$(RDROOT)/bin/%.ef: $(CRT_BASE) $(BUILD)/user/libef.o $(BUILD)/user/%.app.o user/bash_ef.ld $(MUSL_LIBC)
	mkdir -p $(dir $@)
	$(LD) -m elf_i386 -T user/bash_ef.ld -nostdlib \
		$(CRT_BASE) $(BUILD)/user/libef.o \
		--start-group $(BUILD)/user/$*.app.o $(MUSL_LIBC) $(LIBGCC_32) --end-group \
		-o $(BUILD)/user/$*.ef.elf
	$(OBJCOPY) -O binary $(BUILD)/user/$*.ef.elf $@
	$(call PAD_EF,$@)

BASH_RAW ?= bash_raw.ef

$(RDROOT)/bin/bash: $(BASH_RAW) | $(BUILD)
	mkdir -p $(dir $@)
	python3 -c 'import struct,sys; src,dst=sys.argv[1],sys.argv[2]; d=bytearray(open(src,"rb").read()); _,phoff,_=struct.unpack_from("<QQQ",d,0x18); phent,phnum=struct.unpack_from("<HH",d,0x36); need=max([0]+[struct.unpack_from("<IIQQQQQQ",d,phoff+i*phent)[2]+struct.unpack_from("<IIQQQQQQ",d,phoff+i*phent)[5] for i in range(phnum) if struct.unpack_from("<IIQQQQQQ",d,phoff+i*phent)[0]==1]); d.extend(b"\x00"*max(0,need-len(d))); open(dst,"wb").write(d)' "$<" "$@"

$(RDROOT)/bin/bash.ef: $(RDROOT)/bin/bash
	mkdir -p $(dir $@)
	cp $< $@
COREUTILS_APPLETS := ls ln cat
COREUTILS_BINS    := $(addprefix $(RDROOT)/bin/,$(COREUTILS_APPLETS))

$(COREUTILS_BINS): $(RDROOT)/bin/coreutils.ef
	mkdir -p $(dir $@)
	cp $< $@

userland: $(EFL_BINS) $(EF_BINS)

$(INITRD): $(EFL_BINS) $(EF_BINS) $(RDROOT)/bin/bash $(RDROOT)/bin/bash.ef $(COREUTILS_BINS)
	mkdir -p $(RDROOT)/etc $(RDROOT)/tmp $(RDROOT)/home
	printf "Welcome to Anion OS v0.2.0 (EF+ef_ .ef / .efl executable format)\n" > $(RDROOT)/etc/motd
	printf "Anion OS 0.2.0 i386\n" > $(RDROOT)/etc/version
	tar --format=ustar -C $(RDROOT) -cf $@ .

iso: $(ISOFILE)

$(ISOFILE): $(KERNEL) $(INITRD) iso/boot/grub/grub.cfg
	rm -rf $(ISODIR) && mkdir -p $(ISODIR)/boot/grub
	cp $(KERNEL) $(ISODIR)/boot/$(NAME).elf
	cp $(INITRD) $(ISODIR)/boot/initrd.tar
	cp iso/boot/grub/grub.cfg $(ISODIR)/boot/grub/
	grub-mkrescue -o $@ $(ISODIR)

run: iso
	qemu-system-i386 -cdrom $(ISOFILE) -serial stdio -m 64M -no-reboot -no-shutdown -nographic

debug: iso
	qemu-system-i386 -cdrom $(ISOFILE) -serial stdio -m 64M -s -S -nographic

clean:
	rm -rf $(BUILD)

-include $(DEPS)

.PHONY: dev check-ef watch qemu-dbg

# Fast rebuild + initrd/ISO refresh + QEMU boot (serial stdio)
dev:
	@rm -f $(INITRD) $(ISO)
	@$(MAKE) check-ef
	@$(MAKE) run

# Validate & pad all staged .ef binaries before packing initrd.tar
check-ef: userland
	@python3 -c 'import struct,glob; [ (lambda d,p: (lambda need: open(p,"wb").write(d+b"\x00"*(need-len(d))) if need>len(d) else None)(max([len(d)]+[struct.unpack_from("<IIQQQQQQ",d,struct.unpack_from("<QQQ",d,0x18)[1]+i*struct.unpack_from("<HH",d,0x36)[0])[2]+struct.unpack_from("<IIQQQQQQ",d,struct.unpack_from("<QQQ",d,0x18)[1]+i*struct.unpack_from("<HH",d,0x36)[0])[5] for i in range(struct.unpack_from("<HH",d,0x36)[1]) if struct.unpack_from("<IIQQQQQQ",d,struct.unpack_from("<QQQ",d,0x18)[1]+i*struct.unpack_from("<HH",d,0x36)[0])[0]==1])))(bytearray(open(p,"rb").read()),p) for p in sorted(glob.glob("$(RDROOT)/bin/*.ef")) ]'
	@for applet in $(COREUTILS_APPLETS); do \
		mkdir -p $(RDROOT)/bin; \
		cp -f $(RDROOT)/bin/coreutils.ef $(RDROOT)/bin/$$applet; \
	done

# Boot QEMU with GDB stub (-s -S) and serial on stdio
qemu-dbg: iso
	qemu-system-i386 -cdrom $(ISO) -serial stdio -m 64M -no-reboot -no-shutdown -s -S -nographic

# Rebuild & reboot QEMU whenever C/S/ld/Makefile sources change (requires inotifywait)
watch:
	@bash -c 'while true; do $(MAKE) dev; echo "[watch] waiting for source changes..."; inotifywait -qq -r -e close_write,moved_to,create arch user include Makefile; done'

DISK_IMG ?= $(BUILD)/disk.img
EXT2_IMG ?= $(BUILD)/ext2.img

$(EXT2_IMG):
	@mkdir -p $(BUILD)/disk_root
	@cp -f $(RDROOT)/bin/coreutils.ef $(BUILD)/disk_root/ 2>/dev/null || true
	@dd if=/dev/zero of=$@ bs=1M count=8 status=none
	@if command -v mkfs.ext2 >/dev/null 2>&1; then \
		mkfs.ext2 -F -d $(BUILD)/disk_root $@ >/dev/null; \
	fi

$(DISK_IMG): $(EXT2_IMG)
	@cp -f $(EXT2_IMG) $(DISK_IMG)

.PHONY: check-ef dev run-disk dev-disk
check-ef: userland
	@python3 -c 'import struct,glob; [ (lambda d,p: (lambda need: open(p,"wb").write(d+b"\x00"*(need-len(d))) if need>len(d) else None)(max([len(d)]+[struct.unpack_from("<IIQQQQQQ",d,struct.unpack_from("<QQQ",d,0x18)[1]+i*struct.unpack_from("<HH",d,0x36)[0])[2]+struct.unpack_from("<IIQQQQQQ",d,struct.unpack_from("<QQQ",d,0x18)[1]+i*struct.unpack_from("<HH",d,0x36)[0])[5] for i in range(struct.unpack_from("<HH",d,0x36)[1]) if struct.unpack_from("<IIQQQQQQ",d,struct.unpack_from("<QQQ",d,0x18)[1]+i*struct.unpack_from("<HH",d,0x36)[0])[0]==1])))(bytearray(open(p,"rb").read()),p) for p in sorted(glob.glob("$(RDROOT)/bin/*.ef")) ]'
	@for applet in $(COREUTILS_APPLETS); do \
		mkdir -p $(RDROOT)/bin; \
		cp -f $(RDROOT)/bin/coreutils.ef $(RDROOT)/bin/$$applet; \
	done

dev:
	@rm -f $(INITRD) $(ISO)
	@$(MAKE) check-ef
	@$(MAKE) run

run-disk: iso $(DISK_IMG)
	qemu-system-i386 -cdrom $(ISO) -drive file=$(DISK_IMG),format=raw,if=ide,index=0,media=disk -serial stdio -m 64M -no-reboot -no-shutdown -nographic

dev-disk:
	@rm -f $(INITRD) $(ISO) $(DISK_IMG)
	@$(MAKE) check-ef
	@$(MAKE) run-disk

BOOT_IMG  := $(BUILD)/anion-boot.img
BOOT_VMDK := $(BUILD)/anion-boot.vmdk

.PHONY: bootdisk vmdk run-bootdisk dev-bootdisk

bootdisk: $(BOOT_IMG)

vmdk: $(BOOT_VMDK)

$(BOOT_IMG) $(BOOT_VMDK): $(KERNEL) $(INITRD) iso/boot/grub/grub.cfg make_boot_disk.sh
	./make_boot_disk.sh $(KERNEL) $(INITRD) iso/boot/grub/grub.cfg $(BOOT_IMG) $(BOOT_VMDK)

run-bootdisk: bootdisk
	qemu-system-i386 -drive file=$(BOOT_IMG),format=raw,if=ide,index=0,media=disk -serial stdio -m 64M -no-reboot -no-shutdown -nographic

dev-bootdisk:
	@rm -f $(INITRD) $(BOOT_IMG) $(BOOT_VMDK)
	@$(MAKE) check-ef
	@$(MAKE) run-bootdisk


EXT2_BOOT_IMG  := $(BUILD)/anion-ext2.img
EXT2_BOOT_VMDK := $(BUILD)/anion-ext2.vmdk

.PHONY: ext2boot ext2vmdk run-ext2 dev-ext2

ext2boot: $(EXT2_BOOT_IMG)

ext2vmdk: $(EXT2_BOOT_VMDK)

$(EXT2_BOOT_IMG) $(EXT2_BOOT_VMDK): $(KERNEL) userland $(RDROOT)/bin/bash $(RDROOT)/bin/bash.ef $(COREUTILS_BINS) make_ext2_boot.sh
	./make_ext2_boot.sh $(KERNEL) $(RDROOT) $(EXT2_BOOT_IMG) $(EXT2_BOOT_VMDK)

run-ext2: ext2boot
	qemu-system-i386 -drive file=$(EXT2_BOOT_IMG),format=raw,if=ide,index=0,media=disk -serial stdio -m 128M -no-reboot -no-shutdown -nographic

dev-ext2:
	@rm -f $(EXT2_BOOT_IMG) $(EXT2_BOOT_VMDK)
	@$(MAKE) check-ef
	@$(MAKE) run-ext2
