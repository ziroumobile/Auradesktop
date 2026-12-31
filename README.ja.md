<div align="center">

# Auradesktop

[English](README.md) · [繁體中文](README.zh-TW.md) · [简体中文](README.zh-CN.md) · **日本語** · [한국어](README.ko.md)

**Windows 向けの macOS 風デスクトップ：メニューバー、Dynamic Island、Dock、スタートパネル、検索、ウィジェット、ライブ壁紙、音楽プレーヤー。**

[**最新版をダウンロード**](https://github.com/ziroumobile/Auradesktop/releases/tag/latest) · [不具合を報告](https://github.com/ziroumobile/Auradesktop/issues)

<img src="docs/images/v029-liquid-dark.webp" alt="Auradesktop" width="100%">

</div>

## 機能

| | |
|---|---|
| **メニューバー** | 使用中のアプリ名、メディア、音量、ネットワーク、バッテリー、パフォーマンス、スクリーンショット、プライバシー表示、通知センター。左端からデスクトップを表示できます。 |
| **Dynamic Island / ノッチ** | 再生操作、検索、実行中のタイマーやストップウォッチ。フローティング型と iPhone 風ノッチ型があり、音楽とタイマーは 2 つのバブルで同時に表示できます。 |
| **通知とおやすみモード** | 新しい通知は画面右上にバナーで表示されます。おやすみモード中は表示されず、通知センターには残ります。 |
| **Dock** | タスクバーのピン留めに連動し、並び順を保持。自動的に隠す設定や全画面時の動作も選べます。 |
| **スタートパネル** | ピン留め、最近使った項目、すべてのアプリと検索。Windows のスタートメニューの代わりになります。 |
| **検索** | メニューバーや Dynamic Island からアプリ、システム設定、ファイル、Web を検索。 |
| **プレーヤー** | 回転するジャケット、同期歌詞、再生と音量の操作、全画面表示。 |
| **ウィジェット** | 時計、天気、パフォーマンス、音楽、カレンダー、ToDo、カウントダウン、タイマーとストップウォッチ、写真、電源ボタン、フォルダ。 |
| **ライブ壁紙** | 動画と写真の壁紙。画面ごと、または全画面に適用し、速度・音量・明るさを調整できます。 |
| **Alt+Tab** | 現在のテーマに合わせたウィンドウ切り替え（任意）。 |
| **テーマ** | ダーク、ホワイト、ガウスぼかし、ブラックガラス、ホワイトガラス、リキッドグラス（ダーク／ホワイト）。 |

## テーマ

| ダーク | ホワイト |
|---|---|
| <img src="docs/images/v029-dark.webp" alt="ダーク"> | <img src="docs/images/v029-white.webp" alt="ホワイト"> |

| リキッドグラス（ダーク） | リキッドグラス（ホワイト） |
|---|---|
| <img src="docs/images/v029-liquid-dark.webp" alt="リキッドグラス（ダーク）"> | <img src="docs/images/v029-liquid-white.webp" alt="リキッドグラス（ホワイト）"> |

| ブラックガラス | ホワイトガラス |
|---|---|
| <img src="docs/images/v029-black-glass.webp" alt="ブラックガラス"> | <img src="docs/images/v029-white-glass.webp" alt="ホワイトガラス"> |

**ガウスぼかし**

<img src="docs/images/theme-blur.webp" alt="ガウスぼかし" width="100%">

## スタートパネル

<img src="docs/images/start.webp" alt="スタートパネル" width="100%">

- 設定で有効にすると、**Win** キー単独、または Dock のスタートボタンで開きます。
- Win キーの組み合わせはそのまま使え、ゲームや全画面アプリでは Windows のスタートメニューになります。

## ライブ壁紙

<img src="docs/images/release-0.2.8.webp" alt="ライブ壁紙" width="100%">

- **設定 → ライブ壁紙** で動画（MP4、WebM、MKV、MOV、AVI、M4V）、写真、Wallpaper Engine の動画フォルダを読み込みます。
- 画面、表示方法、再生速度、音量、画面ごとの明るさを選べます。
- 全画面やウィンドウ最大化のときに自動で一時停止できます。

## タイマーとストップウォッチ

<img src="docs/images/timer.webp" alt="タイマーとストップウォッチ" width="100%">

- タイマーウィジェットから開始すると、Dynamic Island に表示されます。
- 長押しするとカードが開き、一時停止や停止ができます。
- タイマー終了後は、解除するまで音が鳴り続けます。

## 検索

<img src="docs/images/search.webp" alt="検索" width="100%">

- メニューバーの虫眼鏡、または Dynamic Island / ノッチを下にスワイプ・スクロールして開きます。
- アプリ、システム設定、ファイル、フォルダ、Web を検索できます。
- **↑ / ↓** で選択、**Enter** で開く、**Esc** で閉じる。

## プレーヤー

<img src="docs/images/player.webp" alt="プレーヤー" width="100%">

<img src="docs/images/player-vinyl.webp" alt="プレーヤー" width="100%">

歌詞は QQ Music、NetEase Cloud Music、Kugou、LRCLIB の順に検索し、送信するのは曲名・アーティスト・長さのみです。QQ Music、NetEase、Kugou は非公式の方法で利用しているため、使えなくなる場合があります。

## Dynamic Island とメニュー

| Dynamic Island の再生表示 | メニューバーのメニュー |
|---|---|
| <img src="docs/images/media-island.png" alt="Dynamic Island の再生表示"> | <img src="docs/images/menu.png" alt="メニューバーのメニュー" width="300"> |

## インストール

**必要なもの：** Windows と Microsoft Edge WebView2 Runtime（Windows 11 には通常入っています）。

1. [最新版](https://github.com/ziroumobile/Auradesktop/releases/tag/latest)から `Auradesktop-Setup-<バージョン>.exe` をダウンロードして実行します。WebView2 がない場合はインストーラーが取得します（要ネット接続）。
2. または `Auradesktop.exe` をダウンロードして、そのまま実行できます。
3. Windows SmartScreen の警告が出たら **詳細情報** → **実行** を選びます。現在、署名はありません。

**更新：** 設定 → 一般 → 更新を確認し、**ダウンロードして再起動**。

## 使い方

- 起動すると上にメニューバー、中央に Dynamic Island、画面の端に Dock が表示されます。
- トレイアイコンかメニューバーのロゴから **設定** を開き、**一般** でテーマと言語を選びます。
- 再起動はメニューバー左端のメニュー → **Restart Auradesktop**。
- **Dock：** 実行中のアプリを右クリックして **Dock に保持**。アプリやショートカットのドラッグ＆ドロップも可能です（管理者実行中は Windows に止められます）。
- **ウィジェット：** 初期状態はオフ。ドラッグで移動、右クリックでサイズ変更、位置の固定もできます。

## 既知の制限

- 通知センターは通知を取りこぼしたり、Windows と異なる場合があります。Windows の通知センターを正としてください。
- 一部の曲は歌詞を読み込めない場合があります。
- RivaTuner（MSI Afterburner に同梱）が Web エンジンを異常終了させることがあります。RTSS で `msedgewebview2.exe` の検出レベルを None にしてください。

## ライセンス

[GNU Affero General Public License v3.0](LICENSE)。変更前に公開した版は MIT ライセンスのままです。
