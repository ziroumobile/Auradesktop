# Writes packaging\version_gen.h: version = <packaging\VERSION major.minor>.<git commit count [- VERSION_BASE]>.0
param([string]$Out = "$PSScriptRoot\version_gen.h")
$mm = (Get-Content "$PSScriptRoot\VERSION" -Raw).Trim()
$n = 0; try { $n = [int](git -C "$PSScriptRoot\.." rev-list --count HEAD 2>$null) } catch {}
$baseFile = "$PSScriptRoot\VERSION_BASE"
if (Test-Path $baseFile) {
  try { $n = [math]::Max(0, $n - [int](Get-Content $baseFile -Raw).Trim()) } catch {}
}
$v = "$mm.$n"; $p = $v.Split('.') + @('0'); $comma = ($p[0..3] -join ',')
"#define DG_VER_STR `"$v.0`"`r`n#define DG_VER_COMMA $comma`r`n#define DG_VERSION `"$v`"" | Set-Content -Encoding ascii $Out
Write-Output $v
