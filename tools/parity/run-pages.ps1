# Page-level pixel parity: electron reference PNGs vs native PNGs (same file names), per-page diff + heatmaps.
# Native PNGs: the native app / its selftest must write them to -NativeDir using the SAME names as the Electron TEST output
# (v1-settings-glass.png, v4-<theme>-<tab>.png, controlcentre.png, dock-glass.png, island-open.png, ...).
param(
  [string]$ElectronDir = 'D:\deskglass-native\.verify\parity\electron',
  [string]$NativeDir = 'D:\deskglass-native\.verify\parity\native',
  [string]$OutDir = 'D:\deskglass-native\.verify\parity\pages',
  [double]$Threshold = 2.0,
  [string]$ImgDiff = "$PSScriptRoot\..\..\obj\imgdiff.exe",
  [switch]$RunElectron)
if ($RunElectron) { & "$PSScriptRoot\run-electron-ref.ps1" -OutDir $ElectronDir }
& $ImgDiff --dirs $ElectronDir $NativeDir $OutDir --threshold $Threshold
exit $LASTEXITCODE
