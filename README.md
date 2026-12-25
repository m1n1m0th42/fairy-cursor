# Fairy Cursor

The little winged light from [Triforce Project](https://triforceproject.com/) as a Windows desktop companion. It follows your mouse, circles it when you stop, sheds sparks when you move fast, turns gold over things you can click, and sits right on the cursor when a fullscreen game hides the pointer.

No installer, no admin, no dependencies beyond the .NET Framework that ships with Windows.

## Download

Grab **FairyCursor.zip** from the [latest release](../../releases/latest), unzip it anywhere and double-click `FairyCursor.exe`.

## What it does

- **Follows the pointer.** Flies a step behind on a spring while you move, circles the pointer when it rests, tilts with its speed, and leaves a little trail of sparks. Click for a sparkle burst.
- **Turns gold over clickable things.** Hover a link, button, tab, checkbox, menu item or list entry and the blue fairy cross-fades to gold (0.28s, same timing as the site). Move off and it fades back to blue. Uses the OS hand cursor plus UI Automation hit-testing, so it works in browsers, Electron apps and native Win32/WinUI apps.
- **Works over fullscreen games.** When an app hides the operating-system cursor (as fullscreen games do on click), the fairy glues itself to the cursor point so you can still see where it is. It also re-asserts topmost so a game that claims topmost does not bury it.
- **Tray icon.** A blue dot lives in the notification area while it runs. Right-click (or left-click) it for:
  - **Size**: Small 75%, Normal 100%, Large 125%, Larger 150%, Huge 200%. Changes live and is remembered for next launch.
  - **Start with Windows**: toggle.
  - **Quit**.
- **Startup toast** that you can dismiss.
- **Click-through and topmost.** It never steals focus, never blocks clicks, and does not touch your normal mouse pointer.

## Controls inside the app

| Thing | What it does |
|---|---|
| Right-click tray icon | Size, Start with Windows, Quit |
| `FairyCursor.exe --scale=1.5` | Start at a custom size (0.4 to 3, default 1.0) |
| `HKCU\Software\Bottswick\FairyCursor\Scale` | Saved size from the tray menu |

## Requirements

- Windows 10 or 11, 64-bit
- .NET Framework 4.x (already present on every supported Windows)

Tested on Windows 10 Pro 19045 with two monitors (2560x1600 and 1920x1080 at 100% scaling).

## Build from source

Everything is one C# file. The stock Windows compiler is all it needs:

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

## How it works

- A single per-pixel-alpha layered window (`UpdateLayeredWindow`) drawn each frame with GDI+ at ~64 fps. The particle motion, wing flap, glow breathing, cross-fade timing, and colors are ported from the JavaScript on triforceproject.com.
- Clickable detection runs on a worker thread: `GetCursorInfo` catches the hand cursor, and `AutomationElement.FromPoint` catches native controls. Only concrete control types count, so generic panes and scrollbars do not make whole windows gold.
- Hidden-cursor mode uses `GetCursorInfo`'s `CURSOR_SHOWING` flag: no visible pointer means the fairy rides at the exact cursor position.

## Known limits

- If a game locks or recenters the OS cursor for raw-input mouse look, the marker can only follow where Windows reports the cursor. Full crosshair tracking in those games is not implemented.
- Exclusive fullscreen (not borderless) games can hide all topmost overlays; the game has to be running in windowed/borderless fullscreen for any overlay to show.
- Hot detection depends on the app exposing UI Automation or setting the hand cursor.

## Credits and license

The fairy, its wings, colors and motion come from the [Triforce Project](https://triforceproject.com/) website. All credit for the design goes to them. This is an unofficial fan companion, not affiliated with Triforce.

The code in this repository is licensed under the GNU General Public License v3.0 (see [LICENSE](LICENSE)).
