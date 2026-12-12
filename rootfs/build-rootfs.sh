#!/usr/bin/env bash
# Builds the CraftLinux ARM64 rootfs: Debian trixie (debootstrap --foreign +
# qemu-user-static second stage), Xorg + Openbox (Plasma look) + craftpanel
# (from-scratch bottom panel, replaces tint2) + idesk icons + Midnight
# Commander, then installs the cross-built kernel modules into it.
# Needs root (sudo) for chroot/mknod.
# Env (defaults set by ci/build-all.sh): ROOT, WORK.
set -euo pipefail
: "${ROOT:?set by ci/build-all.sh}"
: "${WORK:?set by ci/build-all.sh}"
ROOTFS="$WORK/rootfs-arm64"
OVER="$ROOT/rootfs/overlay"
KSRC="$(echo "$WORK"/linux-*/ | tr ' ' '\n' | head -n 1)"
[ -d "$KSRC" ] || { echo "ERROR: kernel tree missing (build kernel first)." >&2; exit 1; }

echo "Debootstrapping Debian trixie/arm64 (foreign + qemu second stage)"
sudo rm -rf "$ROOTFS"
mkdir -p "$ROOTFS"
sudo debootstrap --arch=arm64 --foreign trixie "$ROOTFS" http://deb.debian.org/debian
sudo chroot "$ROOTFS" /debootstrap/debootstrap --second-stage

echo "APT sources"
sudo tee "$ROOTFS/etc/apt/sources.list" > /dev/null <<'EOF'
deb http://deb.debian.org/debian trixie main contrib non-free non-free-firmware
deb http://deb.debian.org/debian trixie-updates main contrib non-free non-free-firmware
deb http://security.debian.org/debian-security trixie-security main contrib non-free non-free-firmware
EOF

echo "Installing guest packages (Xorg, Openbox, craftpanel deps, idesk, mc, ...)"
sudo chroot "$ROOTFS" env DEBIAN_FRONTEND=noninteractive apt-get update
sudo chroot "$ROOTFS" env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
  xserver-xorg-core xserver-xorg-input-libinput xinit xterm openbox idesk \
  feh x11-xserver-utils fonts-dejavu-core breeze-icon-theme hicolor-icon-theme \
  libx11-6 libxft2 \
  mc cmatrix console-setup sudo
sudo chroot "$ROOTFS" apt-get clean
sudo rm -rf "$ROOTFS/var/lib/apt/lists"

echo "Building craftpanel (from-scratch panel, Xlib+Xft) inside the guest"
sudo chroot "$ROOTFS" env DEBIAN_FRONTEND=noninteractive apt-get update
sudo chroot "$ROOTFS" env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
  build-essential libx11-dev libxft-dev
sudo mkdir -p "$ROOTFS/tmp/craftpanel"
sudo cp "$ROOT/panel/craftpanel.c" "$ROOT/panel/Makefile" "$ROOTFS/tmp/craftpanel/"
sudo chroot "$ROOTFS" sh -c 'cd /tmp/craftpanel && make && make install'
sudo chroot "$ROOTFS" env DEBIAN_FRONTEND=noninteractive apt-get purge -y build-essential libx11-dev libxft-dev
sudo chroot "$ROOTFS" env DEBIAN_FRONTEND=noninteractive apt-get autoremove -y --purge
sudo chroot "$ROOTFS" apt-get clean
sudo rm -rf "$ROOTFS/var/lib/apt/lists" "$ROOTFS/tmp/craftpanel"

echo "Installing kernel modules (stripped)"
sudo make -C "$KSRC" ARCH=arm64 INSTALL_MOD_PATH="$ROOTFS" INSTALL_MOD_STRIP=1 modules_install

echo "CraftLinux identity + desktop overlay (dotfiles placed explicitly)"
sudo cp -r "$OVER/etc/motd" "$OVER/etc/X11" "$ROOTFS/etc/"
sudo mkdir -p "$ROOTFS/etc/systemd/system/getty@tty1.service.d"
sudo cp "$OVER/etc/systemd/system/getty-tty1/autologin.conf" \
  "$ROOTFS/etc/systemd/system/getty@tty1.service.d/autologin.conf"
sudo cp "$OVER/root/profile" "$ROOTFS/root/.profile"
sudo cp "$OVER/root/xinitrc" "$ROOTFS/root/.xinitrc"
sudo cp "$OVER/root/idesk-config" "$ROOTFS/root/.ideskrc"
sudo mkdir -p "$ROOTFS/root/.config/openbox" "$ROOTFS/root/.config/craftpanel" \
  "$ROOTFS/root/.themes" "$ROOTFS/root/Desktop"
