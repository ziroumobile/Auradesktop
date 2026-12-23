# Auradesktop Parity Tooling

Tools for comparing the native C++ Auradesktop build against the Electron reference (`D:\deskglass`).

## Components

| File | Purpose |
|---|---|
| `imgdiff.h`, `imgdiff.cpp`, `imgdiff_main.cpp` | WIC-based PNG pixel differ and heatmap generator (built to `obj\imgdiff.exe` by `build-step6.cmd`). |
| `run-electron-ref.ps1` | Launches `D:\deskglass` in hidden `DESKGLASS_TEST` mode with an isolated `--user-data-dir` (`D:/deskglass/.test-profile`) to produce reference PNGs without disturbing the running Electron app. |
| `run-pages.ps1` | Compares a directory of Electron reference PNGs against native PNGs (same filenames), writes heatmaps, `pages.json`, and `pages.md`. |
| `behaviour.ps1` | Read-only check comparing the running native app and running Electron app (process count, private memory, working set, WebView2 children, window styles `TOPMOST`/`TOOLWINDOW`, log errors, glass path log lines). |

## Usage

### 1. Build `imgdiff.exe` (and `selftest_step6.exe`)
```bat
build-step6.cmd
```

### 2. Generate Electron reference screenshots
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\parity\run-electron-ref.ps1 `
  -OutDir D:\deskglass-native\.verify\parity\electron
```
Wait for completion (default timeout `240` s). Ensure no stray `electron.exe` with `--user-data-dir=D:/deskglass/.test-profile` remains afterwards.

### 3. Compare two PNGs directly
```bat
obj\imgdiff.exe ref.png test.png --heat heat.png --threshold 2.0
```
Outputs `percent=<meanAbs/255*100> changedPct=<%> size=<w>x<h> [SIZE-MISMATCH] pass|FAIL`.
Exit code: `0` pass, `1` fail, `2` usage/load error.

### 4. Compare page directories
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\parity\run-pages.ps1 `
  -ElectronDir D:\deskglass-native\.verify\parity\electron `
  -NativeDir   D:\deskglass-native\.verify\parity\native `
  -OutDir      D:\deskglass-native\.verify\parity\pages `
  -Threshold   2.0
```
Add `-RunElectron` to regenerate the Electron reference first.

Outputs in `-OutDir`:
- `heat-<page>.png` — red-highlighted pixel diff heatmap (out-of-bounds area on size mismatch is solid red).
- `pages.json` — machine-readable results array.
- `pages.md` — Markdown summary table.

### 5. Behaviour parity check (live processes)
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\parity\behaviour.ps1 `
  -NativeExe dist\Auradesktop.exe `
  -Report D:\deskglass-native\.verify\parity\report.md
```
Requires both apps running (or native running; Electron checks become `n/a` when absent).

## Noise Floor & Recommended Thresholds

Measured from `electron` (59 PNGs) vs `electron2` (53 PNGs), stored in `D:\deskglass-native\.verify\step6\electron-vs-electron\pages.md`:

- **44 static / settings / panel pages** (incl. `settings-*`, `v1-*`, `v2-*`, `v4-*`, `v5-*`, `island*`, `launchpad`, `dock`, `dock-glass`, `dock-glass-pv`, `cc*`, `menubar*`, `netpanel`, `mdpanel`, `volpanel`, `priv-*`, `tray`): mean diff `0.000%`–`0.035%`.
- **6 dynamic / glass / widget pages**: `widgets-glass-bright` (`0.193%`), `v23-widgets-backer-mode` (`0.346%`), `widgets` (`0.482%`), `v7-dock-glass` (`0.696%`), `dock-menu` (`0.725%`), `dock-mag` (`0.806%`).
- **1 timing outlier**: `dock72.png` (`2.238%`, `11.55%` changed px — failed at `2.0%`).
- **6 missing in `electron2`**: `v8-control-centre-dark.png`, `v8-control-centre-glass.png`, `v8-mic-panel-dark.png`, `v8-mic-panel-glass.png`, `v9-widgets-paused.png`, `v10-island.png`.

Recommended per-group thresholds when comparing native vs Electron:

| Page group | Electron self-diff | Recommended threshold |
|---|---|---|
| Static settings / launchpad / island / dark dock | `0.000%`–`0.006%` | `0.5%` |
| Menubar / control-centre / dropdown panels | `0.003%`–`0.035%` | `0.5%` |
| Widgets / live-glass overlays | `0.193%`–`0.482%` | `1.0%` |
| Dock magnification / menu / `v7-dock-glass` | `0.696%`–`0.806%` | `1.5%` |
| Default single-threshold batch (`run-pages.ps1`) | max non-outlier `0.806%` | `2.0%` (flag `dock72.png` manually or raise to `3.0%` if animation timing varies) |

## Caveats / Not Yet Exercised
- Native page-capture mode (writing PNGs with the exact same filenames as Electron's `DESKGLASS_TEST` output) depends on integrating the other native steps; `run-pages.ps1` has been exercised against `electron` vs `electron2`, not yet against native screenshots.
- `behaviour.ps1` was exercised against the spike `dist\Auradesktop.exe` with synthetic clean logs (`fake-clean.log`). Re-run against the integrated native build and its real `Auradesktop-lag.log`.
- `imgdiff` marks any `sizeMismatch` as `percent=100` (`FAIL`).
