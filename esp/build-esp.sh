#!/usr/bin/env bash
# Assembles the full CraftLinux disk: GPT (256M FAT32 ESP + ext4 rootfs),
# BOOTAA64.EFI = our EFISTUB kernel, then compresses to qcow2.
# Rootless (sfdisk on a file + mtools + mkfs + dd + qemu-img).
# Env: ROOT, WORK ($WORK/Image + $WORK/rootfs-arm64 exist), OUT.
set -euo pipefail
: "${ROOT:?set by ci/build-all.sh}"
: "${WORK:?set by ci/build-all.sh}"
: "${OUT:?set by ci/build-all.sh}"
ROOTFS="$WORK/rootfs-arm64"
[ -d "$ROOTFS" ] || { echo "ERROR: $ROOTFS missing (build rootfs first)." >&2; exit 1; }
[ -f "$WORK/Image" ] || { echo "ERROR: $WORK/Image missing (build kernel first)." >&2; exit 1; }

export MTOOLS_SKIP_CHECK=1
ESP_FAT="$WORK/esp.fat"
ROOT_EXT="$WORK/root.ext4"
RAW="$WORK/craftlinux.raw"
ESP_SECTORS=524288   # 256 MiB
ESP_START=2048
ROOT_START=$((ESP_START + ESP_SECTORS))

echo "FAT32 ESP sidecar (256M)"
truncate -s 256M "$ESP_FAT"
mkfs.vfat -F 32 -n CRAFTLINUX "$ESP_FAT"
mmd -i "$ESP_FAT" ::/EFI ::/EFI/BOOT
mcopy -i "$ESP_FAT" "$WORK/Image" ::/EFI/BOOT/BOOTAA64.EFI
mcopy -i "$ESP_FAT" "$ROOT/src/main/resources/dts/craft-vm.dts" ::/craft-vm.dts
printf 'CraftLinux 1.21.11 (Fabric Modded) aarch64\r\nUEFI ESP: /EFI/BOOT/BOOTAA64.EFI is the CI-built kernel (EFI stub).\r\nBooted by AAVMF under QEMU (machine virt); root on /dev/vda2.\r\n' > "$WORK/esp-readme.txt"
mcopy -i "$ESP_FAT" "$WORK/esp-readme.txt" ::/README.txt

echo "ext4 rootfs sidecar (from debootstrapped dir)"
rm -f "$ROOT_EXT"
mkfs.ext4 -L craftlinux-root -d "$ROOTFS" "$ROOT_EXT" 3072M

echo "GPT disk layout + merge"
truncate -s 4G "$RAW"
printf 'label: gpt\nstart=%s, size=%s, type=U\nstart=%s, type=83\n' \
  "$ESP_START" "$ESP_SECTORS" "$ROOT_START" | sfdisk "$RAW"
dd if="$ESP_FAT" of="$RAW" bs=512 seek="$ESP_START" conv=notrunc status=none
dd if="$ROOT_EXT" of="$RAW" bs=512 seek="$ROOT_START" conv=notrunc status=none

echo "Compressing to qcow2"
qemu-img convert -c -O qcow2 "$RAW" "$OUT/craftlinux-disk.qcow2"
echo "disk ready: $(du -h "$OUT/craftlinux-disk.qcow2" | cut -f1)"