sudo cp "$OVER/root/config/openbox/rc.xml" "$OVER/root/config/openbox/autostart" \
  "$ROOTFS/root/.config/openbox/"
sudo cp "$OVER/root/config/craftpanel/panel.conf" "$ROOTFS/root/.config/craftpanel/panel.conf"
sudo cp -r "$OVER/root/themes/CraftBreeze" "$ROOTFS/root/.themes/"
sudo cp "$OVER/root/Desktop/"*.lnk "$ROOTFS/root/Desktop/"
sudo mkdir -p "$ROOTFS/usr/share/applications"
sudo cp "$OVER/usr/share/applications/"*.desktop "$ROOTFS/usr/share/applications/"
sudo cp "$ROOT/rootfs/banner" "$ROOTFS/etc/banner"
sudo cp "$ROOT/rootfs/craftlinux-release" "$ROOTFS/etc/craftlinux-release"
sudo cp "$ROOT/rootfs/craftfetch" "$ROOTFS/usr/local/bin/craftfetch"
sudo cp "$ROOT/src/main/resources/dts/craft-vm.dts" "$ROOTFS/boot/craft-vm.dts"
echo "craftlinux" | sudo tee "$ROOTFS/etc/hostname" > /dev/null
sudo tee -a "$ROOTFS/etc/hosts" > /dev/null <<'EOF'
127.0.1.1	craftlinux
EOF
# Root may log in on the emulated serial console.
if ! sudo grep -q '^ttyAMA0$' "$ROOTFS/etc/securetty"; then
  echo "ttyAMA0" | sudo tee -a "$ROOTFS/etc/securetty" > /dev/null
fi
# ext4 root on the second virtio-blk partition.
sudo tee "$ROOTFS/etc/fstab" > /dev/null <<'EOF'
/dev/vda2 / ext4 defaults 0 1
EOF
sudo chmod 0755 "$ROOTFS/root/.config/openbox/autostart" "$ROOTFS/usr/local/bin/craftfetch"
sudo chroot "$ROOTFS" systemd-machine-id-setup

echo "Resolving desktop icon paths (breeze, with fallbacks)"
resolve_icon() {
  for cand in "$@"; do
    if [ -f "$ROOTFS$cand" ]; then echo "$cand"; return 0; fi
  done
  echo "$1"
}
ICON_TERM="$(resolve_icon /usr/share/icons/breeze/apps/48/utilities-terminal.svg /usr/share/icons/hicolor/scalable/apps/utilities-terminal.svg)"
ICON_GAME="$(resolve_icon /usr/share/icons/breeze/apps/48/applications-games.svg /usr/share/icons/breeze/apps/48/utilities-terminal.svg)"
ICON_INFO="$(resolve_icon /usr/share/icons/breeze/apps/48/help-about.svg /usr/share/icons/breeze/apps/48/utilities-terminal.svg)"
ICON_OFF="$(resolve_icon /usr/share/icons/breeze/actions/22/system-shutdown.svg /usr/share/icons/breeze/apps/48/system-shutdown.svg)"
sudo sed -i "s|@ICON_TERM@|$ICON_TERM|; s|@ICON_GAME@|$ICON_GAME|; s|@ICON_INFO@|$ICON_INFO|; s|@ICON_OFF@|$ICON_OFF|" \
  "$ROOTFS/root/Desktop/"*.lnk

echo "Wallpaper (Breeze-like plasma gradient, 800x600 guest resolution)"
if command -v convert >/dev/null 2>&1; then
  convert -size 800x600 'plasma:fractal' -fill '#1d4e89' -tint 70 \
    -fill white -undercolor '#00000080' -gravity south \
    -font DejaVu-Sans -pointsize 28 -annotate +0+18 '  CraftLinux 1.21.11 (Fabric Modded)' \
    "$WORK/wallpaper.png"
elif command -v magick >/dev/null 2>&1; then
  magick -size 800x600 'plasma:fractal' -fill '#1d4e89' -tint 70 \
    -fill white -undercolor '#00000080' -gravity south \
    -font DejaVu-Sans -pointsize 28 -annotate +0+18 '  CraftLinux 1.21.11 (Fabric Modded)' \
    "$WORK/wallpaper.png"
fi
if [ -f "$WORK/wallpaper.png" ]; then
  sudo mkdir -p "$ROOTFS/usr/share/craftlinux"
  sudo cp "$WORK/wallpaper.png" "$ROOTFS/usr/share/craftlinux/wallpaper.png"
fi

echo "rootfs ready: $(sudo du -sh "$ROOTFS" | cut -f1)"
