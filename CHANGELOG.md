# Changelog

## 1.1.0

- Added a Linux build (`FairyCursor-linux-x86_64`, single C file + cairo):
  - X11 backend for Linux Mint Cinnamon and other X11/Xorg desktops: transparent override-redirect window, click-through, gold over the hand cursor, pointer mode when the cursor is hidden.
  - Wayland backend for Hyprland/Omarchy using wlr-layer-shell, wl_shm double buffering and Hyprland IPC for pointer position.
  - `--scale=N`, `--x11`, `--wayland` options; CI builds both Windows and Linux.

## 1.0.0

- First release: the Triforce Project fairy as a Windows desktop companion.
- Follows the pointer on a spring, circles at rest, sheds sparks, click burst.
- Turns gold over clickable things (hand cursor + UI Automation) and back to blue.
- Pointer mode when a fullscreen game hides the cursor; re-asserts topmost.
- Tray icon with Size (75% to 200%), Start with Windows and Quit.
- Single C# file, builds with the stock .NET Framework compiler.
