#!/usr/bin/env bash
# Orchestrates the full CraftLinux build: kernel -> rootfs -> disk image.
# Used by .github/workflows/craftlinux*.yml and locally.
# Env: KERNEL_VERSION (default 6.18.67), JOBS (default nproc).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/dist"
WORK="$ROOT/work"
export ROOT OUT WORK
export KERNEL_VERSION="${KERNEL_VERSION:-6.18.67}"
export JOBS="${JOBS:-$(nproc)}"

rm -rf "$OUT"
mkdir -p "$OUT" "$WORK"

echo "=== [1/4] kernel ($KERNEL_VERSION, arm64) ==="
"$ROOT/kernel/build-kernel.sh"

echo "=== [2/4] rootfs (Debian trixie arm64 + Openbox/Plasma look) ==="
"$ROOT/rootfs/build-rootfs.sh"

echo "=== [3/4] UEFI disk image (GPT ESP + ext4, qcow2) ==="
"$ROOT/esp/build-esp.sh"

echo "=== [4/4] AAVMF firmware + checksums ==="
CODE="$(ls /usr/share/qemu-efi-aarch64/QEMU_EFI.fd 2>/dev/null || ls /usr/share/qemu-efi-aarch64/AAVMF_CODE.fd 2>/dev/null || true)"
VARS="$(ls /usr/share/qemu-efi-aarch64/QEMU_VARS.fd 2>/dev/null || ls /usr/share/qemu-efi-aarch64/AAVMF_VARS.fd 2>/dev/null || true)"
if [ -z "$CODE" ] || [ -z "$VARS" ]; then
  echo "ERROR: ARM UEFI firmware not found (looked in /usr/share/qemu-efi-aarch64/)." >&2
  echo "Install it first: sudo apt-get install -y qemu-efi-aarch64" >&2
  exit 1
fi
cp "$CODE" "$OUT/AAVMF_CODE.fd"
cp "$VARS" "$OUT/AAVMF_VARS.fd"
cp "$WORK/linux-config" "$OUT/kernel.config"
(cd "$OUT" && sha256sum ./* > SHA256SUMS)
echo "=== dist/ ==="
ls -la "$OUT"
