# Publish dist\Auradesktop.exe as the "latest" release of the PUBLIC repo (packaged binary only, never source).
#   tools\publish-release.ps1 -Notes "what changed"          upload (creates the repo if missing)
#   tools\publish-release.ps1 -Notes "..." -DryRun           only writes latest.json + exe copy to a temp folder
# latest.json: {version, name, file, size, sha256, notes}. version = as computed by packaging\genver.ps1.
param(
    [string]$Notes = '',
    [switch]$DryRun,
    [string]$Exe = (Join-Path $PSScriptRoot '..\dist\Auradesktop.exe'),
    [string]$Repo = 'ziroumobile/Auradesktop'
)
$ErrorActionPreference = 'Stop'
if (-not (Test-Path $Exe)) { throw "not found: ${Exe} (run build.cmd first)" }
$Exe = (Resolve-Path $Exe).Path
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
# one version formula for everything: packaging\genver.ps1 (VERSION + commit count - VERSION_BASE)
$ver = & (Join-Path $root 'packaging\genver.ps1') -Out (Join-Path $env:TEMP 'auradesktop-version_gen.h')
# the exe must carry the same version it is published under, else the app would offer itself as an update forever
$fv = (Get-Item $Exe).VersionInfo.FileVersion
if ($fv -and -not $fv.StartsWith("$ver")) { throw "exe version ${fv} does not match git version ${ver}: rebuild with build.cmd after your last commit" }
$work = Join-Path $env:TEMP 'auradesktop-release'
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $work | Out-Null
$asset = Join-Path $work 'Auradesktop.exe'
Copy-Item $Exe $asset
$info = [ordered]@{ version = $ver; name = $ver; file = 'Auradesktop.exe'; size = (Get-Item $asset).Length; sha256 = (Get-FileHash $asset -Algorithm SHA256).Hash.ToLower(); notes = $Notes }
$utf8 = New-Object Text.UTF8Encoding $false
$json = Join-Path $work 'latest.json'
[IO.File]::WriteAllText($json, ($info | ConvertTo-Json -Compress), $utf8)
"version $ver  size {0:N1} MB  sha256 {1}" -f ($info.size / 1MB), $info.sha256
if ($DryRun) {
    "DRY RUN: wrote ${json} and ${asset}. Would: gh repo create ${Repo} --public (if missing); gh release create/upload latest (latest.json + Auradesktop.exe, --clobber)."
    return
}
$ErrorActionPreference = 'Continue'
gh repo view $Repo *> $null
if ($LASTEXITCODE -ne 0) {
    gh repo create $Repo --public --add-readme --description 'Auradesktop program updates (packaged binary only)'
    if ($LASTEXITCODE -ne 0) { throw 'could not create the releases repository' }
}
gh release view latest -R $Repo *> $null
if ($LASTEXITCODE -eq 0) { gh release upload latest $asset $json -R $Repo --clobber }
else { gh release create latest $asset $json -R $Repo --title 'latest' --notes 'The newest Auradesktop build (read by the program itself).' }
if ($LASTEXITCODE -ne 0) { throw 'upload failed' }
"PUBLISHED ${ver} -> https://github.com/${Repo}/releases/tag/latest"
