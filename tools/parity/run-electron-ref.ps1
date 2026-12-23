# Produces the Electron reference screenshots by running D:\deskglass in its own TEST mode (hidden windows, nothing on screen).
# Does not touch the running Electron app: separate --user-data-dir, DESKGLASS_TEST set only for this child process.
param(
  [string]$ElectronRepo = 'D:\deskglass',
  [string]$OutDir = 'D:\deskglass-native\.verify\parity\electron',
  [string]$UserData = 'D:/deskglass/.test-profile',
  [int]$TimeoutSec = 240)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $ElectronRepo 'node_modules\electron\dist\electron.exe'
if (-not (Test-Path $exe)) { throw "electron.exe not found: $exe" }
New-Item -ItemType Directory -Force $OutDir | Out-Null
Get-ChildItem $OutDir -File -ErrorAction SilentlyContinue | Remove-Item -Force
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $exe; $psi.Arguments = "`"$ElectronRepo`" --user-data-dir=`"$UserData`""
$psi.UseShellExecute = $false; $psi.WorkingDirectory = $ElectronRepo; $psi.CreateNoWindow = $true
$psi.EnvironmentVariables['DESKGLASS_TEST'] = $OutDir
$p = [System.Diagnostics.Process]::Start($psi)   # only this PID is ever stopped by this script
if (-not $p.WaitForExit($TimeoutSec * 1000)) { Write-Warning "timeout, stopping pid $($p.Id)"; Stop-Process -Id $p.Id -Force }
$n = (Get-ChildItem $OutDir -Filter *.png).Count
Write-Output "electron reference: $n png in $OutDir (exit $($p.ExitCode))"
