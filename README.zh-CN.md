<div align="center">

# Auradesktop

[English](README.md) · [繁體中文](README.zh-TW.md) · **简体中文** · [日本語](README.ja.md) · [한국어](README.ko.md)

**给 Windows 的 macOS 风格桌面：菜单栏、灵动岛、Dock、开始面板、搜索、小组件、动态壁纸与音乐播放器。**

[**下载最新版**](https://github.com/ziroumobile/Auradesktop/releases/tag/latest) · [反馈问题](https://github.com/ziroumobile/Auradesktop/issues)

<img src="docs/images/v029-liquid-dark.webp" alt="Auradesktop" width="100%">

</div>

## 功能

| | |
|---|---|
| **菜单栏** | 当前程序名称、媒体、音量、网络、电池、性能、截图、隐私指示灯与通知中心；最左端可显示桌面。 |
| **灵动岛 / 刘海** | 播放控制、搜索、进行中的计时器或秒表；浮动岛或 iPhone 刘海两种样式。音乐与计时器可分成两个气泡同时显示。 |
| **通知与勿扰** | 新通知以横幅出现在右上角；开启勿扰模式后不再弹出，仍保留在通知中心。 |
| **Dock** | 跟随任务栏固定项、保留自定义顺序，可自动隐藏、设置全屏行为。 |
| **开始面板** | 固定、最近使用与全部程序，带搜索，可取代 Windows 开始菜单。 |
| **搜索** | 从菜单栏或灵动岛查找程序、系统设置、文件与网页。 |
| **播放器** | 旋转封面、同步歌词、播放与音量控制、全屏查看。 |
| **小组件** | 时钟、天气、性能圆环、音乐、日历、待办、倒数日、计时器与秒表、照片、电源按键、文件夹。 |
| **动态壁纸** | 视频与照片壁纸，可应用到单个或全部屏幕，调整速度、音量与各屏幕亮度。 |
| **Alt+Tab** | 跟随当前主题的窗口切换界面（可选）。 |
| **主题** | 深色、白色、高斯模糊、黑玻璃、白玻璃、液态玻璃（深色与白色）。 |

## 主题

| 深色 | 白色 |
|---|---|
| <img src="docs/images/v029-dark.webp" alt="深色"> | <img src="docs/images/v029-white.webp" alt="白色"> |

| 液态玻璃（深色） | 液态玻璃（白色） |
|---|---|
| <img src="docs/images/v029-liquid-dark.webp" alt="液态玻璃（深色）"> | <img src="docs/images/v029-liquid-white.webp" alt="液态玻璃（白色）"> |

| 黑玻璃 | 白玻璃 |
|---|---|
| <img src="docs/images/v029-black-glass.webp" alt="黑玻璃"> | <img src="docs/images/v029-white-glass.webp" alt="白玻璃"> |

**高斯模糊**

<img src="docs/images/theme-blur.webp" alt="高斯模糊" width="100%">

## 开始面板

<img src="docs/images/start.webp" alt="开始面板" width="100%">

- 在设置中开启：单按 **Win** 键，或点击 Dock 上的开始按钮。
- Win 组合键照常使用；游戏与全屏时保留 Windows 开始菜单。

## 动态壁纸

<img src="docs/images/release-0.2.8.webp" alt="动态壁纸" width="100%">

- 在 **设置 → 动态壁纸** 导入视频（MP4、WebM、MKV、MOV、AVI、M4V）、照片或 Wallpaper Engine 视频文件夹。
- 可选择屏幕、填充模式、播放速度、音量与各屏幕亮度。
- 全屏或窗口最大化时可自动暂停。

## 计时器与秒表

<img src="docs/images/timer.webp" alt="计时器与秒表" width="100%">

- 从计时器小组件启动，灵动岛会显示进行中的那一个。
- 长按灵动岛可展开小卡片，暂停或停止。
- 计时结束后铃声持续，直到你取消。

## 搜索

<img src="docs/images/search.webp" alt="搜索" width="100%">

- 点击菜单栏的放大镜，或在灵动岛／刘海上下滑、滚动即可打开。
- 输入即可查找程序、系统设置、文件、文件夹或搜索网络。
- **↑ / ↓** 选择、**Enter** 打开、**Esc** 关闭。

## 播放器

<img src="docs/images/player.webp" alt="播放器" width="100%">

<img src="docs/images/player-vinyl.webp" alt="播放器" width="100%">

歌词查询顺序：QQ 音乐、网易云音乐、酷狗、LRCLIB，只会发送歌名、歌手与时长。QQ 音乐、网易云与酷狗使用非官方接口，随时可能失效。

## 灵动岛与菜单

| 灵动岛播放控制 | 菜单栏菜单 |
|---|---|
| <img src="docs/images/media-island.png" alt="灵动岛播放控制"> | <img src="docs/images/menu.png" alt="菜单栏菜单" width="300"> |

## 安装

**需求：** Windows 与 Microsoft Edge WebView2 Runtime（Windows 11 通常已内置）。

1. 到[最新版](https://github.com/ziroumobile/Auradesktop/releases/tag/latest)下载 `Auradesktop-Setup-<版本>.exe` 运行；缺少 WebView2 时安装程序会下载（需要网络）。
2. 或下载 `Auradesktop.exe` 直接运行，无需安装。
3. 如果 Windows SmartScreen 发出警告，点击 **更多信息** → **仍要运行**。程序目前没有签名。

**更新：** 设置 → 通用 → 检查更新，再点击 **下载并重新启动**。

## 使用方法

- 启动后上方是菜单栏，中间是灵动岛，屏幕边缘是 Dock。
- 从系统托盘图标或菜单栏图标打开 **设置**，在 **通用** 选择主题和语言。
- 重新启动：菜单栏最左端菜单 → **Restart Auradesktop**。
- **Dock：** 右键运行中的程序可选择 **保留在 Dock**；也能拖放程序或快捷方式（以管理员身份运行时 Windows 会阻止）。
- **小组件：** 默认关闭；拖动移动、右键调整大小，可锁定位置。

## 已知限制

- 通知中心可能漏掉通知或与 Windows 不同，请以 Windows 通知中心为准。
- 部分歌曲的歌词可能加载失败。
- RivaTuner（MSI Afterburner 附带）可能导致网页引擎崩溃；请在 RTSS 中把 `msedgewebview2.exe` 的检测级别设为 None。

## 许可

[GNU Affero General Public License v3.0](LICENSE)。许可变更前发布的版本仍适用 MIT 许可。
