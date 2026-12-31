<div align="center">

# Auradesktop

[English](README.md) · **繁體中文** · [简体中文](README.zh-CN.md) · [日本語](README.ja.md) · [한국어](README.ko.md)

**給 Windows 的 macOS 風格桌面：選單列、靈動島、Dock、開始面板、搜尋、小工具、動態桌布與音樂播放器。**

[**下載最新版**](https://github.com/ziroumobile/Auradesktop/releases/tag/latest) · [回報問題](https://github.com/ziroumobile/Auradesktop/issues)

<img src="docs/images/v029-liquid-dark.webp" alt="Auradesktop" width="100%">

</div>

## 功能

| | |
|---|---|
| **選單列** | 目前程式名稱、媒體、音量、網路、電池、效能、截圖、隱私指示燈與通知中心；最左端可顯示桌面。 |
| **靈動島 / 瀏海** | 播放控制、搜尋、進行中的計時器或碼錶；浮動島或 iPhone 瀏海兩種樣式。音樂與計時器可分成兩個泡泡同時顯示。 |
| **通知與勿擾** | 新通知以橫幅出現在右上角；開啟勿擾模式後不再跳出，仍保留在通知中心。 |
| **Dock** | 跟隨工作列釘選、保留自訂順序，可自動隱藏、設定全螢幕行為。 |
| **開始面板** | 釘選、最近使用與全部程式，附搜尋，可取代 Windows 開始功能表。 |
| **搜尋** | 從選單列或靈動島找程式、系統設定、檔案與網頁。 |
| **播放器** | 旋轉封面、同步歌詞、播放與音量控制、全螢幕檢視。 |
| **小工具** | 時鐘、天氣、效能圓環、音樂、月曆、待辦、倒數日、計時器與碼錶、照片、電源按鍵、資料夾。 |
| **動態桌布** | 影片與照片桌布，可套用單一或全部螢幕，調整速度、音量與各螢幕亮度。 |
| **Alt+Tab** | 跟隨目前主題的視窗切換畫面（選用）。 |
| **主題** | 深色、白色、高斯模糊、黑玻璃、白玻璃、液態玻璃（深色與白色）。 |

## 主題

| 深色 | 白色 |
|---|---|
| <img src="docs/images/v029-dark.webp" alt="深色"> | <img src="docs/images/v029-white.webp" alt="白色"> |

| 液態玻璃（深色） | 液態玻璃（白色） |
|---|---|
| <img src="docs/images/v029-liquid-dark.webp" alt="液態玻璃（深色）"> | <img src="docs/images/v029-liquid-white.webp" alt="液態玻璃（白色）"> |

| 黑玻璃 | 白玻璃 |
|---|---|
| <img src="docs/images/v029-black-glass.webp" alt="黑玻璃"> | <img src="docs/images/v029-white-glass.webp" alt="白玻璃"> |

**高斯模糊**

<img src="docs/images/theme-blur.webp" alt="高斯模糊" width="100%">

## 開始面板

<img src="docs/images/start.webp" alt="開始面板" width="100%">

- 在設定中開啟：單按 **Win** 鍵，或按 Dock 上的開始按鈕。
- Win 組合鍵照常使用；遊戲與全螢幕時保留 Windows 開始功能表。

## 動態桌布

<img src="docs/images/release-0.2.8.webp" alt="動態桌布" width="100%">

- 在 **設定 → 動態桌布** 匯入影片（MP4、WebM、MKV、MOV、AVI、M4V）、照片或 Wallpaper Engine 影片資料夾。
- 可選擇螢幕、填滿模式、播放速度、音量與各螢幕亮度。
- 全螢幕或視窗最大化時可自動暫停。

## 計時器與碼錶

<img src="docs/images/timer.webp" alt="計時器與碼錶" width="100%">

- 從計時器小工具啟動，靈動島會顯示進行中的那一個。
- 長按靈動島可展開小卡，暫停或停止。
- 計時結束後鈴聲持續，直到你取消。

## 搜尋

<img src="docs/images/search.webp" alt="搜尋" width="100%">

- 按選單列的放大鏡，或在靈動島／瀏海上下滑、捲動即可開啟。
- 輸入即可找程式、系統設定、檔案、資料夾或搜尋網路。
- **↑ / ↓** 選擇、**Enter** 開啟、**Esc** 關閉。

## 播放器

<img src="docs/images/player.webp" alt="播放器" width="100%">

<img src="docs/images/player-vinyl.webp" alt="播放器" width="100%">

歌詞查詢順序：QQ 音樂、網易雲音樂、酷狗、LRCLIB，只會送出歌名、歌手與長度。QQ 音樂、網易雲與酷狗使用非官方介面，隨時可能失效。

## 靈動島與選單

| 靈動島播放控制 | 選單列選單 |
|---|---|
| <img src="docs/images/media-island.png" alt="靈動島播放控制"> | <img src="docs/images/menu.png" alt="選單列選單" width="300"> |

## 安裝

**需求：** Windows 與 Microsoft Edge WebView2 Runtime（Windows 11 通常已內建）。

1. 到[最新版](https://github.com/ziroumobile/Auradesktop/releases/tag/latest)下載 `Auradesktop-Setup-<版本>.exe` 執行；缺 WebView2 時安裝程式會下載（需要網路）。
2. 或下載 `Auradesktop.exe` 直接執行，不用安裝。
3. 若 Windows SmartScreen 警告，按 **其他資訊** → **仍要執行**。程式目前沒有簽章。

**更新：** 設定 → 一般 → 檢查更新，再按 **下載並重新啟動**。

## 使用方式

- 啟動後上方是選單列，中間是靈動島，螢幕邊緣是 Dock。
- 從系統匣圖示或選單列圖示開啟 **設定**，在 **一般** 選主題和語言。
- 重新啟動：選單列最左端選單 → **Restart Auradesktop**。
- **Dock：** 右鍵執行中的程式可選 **保留在 Dock**；也能拖放程式或捷徑（以系統管理員執行時 Windows 會阻擋）。
- **小工具：** 預設關閉；拖曳移動、右鍵調整大小，可鎖定位置。

## 已知限制

- 通知中心可能漏掉通知或與 Windows 不同，請以 Windows 通知中心為準。
- 部分歌曲的歌詞可能載入失敗。
- RivaTuner（MSI Afterburner 附帶）可能讓網頁引擎當機；請在 RTSS 中把 `msedgewebview2.exe` 的偵測等級設為 None。

## 授權

[GNU Affero General Public License v3.0](LICENSE)。授權變更前發布的版本仍適用 MIT 授權。
