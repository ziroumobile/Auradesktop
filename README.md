<div align="center">

# Auradesktop

**A macOS-style desktop for Windows: Menu Bar, Dynamic Island, Dock, Widgets and a music Player.**

[**Download the latest release**](https://github.com/ziroumobile/Auradesktop/releases/tag/latest) · [Report an issue](https://github.com/ziroumobile/Auradesktop/issues)

<img src="docs/images/desktop.webp" alt="Auradesktop with the notch, menu bar and desktop widgets" width="100%">

</div>

## Features

| | |
|---|---|
| **Menu Bar** | Active app name, media, volume, network, battery, performance, screenshot, privacy indicator and Notification Center. A show-desktop corner sits at the far left. |
| **Dynamic Island / Notch** | Now playing with controls and pull-down search, as a floating island or an iPhone-style notch. |
| **Dock** | Follows your taskbar pins, keeps your own order, optional auto-hide and full-screen behaviour. |
| **Player** | Spinning cover, synced lyrics, playback and volume controls, full-screen view. |
| **Widgets** | Clock, weather, performance rings, music, calendar, to-do list and countdowns. |
| **Themes** | Dark, Gaussian Blur, Liquid Glass (dark and white). |

## Player

<img src="docs/images/player.webp" alt="Full-screen player with synced lyrics" width="100%">

Lyrics are looked up in this order: QQ Music, NetEase Cloud Music, Kugou, LRCLIB. Only the song title, artist and length are sent. QQ Music, NetEase and Kugou are accessed through unofficial interfaces and may stop working at any time.

## Screenshots

**Dark theme**

<img src="docs/images/theme-dark.jpg" alt="Dark theme with Settings" width="100%">

| Liquid Glass (dark) | Liquid Glass (white) |
|---|---|
| <img src="docs/images/theme-glass-dark.jpg" alt="Liquid Glass dark theme"> | <img src="docs/images/theme-glass-white.jpg" alt="Liquid Glass white theme"> |

| Dynamic Island | Menu |
|---|---|
| <img src="docs/images/media-island.png" alt="Dynamic Island media playback"> | <img src="docs/images/menu.png" alt="Menu Bar menu" width="300"> |

## Installation

**Requirements:** Windows with the Microsoft Edge WebView2 Runtime (usually preinstalled on Windows 11).

1. Download `Auradesktop-Setup-<version>.exe` from the [latest release](https://github.com/ziroumobile/Auradesktop/releases/tag/latest) and run it. If WebView2 is missing, the installer downloads it (internet connection required).
2. Or download `Auradesktop.exe` and run it directly without installing.
3. If Windows SmartScreen shows a warning, click **More info** → **Run anyway**. The app is currently unsigned.

**Updating:** Settings → General → Check Updates, then **Download & Restart**.

## Usage

- **Settings** opens from the system tray or the Menu Bar.
- **Widgets** are off by default. Turn them on in Settings, drag to move, right-click to resize.
- **Privacy indicator** lights up when the microphone, camera or screen is in use; click it to see which app.

### Adding apps to the Dock

- **Pin to the Windows taskbar** (Start menu → right-click → **Pin to taskbar**). The app appears in the Dock.
- **Keep in Dock:** right-click a running app in the Dock.
- **Drag and drop** an app or shortcut onto the Dock. Windows blocks this when Auradesktop runs as administrator.
- The Dock cannot pin apps to the Windows taskbar: Windows provides no supported way to do that.

## Known limitations

- Notifications may behave incorrectly: the Notification Center can miss some or show different content from Windows. Treat the Windows Notification Center as the source of truth.
- Lyrics for some songs may fail to load in the Player.

## License

[GNU Affero General Public License v3.0](LICENSE). Versions published before this change remain available under the MIT License.
