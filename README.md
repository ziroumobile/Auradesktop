# Auradesktop

Auradesktop 是一個 Windows 桌面增強工具：上方選單列、靈動島、Dock、桌面小工具和控制介面。

![選單列工具選單](docs/images/menu.png)

![控制介面](docs/images/control-panel.webp)

![靈動島音樂播放](docs/images/media-island.png)

## 系統需求

- **作業系統**：Windows
- **軟體**：Microsoft Edge WebView2 Runtime（Evergreen）。安裝程式會自動檢查並安裝，需要網路；Windows 11 通常已內建。

## 安裝

1. 到 [latest release](https://github.com/ziroumobile/Auradesktop/releases/tag/latest) 下載 `Auradesktop-Setup-<版本>.exe`，執行安裝。
2. 安裝時如果電腦沒有 WebView2 Runtime，安裝程式會自動下載並安裝（需要網路）。失敗時會顯示手動安裝連結。
3. 或直接下載 `Auradesktop.exe` 執行，不需要安裝。
4. 若 Windows SmartScreen 出現警告，點「其他資訊」→「仍要執行」。程式目前沒有數位簽章。

## 基本操作

- **選單列**（螢幕上方）：左側是前景程式名稱，右側有媒體控制、音量、網路、電池、效能監視、截圖和隱私燈。點時鐘可以打開通知中心。
- **隱私燈**：有麥克風、相機或螢幕使用中時會亮起對應顏色。點一下可以看是哪個程式在使用。
- **靈動島**（螢幕上方中央）：顯示目前播放的音樂，點擊可以展開，有播放、暫停、上一首、下一首。
- **Dock**（螢幕邊緣）：平時收起，滑鼠移到螢幕邊緣就會露出；點圖示開啟程式。
- **桌面小工具**：時鐘、天氣、效能監控、音樂、月曆、待辦和倒數日。可以拖曳移動，按右鍵切換大小。預設是關閉的，要到控制介面開啟。
- **控制介面**：從系統匣或選單列打開。可以設定選單列、靈動島、Dock、小工具、工作列和一般選項（語言、開機自動啟動、檢查更新）。

## 通知（已知限制）

- 通知中心**不一定會顯示所有通知**，有些通知可能不會出現在 Auradesktop 裡。
- Auradesktop 顯示的通知內容可能與 Windows 系統通知中心**不一致**，以 Windows 通知中心為準。
- 如果通知缺少或對不上，請到控制介面確認相關功能已開啟，並回報問題。

## 更新

在控制介面 →「一般」→「檢查更新」。有新版時，按「下載並重新啟動」即可。

## 回報問題

請到 [Issues](https://github.com/ziroumobile/Auradesktop/issues) 回報，附上步驟、預期結果與實際結果。

## 檔案說明

- `Auradesktop-Setup-*.exe`：安裝檔，請下載最新版本。
- `Auradesktop.exe`：程式本體，程式內更新會下載這個檔案。
- `latest.json`：版本資訊，程式用它判斷是否有新版。
