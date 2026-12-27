#!/usr/bin/env bash
set -euo pipefail

KERNEL="${1:-build/meaty.elf}"
INITRD="${2:-build/initrd.tar}"
GRUBCFG="${3:-iso/boot/grub/grub.cfg}"
OUT_IMG="${4:-build/anion-boot.img}"
OUT_VMDK="${5:-build/anion-boot.vmdk}"

DISK_MB=32
PART_START_SECT=2048
SECT_SIZE=512
TOTAL_SECTS=$((DISK_MB * 1024 * 1024 / SECT_SIZE))
PART_SECTS=$((TOTAL_SECTS - PART_START_SECT))
PART_OFFSET=$((PART_START_SECT * SECT_SIZE))

rm -f "$OUT_IMG" "$OUT_VMDK" build/part.fat build/core.img

# 1. Create blank disk image and MBR partition table (Type 0x0C = FAT32 LBA, bootable)
dd if=/dev/zero of="$OUT_IMG" bs=1M count="$DISK_MB" status=none
sfdisk --quiet "$OUT_IMG" << SFDISK
label: dos
unit: sectors
start=$PART_START_SECT, size=$PART_SECTS, type=c, bootable
SFDISK

# 2. Format standalone FAT32 partition image and copy kernel, initrd, and grub.cfg
dd if=/dev/zero of=build/part.fat bs="$SECT_SIZE" count="$PART_SECTS" status=none
mkfs.vfat -F 32 -n "ANIONOS" build/part.fat >/dev/null

mmd -i build/part.fat ::/boot ::/boot/grub
mcopy -i build/part.fat "$KERNEL" ::/boot/meaty.elf
mcopy -i build/part.fat "$INITRD" ::/boot/initrd.tar
mcopy -i build/part.fat "$GRUBCFG" ::/boot/grub/grub.cfg

# 3. Copy GRUB i386-pc modules onto the partition
GRUB_MOD_DIR="/usr/lib/grub/i386-pc"
mcopy -i build/part.fat "$GRUB_MOD_DIR"/*.mod "$GRUB_MOD_DIR"/*.lst ::/boot/grub/ 2>/dev/null || true

# 4. Build GRUB core.img with biosdisk + part_msdos + fat + multiboot + normal
grub-mkimage -O i386-pc -o build/core.img -p "(hd0,msdos1)/boot/grub" \
    biosdisk part_msdos fat normal multiboot configfile ls cat

# 5. Write partition into disk image, then embed boot.img (MBR) + core.img (sectors 1..2047)
dd if=build/part.fat of="$OUT_IMG" bs="$SECT_SIZE" seek="$PART_START_SECT" conv=notrunc status=none
dd if="$GRUB_MOD_DIR/boot.img" of="$OUT_IMG" bs=446 count=1 conv=notrunc status=none
dd if=build/core.img of="$OUT_IMG" bs="$SECT_SIZE" seek=1 conv=notrunc status=none

# 6. Convert raw disk image to VMware VMDK
qemu-img convert -f raw -O vmdk "$OUT_IMG" "$OUT_VMDK"

rm -f build/part.fat build/core.img
echo "[ok] Built $OUT_IMG and $OUT_VMDK"
