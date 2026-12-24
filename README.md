<p align="center"><img width="112" height="112" alt="Tiling11" src="assets/tiling11.png" /></p>

<h1 align="center">Tiling11</h1>

<p align="center">Lightweight automatic window tiling for Windows 11.</p>

<p align="center">
<a href="../../actions/workflows/build.yml"><img alt="Build" src="https://github.com/Kennyl4d/Tiling11/actions/workflows/build.yml/badge.svg?branch=main"></a>
</p>

Tiling11 arranges your windows automatically when you open, close, minimize or move them. It adds no bars, docks or panels on top of your windows and does not try to imitate Linux tiling desktops: it just tiles.

## Features

- **Automatic tiling** on every monitor, with ten layouts: Spiral, Spiral with the main window on the right, Fibonacci spiral, Main area and stack, Main area on the right, Main area on top, Centered main area, Columns, Rows, Grid.
- **Smooth animations** synchronized with the display refresh, with the same deceleration curve as Windows (adjustable duration, can be turned off). New windows are placed before they appear, so the Windows open animation plays undisturbed.
- **Adjustable gap between windows and screen margins**, automatically scaled with display scaling (100%, 125%, 150%…).
- **Room for large windows**: windows that cannot be made small enough for their position (Steam, for example) automatically take the smallest position they fit in; if there is none, the most similar layout with enough room is used while it is needed. Can be turned off.
- **Resize side by side**: drag the edge between two windows and both are resized together, live, like Windows snap groups. "Rearrange windows" restores the layout sizes.
- **Swap windows by dragging**: drop a window onto another one to swap them; while you drag, the other windows already show where everything will go. Works across monitors too.
- **Keyboard shortcuts**, all configurable in the settings. The defaults use Ctrl + Win + Alt, a combination Windows does not use:

  | Action | Default shortcut |
  |---|---|
  | Pause or resume tiling | Ctrl + Win + Alt + T |
  | Next / previous layout | Ctrl + Win + Alt + → / ← |
  | Move the active window to the previous / next position | Ctrl + Win + Alt + ↑ / ↓ |
  | Swap the active window with the main window | Ctrl + Win + Alt + Enter |
  | Enlarge / shrink the main area | Ctrl + Win + Alt + Page Up / Page Down |
  | Float or tile the active window | Ctrl + Win + Alt + F |
  | Rearrange windows | Ctrl + Win + Alt + R |
  | Open settings | Ctrl + Win + Alt + S |

  Shortcuts are registered with Windows (no keyboard hook): Tiling11 does nothing until one is pressed.
- **Taskbar**: compatible with every standard Windows 11 taskbar setting.
  - With **"Automatically hide the taskbar"** a thin strip stays free on its edge (2 px, adjustable): the taskbar appears as usual when you move the pointer to the bottom and opens above the windows, never under them.
  - With an always-visible taskbar, **default or small**, windows stop exactly above it: the space is read from Windows, so every setting change is applied immediately.
  - Tiling11 never changes the stacking order (z-order) of windows and never makes them "always on top".
- **Games**: while a game, video or presentation fills the screen and is in front, Tiling11 stops arranging windows and does no work at all until you leave it. Windowed games are recognized through the Xbox Game Bar game database (the list Windows uses for Game Mode) and by game engine (Unity, Unreal, Source, CryEngine…) and are never moved, while launchers and tools such as the Steam client are tiled like any other app.
- **Anti-cheat friendly**: Tiling11 never injects code into other processes, never reads their memory and never simulates input. It only receives standard window notifications from Windows and reads a process's executable path with the same limited right Task Manager uses.
- **Excluded apps**: choose programs that are never tiled.
- **Automatic floating windows**: dialogs, non-resizable windows, popups, always-on-top windows and apps running as administrator stay floating.
- **Virtual desktops**: each desktop is tiled separately and window order is kept when you switch desktops.
- **Automatic updates**: Tiling11 checks GitHub once a day and updates itself in the background, without opening the installer (can be turned off). From the About page you can also check for and install updates with one click. The download is verified against the SHA-256 checksum published with the release.
- **Automatic language**: follows the Windows display language. Supported languages: English, Italian, Czech, German, Spanish, French, Japanese, Korean, Polish, Portuguese (Brazil), Russian, Turkish, Simplified Chinese and Traditional Chinese. Any other language falls back to English.

## Lightweight by design

Tiling11 is split into two programs:

| Component | Technology | Runs | Memory |
|---|---|---|---|
| `Tiling11.exe` (engine) | native C++ / Win32 | always | a few MB |
| `Tiling11.Settings.exe` (settings) | WinUI 3 | only while the settings window is open | exits completely when you close the window |

The engine does not poll: it wakes up only when Windows reports an event (a window opened, closed, moved…), so it uses no CPU while idle. Animations run on a thread that sleeps until something has to move. CI measures the engine's memory on every build and fails if it exceeds 50 MB.

## Installation

1. Download `Tiling11-x.y.z-Setup.exe` from [Releases](../../releases/latest).
2. Run it: it installs for the current user and does not ask for administrator rights.
3. The settings open on first start. Tiling11 starts with Windows (can be turned off).

A portable version (`Tiling11-x.y.z-Portable.zip`) is also available.

**Requirements:** Windows 11, 64-bit.

## Usage

- **Notification area icon**: click to open the settings, right-click for *Rearrange windows now*, *Pause tiling* and *Exit*.
- **Settings**: start Tiling11 again from the Start menu (works even when the icon is hidden).
- Changes in the settings apply immediately, there is no Save button.

Settings are stored in `%APPDATA%\Tiling11\settings.ini`.

## Building

CI ([build.yml](.github/workflows/build.yml)) builds everything on Windows and publishes a release whenever the `VERSION` file changes.

Requirements: Visual Studio 2022 (C++ desktop workload), .NET SDK 10, Python 3, Inno Setup 6.

```bat
python tools\generate.py
cd engine && rc /fo ..\engine.res engine.rc && cd ..
mkdir out
cl /std:c++17 /O1 /MT /EHsc /utf-8 /Fe:out\Tiling11.exe engine\*.cpp engine.res /link /MANIFEST:NO /SUBSYSTEM:WINDOWS user32.lib shell32.lib dwmapi.lib winhttp.lib advapi32.lib shcore.lib gdi32.lib ole32.lib comctl32.lib uuid.lib
dotnet publish settings\Tiling11.Settings.csproj -c Release -r win-x64 -p:Platform=x64 -o out\settings
ISCC /DAppVersion=1.0.0 installer\Tiling11.iss
```

- Translations live in [i18n/translations.json](i18n/translations.json); `tools/generate.py` generates the files for the engine and the settings app and checks that every language has every string.
- To publish a new version: update `VERSION`, add its notes to [CHANGELOG.md](CHANGELOG.md), run `python tools/generate.py` and push to `main`.

## License

GNU General Public License, version 3 only (GPL-3.0-only). See [LICENSE](LICENSE).

## Author

**KENNY**
