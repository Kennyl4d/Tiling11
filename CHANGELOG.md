# Changelog

All notable changes to Tiling11. Each section becomes the notes of the matching GitHub release.

## 1.2.0

Keyboard shortcuts.

- New Keyboard shortcuts page in the settings: every shortcut can be changed, removed or restored to its default.
- Default shortcuts use Ctrl + Win + Alt, a combination Windows does not use:
  - Ctrl + Win + Alt + T: pause or resume tiling.
  - Ctrl + Win + Alt + Right / Left: next / previous layout.
  - Ctrl + Win + Alt + Up / Down: move the active window to the previous / next position.
  - Ctrl + Win + Alt + Enter: swap the active window with the main window.
  - Ctrl + Win + Alt + Page Up / Page Down: enlarge / shrink the main area.
  - Ctrl + Win + Alt + F: float the active window (centered on its monitor) or put it back in the layout.
  - Ctrl + Win + Alt + R: rearrange windows.
  - Ctrl + Win + Alt + S: open the settings.
- Shortcuts reserved by Windows, combinations that type characters with AltGr and duplicates are refused; shortcuts already taken by another app are pointed out.
- Shortcuts are registered with Windows, without any keyboard hook: Tiling11 still uses no CPU until a shortcut is pressed.

## 1.1.0

New layouts, live resizing of side-by-side windows and smoother animations.

- Five new layouts: Spiral with the main window on the right, Fibonacci spiral, Main area on the right, Main area on top and Centered main area (main window in the middle, the other windows in columns on both sides).
- Drag the edge between two windows to resize both at the same time, with live preview, like Windows snap groups. "Rearrange windows" restores the layout sizes.
- While dragging a window onto another one, the other windows show the swap live before you drop it. Swapping also works across monitors.
- Smoother animations: frames are timed to the display refresh with the Windows deceleration curve, and slow apps are no longer flooded with moves.
- New windows are placed before they appear, so their opening animation is no longer disturbed (File Explorer glitch fixed).
- Gap and margin changes of a single pixel are now applied.
- Better window detection: the Steam client and tools installed in game folders (such as Low Spec Experience) are now tiled; games are recognized through the Xbox Game Bar game database and by game engine.
- Tiling11 stops listening to window events while a game or full-screen app is in front and while tiling is paused, so it does no work at all during play.
- Game processes are never queried beyond their executable path.
- Automatic updates are installed even while tiling is paused (never while a game is in front).
- Build pipeline updated to GitHub Actions running on Node.js 24.

## 1.0.0

First release.

- Automatic tiling on every monitor with five layouts: Spiral, Main area and stack, Columns, Rows and Grid.
- Smooth window animations synchronized with the display refresh.
- Adjustable gap between windows, screen margins and main area size, scaled with display scaling.
- Swap windows by dragging one onto another; resize the main window to change the main area size.
- Full support for the Windows 11 taskbar: auto-hide, default and small sizes.
- Tiling pauses during full-screen games, videos and presentations; windowed games are detected and never moved.
- Excluded apps list; dialogs, popups, non-resizable and always-on-top windows stay floating.
- Virtual desktops are tiled separately and keep their window order.
- WinUI 3 settings app in the Windows 11 style.
- Silent automatic updates from GitHub releases, verified with SHA-256 checksums.
- Available in 14 languages, following the Windows display language with English as fallback.
