# Build dist\Auradesktop-Setup-<version>.exe with Inno Setup from dist\Auradesktop.exe (run build.cmd first, after your last commit).
param([string]$Exe = (Join-Path $PSScriptRoot '..\dist\Auradesktop.exe'), [string]$Out = (Join-Path $PSScriptRoot '..\dist'))
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$Exe = (Resolve-Path $Exe).Path
# one version formula for everything: packaging\genver.ps1 (VERSION + commit count - VERSION_BASE)
$ver = & (Join-Path $root 'packaging\genver.ps1') -Out (Join-Path $env:TEMP 'auradesktop-version_gen.h')
$fv = (Get-Item $Exe).VersionInfo.FileVersion
if ($fv -and -not $fv.StartsWith($ver)) { throw "exe version $fv != git version ${ver}: rebuild with build.cmd" }
$iscc = "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
if (-not (Test-Path $iscc)) { $iscc = "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe" }
if (-not (Test-Path $iscc)) { throw 'ISCC.exe not found (winget install JRSoftware.InnoSetup)' }
New-Item -ItemType Directory -Force $Out | Out-Null
& $iscc "/DExePath=$Exe" "/DIconPath=$(Join-Path $root 'packaging\icon.ico')" "/DOutDir=$((Resolve-Path $Out).Path)" "/DAppVer=$ver" (Join-Path $root 'installer\Auradesktop.iss')
if ($LASTEXITCODE -ne 0) { throw "ISCC failed $LASTEXITCODE" }
$f = Join-Path $Out "Auradesktop-Setup-$ver.exe"
"Output: $((Resolve-Path $f).Path)  {0:N2} MB  version $ver" -f ((Get-Item $f).Length / 1MB)

