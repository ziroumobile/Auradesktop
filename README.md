# Auradesktop

Auradesktop is a desktop enhancement tool for Windows featuring a top Menu Bar, Dynamic Island, Dock, Desktop Widgets, and a Settings panel.

![Menu Bar Tool Menu](docs/images/menu.png)

![Dark Theme](docs/images/theme-dark.jpg)

![Gaussian Blur Theme](docs/images/theme-gaussian.jpg)

![Liquid Glass - Dark Theme](docs/images/theme-glass-dark.jpg)

![Liquid Glass - White Theme](docs/images/theme-glass-white.jpg)

![Dynamic Island Media Playback](docs/images/media-island.png)

## System Requirements

- **OS**: Windows
- **Runtime**: Microsoft Edge WebView2 Runtime (Evergreen). The installer checks for and installs it automatically (internet connection required); Windows 11 usually has it preinstalled.

## Installation

1. Download `Auradesktop-Setup-<version>.exe` from the [latest release](https://github.com/ziroumobile/Auradesktop/releases/tag/latest) and run it to install.
2. If WebView2 Runtime is not installed on your PC, the installer will automatically download and install it (internet connection required). If installation fails, a manual download link will be shown.
3. Alternatively, download and run `Auradesktop.exe` directly without installing.
4. If Windows SmartScreen shows a warning, click "More info" → "Run anyway". The app is currently unsigned.

## Basic Usage

- **Menu Bar** (top edge of the screen): Shows the active app name on the left, and media controls, volume, network, battery, performance monitor, screenshot, and privacy indicator on the right. Click the clock to open the Notification Center.
- **Privacy Indicator**: Lights up in different colors when the microphone, camera, or screen is in use. Click it to see which app is using them.
- **Dynamic Island** (top center of the screen): Displays currently playing media; click to expand for play, pause, previous, and next controls.
- **Dock** (screen edge): Auto-hides by default and slides out when you move the cursor to the screen edge; click an icon to open or switch to an app.
- **Desktop Widgets**: Clock, weather, performance rings, music, calendar, to-do list, and countdowns. Drag to reposition and right-click to change size. Disabled by default—enable them in Settings.
- **Settings**: Open from the system tray or the Menu Bar to configure the Menu Bar, Dynamic Island, Dock, Widgets, Taskbar, and General options (language, launch at startup, check for updates).

## Adding Apps to the Dock

- **From the Windows taskbar**: find the app in the Start menu, right-click it and choose **Pin to taskbar**. It appears in the Dock a few seconds later (with taskbar sync on; reordering the Dock by hand turns sync off in version 0.2.5).
- **Keep in Dock** (next release): while the app is running, right-click its Dock icon and choose **Keep in Dock**.
- **Drag and drop** (next release): drag an app or shortcut onto the Dock. This does not work when Auradesktop runs as administrator, because Windows blocks it.
- The Dock cannot pin apps to the Windows taskbar: Windows provides no supported way to do that.

## Notifications (Known Limitations)

- The Notification Center **may not display every notification**; some notifications might not appear in Auradesktop.
- Notification content shown in Auradesktop **may differ from** the Windows Notification Center. Treat the Windows Notification Center as the source of truth.
- If notifications are missing or inconsistent, make sure the feature is enabled in Settings and feel free to report an issue.

## Updates

Go to **Settings → General → Check Updates**. When a new version is available, click **Download & Restart**.

## Reporting Issues

Please report bugs or suggestions in [Issues](https://github.com/ziroumobile/Auradesktop/issues), including steps to reproduce, expected behavior, and actual behavior.

## Release Files

- `Auradesktop-Setup-*.exe`: Installer package. Download the latest version.
- `Auradesktop.exe`: Main executable (used by the built-in updater).
- `latest.json`: Version manifest used by the app to check for updates.

## License

Released under the [MIT License](LICENSE).
