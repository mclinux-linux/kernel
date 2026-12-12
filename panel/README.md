# craftdesktop + craftterm - from-scratch X11 desktop (no Xorg)

Two single-file Xlib programs written against ONLY the X11 core protocol,
for the in-mod X11 server (mod listens on 127.0.0.1:6010, guest uses
DISPLAY=10.0.2.2:10 over QEMU user networking). No Xft/RENDER, no toolkit.

- `craftdesktop.c` - minimal window manager + desktop: SubstructureRedirect
  on root, grants MapRequest/ConfigureRequest, click-to-focus + raise,
  override-redirect bottom panel (Terminal / MC / Fetch / Power) + clock,
  solid #1d4e89 background. Fixed 8x16 core font ("fixed").
- `craftterm.c` - minimal terminal: 80x25 fixed-font grid, PTY + /bin/bash,
  XDrawString rendering, XLookupString input, WM_DELETE_WINDOW support.
  Usage: `craftterm [-e command...]`.
- `Makefile` - `make` / `make install` (installs to /usr/local/bin).
- `desktop.conf` - reference config (display, colors).

Guest build (inside rootfs/build-rootfs.sh, emulated ARM64 chroot):
installs build-essential libx11-dev, runs `make install`, then purges the
toolchain. Runtime needs only libx11-6.
