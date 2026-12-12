#!/usr/bin/env bash
# Cross-builds the CraftLinux AArch64 kernel (defconfig + fragment) and its
# modules. Host: x86_64 runner with gcc-aarch64-linux-gnu.
# Env (defaults set by ci/build-all.sh): ROOT, WORK, OUT, KERNEL_VERSION, JOBS.
# Produces: $WORK/Image (EFISTUB kernel), $WORK/linux-config,
#           $WORK/linux-$KERNEL_VERSION (tree, for modules_install later).
set -euo pipefail
: "${ROOT:?set by ci/build-all.sh}"
: "${WORK:?set by ci/build-all.sh}"
: "${OUT:?set by ci/build-all.sh}"
: "${KERNEL_VERSION:?set by ci/build-all.sh}"
: "${JOBS:=$(nproc)}"

MAJOR="${KERNEL_VERSION%%.*}"
TARBALL="linux-$KERNEL_VERSION.tar.xz"
URL="https://cdn.kernel.org/pub/linux/kernel/v$MAJOR.x/$TARBALL"
SRC="$WORK/linux-$KERNEL_VERSION"

cd "$WORK"
if [ ! -f "$TARBALL" ]; then
  echo "Downloading $URL"
  wget -O "$TARBALL" "$URL"
fi
if [ ! -d "$SRC" ]; then
  tar -xf "$TARBALL"
fi

cd "$SRC"
echo "defconfig + CraftLinux fragment (arm64)"
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- defconfig
./scripts/kconfig/merge_config.sh -m .config "$ROOT/kernel/craftlinux.fragment.config"
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- olddefconfig
cp .config "$WORK/linux-config"

echo "Compiling kernel + modules (-j$JOBS, can take 20+ min)"
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j"$JOBS" Image modules
cp arch/arm64/boot/Image "$WORK/Image"
echo "kernel ready: $(du -h "$WORK/Image" | cut -f1)"
