# craftpanel — from-scratch Openbox panel (replaces tint2)

Single-file Xlib + Xft bottom panel with a KDE Plasma look, written for
the CraftLinux guest (800x600 VNC desktop). No desktop dependencies.

- `craftpanel.c` — the whole panel (~600 lines of C)
- `Makefile` — `make` / `make install` (installs to `/usr/local/bin/craftpanel`)
- `panel.conf` — default config, installed to `/root/.config/craftpanel/panel.conf`
  (override with `height`, `time1`/`time2` strftime, `font`/`font_big` Xft names,
  `launchers` comma list, `desktop_dir`)

What it does:

- Bottom bar (default 42 px, override-redirect + `_NET_WM_STRUT_PARTIAL` so
  maximized windows avoid it), dark `#232629` with a `#3a3f45` top border.
- C-kickoff button — click opens the start menu, right-click picks its style:
  - **Windows 7 menu** (default): two-pane glass-blue menu — pinned programs
    with a live "Start search" box (type to filter, Up/Down + Enter,
    mouse wheel scrolls, "All Programs" expands), right-pane places
    (Documents, Pictures, Music, Games, Computer, Control Panel, Devices
    and Printers, Help and Support — wired to the closest guest commands),
    a gold Shut down button with an arrow flyout (Shut down / Restart /
    Sleep / Log off), and a "Switch to Classic Menu" footer link.
  - **Classic menu**: single-column gray menu with a blue "CraftLinux"
    sidebar — Programs / Documents / Settings cascading submenus,
    Find Files... and Run... dialogs, Log Off..., Shut Down... submenu,
    and a "Use Windows 7 Menu" toggle. Plain `XFetchName` titles feed both.
- The choice persists in `panel.conf` (`start_menu = win7|classic`).
- Launcher buttons with from-scratch vector glyphs (terminal `>_`, amber `MC`,
  circled `i`, power symbol). Left-click launches; right-click opens the menu.
- EWMH taskbar from `_NET_CLIENT_LIST`: active window highlighted blue
  `#3daee9`, minimized titles in `(parens)`. Left-click activates/minimizes,
  middle-click closes via `_NET_CLOSE_WINDOW`.
- Clock (big `%H:%M`, small `%a %d %b`), refreshed every second.

Guest build (inside `rootfs/build-rootfs.sh`, emulated ARM64 chroot with
QEMU user-static): installs `build-essential libx11-dev libxft-dev`,
runs `make install`, then purges the toolchain. Runtime needs only
`libx11-6 libxft2` + DejaVu fonts (already in the guest package list).
