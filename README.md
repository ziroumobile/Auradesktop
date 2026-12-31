<div align="center">

# Auradesktop

**English** · [繁體中文](README.zh-TW.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md) · [한국어](README.ko.md)

**A macOS-style desktop for Windows: Menu Bar, Dynamic Island, Dock, Start panel, Search, Widgets, Live wallpaper and a music Player.**

[**Download the latest release**](https://github.com/ziroumobile/Auradesktop/releases/tag/latest) · [Report an issue](https://github.com/ziroumobile/Auradesktop/issues)

<img src="docs/images/v029-liquid-dark.webp" alt="Auradesktop" width="100%">

</div>

## Features

| | |
|---|---|
| **Menu Bar** | Active app name, media, volume, network, battery, performance, screenshot, privacy indicator and Notification Center. A show-desktop corner sits at the far left. |
| **Dynamic Island / Notch** | Now playing with controls, search, and a running timer or stopwatch, as a floating island or an iPhone-style notch. Music and timer can show side by side as two bubbles. |
| **Notifications & Do Not Disturb** | New notifications appear as a banner in the top corner. With Do Not Disturb on they stay quiet and are still kept in Notification Center. |
| **Dock** | Follows your taskbar pins, keeps your own order, optional auto-hide and full-screen behaviour. |
| **Start panel** | Pinned, recent and all apps with search, in place of the Windows Start menu. |
| **Search** | Apps, system settings, files and the web, from the Menu Bar or the Dynamic Island. |
| **Player** | Spinning cover, synced lyrics, playback and volume controls, full-screen view. |
| **Widgets** | Clock, weather, performance rings, music, calendar, to-do list, countdowns, timer and stopwatch, photos, power buttons and folders. |
| **Live wallpaper** | Video and photo wallpapers on one or all displays, with speed, volume and per-display brightness. |
| **Alt+Tab** | Optional window switcher that follows the current theme. |
| **Themes** | Dark, White, Gaussian Blur, Black glass, White glass, Liquid Glass (dark and white). |

## Themes

| Dark | White |
|---|---|
| <img src="docs/images/v029-dark.webp" alt="Dark"> | <img src="docs/images/v029-white.webp" alt="White"> |

| Liquid Glass (dark) | Liquid Glass (white) |
|---|---|
| <img src="docs/images/v029-liquid-dark.webp" alt="Liquid Glass (dark)"> | <img src="docs/images/v029-liquid-white.webp" alt="Liquid Glass (white)"> |

| Black glass | White glass |
|---|---|
| <img src="docs/images/v029-black-glass.webp" alt="Black glass"> | <img src="docs/images/v029-white-glass.webp" alt="White glass"> |

**Gaussian Blur**

<img src="docs/images/theme-blur.webp" alt="Gaussian Blur" width="100%">

## Start panel

<img src="docs/images/start.webp" alt="Start panel" width="100%">

- Turn it on in Settings: open it with the **Win** key alone, or from the Start button on the Dock.
- Win key combinations keep working, and games and full-screen apps keep the Windows Start menu.

## Live wallpaper

<img src="docs/images/release-0.2.8.webp" alt="Live wallpaper" width="100%">

- Import videos (MP4, WebM, MKV, MOV, AVI, M4V), photos or Wallpaper Engine video folders in **Settings → Live wallpaper**.
- Choose the displays, fit mode, playback speed, volume and the brightness of each display.
- It can pause by itself in full screen or when a window is maximised.

## Timer and stopwatch

<img src="docs/images/timer.webp" alt="Timer and stopwatch" width="100%">

- Start them from the timer widget; the Dynamic Island shows the one that is running.
- Press and hold the island to open its card and pause or stop it.
- When a timer ends, it keeps ringing until you dismiss it.

## Search

<img src="docs/images/search.webp" alt="Search" width="100%">

- Open it with the magnifier on the Menu Bar, or swipe or scroll down on the Dynamic Island / notch.
- Type to find apps, system settings, files and folders, or search the web.
- **↑ / ↓** to choose, **Enter** to open, **Esc** to close.

## Player

<img src="docs/images/player.webp" alt="Player" width="100%">

<img src="docs/images/player-vinyl.webp" alt="Player" width="100%">

Lyrics are looked up in this order: QQ Music, NetEase Cloud Music, Kugou, LRCLIB. Only the song title, artist and length are sent. QQ Music, NetEase and Kugou are accessed through unofficial interfaces and may stop working at any time.

## Island and menu

| Dynamic Island media playback | Menu Bar menu |
|---|---|
| <img src="docs/images/media-island.png" alt="Dynamic Island media playback"> | <img src="docs/images/menu.png" alt="Menu Bar menu" width="300"> |

## Installation

**Requirements:** Windows with the Microsoft Edge WebView2 Runtime (usually preinstalled on Windows 11).

1. Download `Auradesktop-Setup-<version>.exe` from the [latest release](https://github.com/ziroumobile/Auradesktop/releases/tag/latest) and run it. If WebView2 is missing, the installer downloads it (internet connection required).
2. Or download `Auradesktop.exe` and run it directly without installing.
3. If Windows SmartScreen shows a warning, click **More info** → **Run anyway**. The app is currently unsigned.

**Updating:** Settings → General → Check Updates, then **Download & Restart**.

## Usage

- The Menu Bar appears at the top, the Dynamic Island in the middle of it, and the Dock at the screen edge.
- Open **Settings** from the tray icon or the Menu Bar logo, and pick a theme and language under **General**.
- To restart, open the menu at the left end of the Menu Bar and choose **Restart Auradesktop**.
- **Dock:** right-click a running app for **Keep in Dock**, or drag an app or shortcut onto it (Windows blocks this when running as administrator).
- **Widgets:** off by default. Drag to move, right-click to resize, or lock their position.

## Known limitations

- The Notification Center can miss notifications or differ from Windows. Treat the Windows Notification Center as the source of truth.
- Lyrics for some songs may fail to load.
- RivaTuner (bundled with MSI Afterburner) can crash the web engine; in RTSS set the detection level of `msedgewebview2.exe` to None.

## License

[GNU Affero General Public License v3.0](LICENSE). Versions published before this change remain available under the MIT License.
