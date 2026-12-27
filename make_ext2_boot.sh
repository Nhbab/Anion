#!/usr/bin/env bash
set -euo pipefail

KERNEL="${1:-build/meaty.elf}"
RDROOT="${2:-build/initrd}"
OUT_IMG="${3:-build/anion-ext2.img}"
OUT_VMDK="${4:-build/anion-ext2.vmdk}"

PART_IMG="build/part.ext2"
CORE_IMG="build/core.img"
GRUB_MOD_DIR="/usr/lib/grub/i386-pc"

rm -rf "$PART_IMG" "$CORE_IMG" "$OUT_IMG" "$OUT_VMDK"

# Put /boot directly inside build/initrd so mkfs.ext2 -d packs build/initrd/* as-is
mkdir -p "$RDROOT/boot/grub" "$RDROOT/dev" "$RDROOT/tmp" "$RDROOT/home" "$RDROOT/etc"
printf "Welcome to Anion OS v0.2.0 (ext2 disk root)\n" > "$RDROOT/etc/motd"
printf "Anion OS 0.2.0 i386\n" > "$RDROOT/etc/version"
cp "$KERNEL" "$RDROOT/boot/meaty.elf"

cat << 'GRUBEOF' > "$RDROOT/boot/grub/grub.cfg"
set timeout=0
set default=0

menuentry "Anion OS (ext2 disk)" {
    multiboot /boot/meaty.elf
    boot
}
GRUBEOF

# Auto-size disk from build/initrd/* + 32 MB headroom (min 64 MB)
ROOT_MB=$(du -sm "$RDROOT" | awk '{print $1}')
DISK_MB=$((ROOT_MB + 32))
if [ "$DISK_MB" -lt 64 ]; then
    DISK_MB=64
fi

PART_START_SECT=2048
SECT_SIZE=512
TOTAL_SECTS=$((DISK_MB * 1024 * 1024 / SECT_SIZE))
PART_SECTS=$((TOTAL_SECTS - PART_START_SECT))
PART_KB=$((PART_SECTS * SECT_SIZE / 1024))

# Build ext2 partition directly from build/initrd/* (zero intermediate copy)
mkfs.ext2 -F -q -L "ANIONOS" -b 4096 -N 8192 -d "$RDROOT" "$PART_IMG" "${PART_KB}K"

# Create MBR disk image with bootable Linux partition (0x83)
dd if=/dev/zero of="$OUT_IMG" bs=1M count="$DISK_MB" status=none
sfdisk --quiet "$OUT_IMG" << SFDISK
label: dos
unit: sectors
start=$PART_START_SECT, size=$PART_SECTS, type=83, bootable
SFDISK

# Embed GRUB MBR + core.img
grub-mkimage -O i386-pc -o "$CORE_IMG" -p "(hd0,msdos1)/boot/grub" \
    biosdisk part_msdos ext2 normal multiboot configfile ls cat

dd if="$PART_IMG" of="$OUT_IMG" bs="$SECT_SIZE" seek="$PART_START_SECT" conv=notrunc status=none
dd if="$GRUB_MOD_DIR/boot.img" of="$OUT_IMG" bs=446 count=1 conv=notrunc status=none
dd if="$CORE_IMG" of="$OUT_IMG" bs="$SECT_SIZE" seek=1 conv=notrunc status=none

if command -v qemu-img >/dev/null 2>&1; then
    qemu-img convert -f raw -O vmdk "$OUT_IMG" "$OUT_VMDK"
fi

rm -f "$PART_IMG" "$CORE_IMG"
echo "[ok] Built ${DISK_MB}MB ext2 disk directly from $RDROOT/* -> $OUT_IMG & $OUT_VMDK"
