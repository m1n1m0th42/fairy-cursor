# Fairy Cursor

The little winged light from [Triforce Project](https://triforceproject.com/) as a desktop cursor companion. It follows your mouse, circles it when you stop, sheds sparks when you move fast, turns gold over things you can click, and sits right on the cursor when a fullscreen game hides the pointer.

Runs on **Windows 10/11** and **Linux** (X11 desktops like Linux Mint Cinnamon, plus Hyprland/Omarchy on Wayland).

## Download

- **Windows:** grab **FairyCursor.zip** from the [latest release](../../releases/latest), unzip it anywhere and double-click `FairyCursor.exe`.
- **Linux:** grab **FairyCursor-linux-x86_64** from the [latest release](../../releases/latest), then:

  ```sh
  chmod +x FairyCursor-linux-x86_64
  ./FairyCursor-linux-x86_64
  ```

## What it does

- **Follows the pointer.** Flies a step behind on a spring while you move, circles the pointer when it rests, tilts with its speed, and leaves a little trail of sparks. Click for a sparkle burst.
- **Turns gold over clickable things.** Hover a link, button, tab, checkbox, menu item or list entry and the blue fairy cross-fades to gold (0.28s, same timing as the site). Move off and it fades back to blue.
- **Works over fullscreen games.** When an app hides the operating-system cursor (as fullscreen games do on click), the fairy glues itself to the cursor point so you can still see where it is.
- **Tray icon (Windows).** A blue dot lives in the notification area while it runs. Right-click (or left-click) it for:
  - **Size**: Small 75%, Normal 100%, Large 125%, Larger 150%, Huge 200%. Changes live and is remembered for next launch.
  - **Start with Windows**: toggle.
  - **Quit**.
- **Startup toast** that you can dismiss (Windows).
- **Click-through and topmost.** It never steals focus, never blocks clicks, and does not touch your normal mouse pointer.

## Platform support

| Feature | Windows | Linux X11 (Mint, Xorg) | Linux Wayland (Hyprland / Omarchy) |
|---|---|---|---|
| Follow, orbit, sparks, click burst | yes | yes | yes (no click burst) |
| Gold over clickable things | yes (hand cursor + UI Automation) | yes (hand cursor via XFixes) | no (Wayland does not expose the cursor shape) |
| Pointer mode when the cursor is hidden | yes | yes | no |
| Live size menu | tray menu | `--scale=N` | `--scale=N` |

Linux notes:

- **X11 backend** (auto-selected on Linux Mint, or `--x11`): an override-redirect 32-bit ARGB window with an empty input shape, so it is transparent, click-through and drawn over normal windows by the compositor (Cinnamon's Muffin, KWin, Xfce's compositor, XWayland). Needs a compositing window manager for the transparency; Linux Mint Cinnamon has one on by default.
- **Wayland backend** (auto-selected on Hyprland, or `--wayland`): a zwlr-layer-shell overlay surface using wl_shm, click-through via an empty input region. Pointer coordinates come from Hyprland's IPC socket, so this backend is Hyprland/Omarchy specific.
- Other Wayland compositors (e.g. stock GNOME Wayland) do not allow layer-shell or global pointer queries; there is no working Linux build for them yet.

## Options

| Thing | What it does |
|---|---|
| `FairyCursor.exe --scale=1.5` / `FairyCursor-linux-x86_64 --scale=1.5` | Start at a custom size (0.4 to 3, default 1.0) |
| `FairyCursor-linux-x86_64 --x11` | Force the X11 backend |
| `FairyCursor-linux-x86_64 --wayland` | Force the Hyprland/Wayland layer-shell backend |
| `FAIRYCURSOR_BACKEND=x11` / `wayland` | Same as the flags |
| Windows tray icon → Size | Live size change, saved in `HKCU\Software\Bottswick\FairyCursor\Scale` |

## Requirements

- **Windows:** Windows 10 or 11, 64-bit. .NET Framework 4.x (already present on every supported Windows).
- **Linux:** x86-64, glibc 2.34 or newer (Linux Mint 21+, Ubuntu 22.04+). Runtime libraries: `libcairo2`, `libX11`, `libXfixes`, `libXext`, `libwayland-client` (all standard on desktop installs). Build deps: `gcc pkg-config libcairo2-dev libx11-dev libxfixes-dev libxext-dev libwayland-dev`.

Tested on Windows 10 Pro 19045 (two monitors, 100% scaling) and on Omarchy/Hyprland 0.57 (1920x1080).

## Build from source

Windows: everything is one C# file, the stock Windows compiler is all it needs:

```cmd
build.cmd
```

or directly:

```cmd
%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe /nologo /target:winexe /optimize+ /platform:x64 ^
  /out:FairyCursor.exe /r:System.Drawing.dll /r:System.Windows.Forms.dll ^
  "/r:%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\WPF\UIAutomationClient.dll" ^
  "/r:%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\WPF\UIAutomationTypes.dll" ^
  "/r:%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\WPF\WindowsBase.dll" FairyCursor.cs
```

Linux: one C file plus the vendored wlr-layer-shell protocol XML:

```sh
sh linux/build.sh
```

which runs `wayland-scanner` on `linux/wlr-layer-shell-unstable-v1.xml` and compiles `linux/fairycursor.c` with gcc against cairo, X11, Xfixes, Xext and wayland-client.

## How it works

- **Rendering:** one file of game-loop code in each language; per-frame GDI+ on Windows, per-frame cairo on Linux. Wing flap, glow breathing, cross-fade timing, particle motion and colors are ported from the JavaScript on triforceproject.com.
- **Windows surface:** a per-pixel-alpha layered window (`UpdateLayeredWindow`) updated every ~15ms. Clickable detection runs on a worker thread: `GetCursorInfo` catches the hand cursor and `AutomationElement.FromPoint` catches native controls. Hidden-cursor mode uses `GetCursorInfo`'s `CURSOR_SHOWING` flag.
- **Linux X11 surface:** an override-redirect ARGB window with `XShapeCombineRectangles(ShapeInput, empty)` for click-through. Pointer polling via `XQueryPointer`; cursor shape and hidden state via `XFixesGetCursorImage` (cursor name for the hand cursor, 1x1/transparent for hidden).
- **Linux Wayland surface:** a `zwlr_layer_shell_v1` overlay layer surface sized to the fairy's 260x260 box, double-buffered through `wl_shm`, positioned with layer margins, click-through via an empty `wl_surface` input region. Pointer position is read from Hyprland's request socket (`cursorpos`).

## Known limits

- If a game locks or recenters the OS cursor for raw-input mouse look, the marker can only follow where Windows reports the cursor. Full crosshair tracking in those games is not implemented.
- Exclusive fullscreen (not borderless) games can hide all topmost overlays; the game has to be running in windowed/borderless fullscreen for any overlay to show.
- Gold-over-clickable depends on the platform exposing it (Windows UI Automation / X11 cursor name); Wayland does not, so the fairy stays blue there.
- On Wayland the overlay cannot detect a hidden cursor or mouse clicks; those two features are Windows/X11 only.
- X11 gold detection keys off the cursor's theme name containing `hand` or `pointer`. Unusual cursor themes that name the hand cursor differently will not turn gold.

## Credits and license

The fairy, its wings, colors and motion come from the [Triforce Project](https://triforceproject.com/) website. All credit for the design goes to them. This is an unofficial fan companion, not affiliated with Triforce.

The code in this repository is licensed under the GNU General Public License v3.0 (see [LICENSE](LICENSE)).
