# Behaviour parity checklist: measures the RUNNING native app and the RUNNING Electron app, writes a markdown table.
# No admin needed. Read-only: it only reads process / window / log information.
param(
  [string]$NativeExe = '',     # full path of the native exe; default: dist\Auradesktop.exe of this repo (match by exact path)
  [string]$ElectronMatch = '', # optional: only Electron processes whose command line contains this
  [string]$NativeLog = (Join-Path $env:TEMP 'Auradesktop-lag.log'),
  [string]$ElectronLog = (Join-Path $env:TEMP 'deskglass-lag.log'),
  [string]$Report = 'D:\deskglass-native\.verify\parity\report.md',
  [int]$TailLines = 400,
  [double]$MemTolerance = 1.0)  # native private memory must be <= Electron * this to pass
$ErrorActionPreference = 'Stop'
if (-not $NativeExe) { $NativeExe = (Resolve-Path "$PSScriptRoot\..\..\dist\Auradesktop.exe" -ErrorAction SilentlyContinue).Path }
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Runtime.InteropServices; using System.Text;
public static class DgWin {
  delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc p, IntPtr l);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", EntryPoint="GetWindowLongPtrW")] static extern IntPtr GetWL(IntPtr h, int i);
  [StructLayout(LayoutKind.Sequential)] struct RECT { public int l, t, r, b; }
  public static List<string[]> ForPids(HashSet<uint> pids) {
    var o = new List<string[]>();
    EnumWindows((h, l) => { uint pid; GetWindowThreadProcessId(h, out pid); if (!pids.Contains(pid)) return true;
      var c = new StringBuilder(256); GetClassName(h, c, 256); var t = new StringBuilder(256); GetWindowText(h, t, 256); RECT r; GetWindowRect(h, out r);
      long ex = (long)GetWL(h, -20), st = (long)GetWL(h, -16);
      o.Add(new[] { pid.ToString(), c.ToString(), t.ToString(), IsWindowVisible(h) ? "1" : "0", r.l + "," + r.t, (r.r - r.l) + "x" + (r.b - r.t),
        ((ex & 0x8) != 0 ? "TOPMOST " : "") + ((ex & 0x80) != 0 ? "TOOLWINDOW " : "") + ((ex & 0x08000000) != 0 ? "NOACTIVATE " : "") + ((ex & 0x80000) != 0 ? "LAYERED " : "") + ((ex & 0x20) != 0 ? "TRANSPARENT " : "") + ((ex & 0x00200000) != 0 ? "NOREDIRBMP " : "") + ((st & unchecked((int)0x80000000)) != 0 ? "POPUP " : "") }); return true; }, IntPtr.Zero);
    return o; } }
'@
function Get-Tree($roots, $all) { $set = @{}; foreach ($r in $roots) { $set[[uint32]$r.ProcessId] = $r }
  do { $n = 0; foreach ($p in $all) { if (-not $set.ContainsKey([uint32]$p.ProcessId) -and $set.ContainsKey([uint32]$p.ParentProcessId)) { $set[[uint32]$p.ProcessId] = $p; $n++ } } } while ($n -gt 0); $set.Values }
function Measure-App($name, $procs, $logPath) {
  $r = [ordered]@{ name = $name; running = ($procs.Count -gt 0); procs = $procs.Count; ws = 0; priv = 0; wv2 = 0; wv2userdir = ''; windows = @(); errors = @(); glass = @(); logLines = 0 }
  if (-not $r.running) { return $r }
  foreach ($p in $procs) { $gp = Get-Process -Id $p.ProcessId -ErrorAction SilentlyContinue; if ($gp) { $r.ws += $gp.WorkingSet64; $r.priv += $gp.PrivateMemorySize64 } }
  $wv = @($procs | ? { $_.Name -eq 'msedgewebview2.exe' }); $r.wv2 = $wv.Count
  $ud = $wv | % { if ($_.CommandLine -match '--user-data-dir=("([^"]+)"|(\S+))') { if ($matches[2]) { $matches[2] } else { $matches[3] } } } | Select -Unique; $r.wv2userdir = ($ud -join '; ')
  $pids = New-Object 'System.Collections.Generic.HashSet[uint32]'; foreach ($p in $procs) { [void]$pids.Add([uint32]$p.ProcessId) }
  $wvPids = @($procs | ? { $_.Name -eq 'msedgewebview2.exe' } | % { [string]$_.ProcessId })
  $r.windows = [DgWin]::ForPids($pids) | ? { $_[1] -notmatch '^(IME|Chrome_WidgetWin_0|Base_PowerMessageWindow|crashpad|MSCTFIME)' -and $wvPids -notcontains $_[0] } | % { [pscustomobject]@{ pid = $_[0]; cls = $_[1]; title = $_[2]; vis = $_[3]; pos = $_[4]; size = $_[5]; style = $_[6].Trim() } }
  if ($logPath -and (Test-Path $logPath)) { $l = Get-Content $logPath -Tail $TailLines -ErrorAction SilentlyContinue; $r.logLines = @($l).Count
    $r.errors = @($l | ? { $_ -match 'error|uncaught|unhandled|failed|fatal' }); $r.glass = @($l | ? { $_ -match 'glass|backer|hostbackdrop|acrylic' } | Select -Last 12) }
  $r }
$all = @(Get-CimInstance Win32_Process)
$nat = @(); if ($NativeExe) { $roots = @($all | ? { $_.ExecutablePath -and ($_.ExecutablePath -ieq $NativeExe) }); if ($roots) { $nat = @(Get-Tree $roots $all) } }
$eroots = @($all | ? { $_.Name -eq 'DeskGlass.exe' -and (-not $NativeExe -or $_.ExecutablePath -ine $NativeExe) -and $_.CommandLine -notmatch 'deskglass-native' -and (-not $ElectronMatch -or $_.CommandLine -match [regex]::Escape($ElectronMatch)) -and ($_.ParentProcessId -notin ($all | ? { $_.Name -eq 'DeskGlass.exe' }).ProcessId) })
$ele = @(); if ($eroots) { $ele = @(Get-Tree $eroots $all) }
$N = Measure-App 'native' $nat $NativeLog; $E = Measure-App 'electron' $ele $ElectronLog
$mb = { param($v) '{0:N1}' -f ($v / 1MB) }
$rows = New-Object System.Collections.Generic.List[object]
function Chk($name, $nv, $ev, $ok, $note) { $rows.Add([pscustomobject]@{ check = $name; native = $nv; electron = $ev; result = $(if ($ok -eq $null) { 'n/a' } elseif ($ok) { 'PASS' } else { 'FAIL' }); note = $note }) }
Chk 'running' $N.running $E.running ($N.running) 'native must be running (start it before this script)'
if ($N.running) {
  Chk 'process count (all, incl. webview2)' $N.procs $E.procs ($N.procs -le $E.procs + 2) 'native should not be heavier than Electron (+2 slack)'
  Chk 'private memory MB' (& $mb $N.priv) (& $mb $E.priv) ($(if ($E.running) { $N.priv -le $E.priv * $MemTolerance } else { $null })) 'PrivateMemorySize64 summed over the tree'
  Chk 'working set MB' (& $mb $N.ws) (& $mb $E.ws) ($(if ($E.running) { $N.ws -le $E.ws * $MemTolerance } else { $null })) 'WorkingSet64 summed over the tree'
  Chk 'msedgewebview2 children' $N.wv2 $E.wv2 ($N.wv2 -ge 1) "our user-data dir: $($N.wv2userdir)"
  $nTop = @($N.windows | ? { $_.style -match 'TOPMOST' -and $_.vis -eq '1' }).Count; $eTop = @($E.windows | ? { $_.style -match 'TOPMOST' -and $_.vis -eq '1' }).Count
  Chk 'topmost windows (visible)' $nTop $eTop ($nTop -ge 1) 'native overlays are topmost; Electron also counts its DeskGlassHostBacker helper windows, native glass is in-process, so counts differ by design'
  $nTool = @($N.windows | ? { $_.style -match 'TOOLWINDOW' }).Count; $eTool = @($E.windows | ? { $_.style -match 'TOOLWINDOW' }).Count
  Chk 'toolwindow (no taskbar button) windows' $nTool $eTool ($nTool -ge 1) 'each overlay must be a tool window'
  Chk 'top-level window count' @($N.windows).Count @($E.windows).Count $null 'informational (Chrome helper windows differ)'
  Chk 'error lines in native log (last N)' $N.errors.Count $E.errors.Count ($N.errors.Count -eq 0) "log: $NativeLog ($($N.logLines) lines read)"
  Chk 'glass path lines present in native log' $N.glass.Count $E.glass.Count ($N.glass.Count -gt 0) 'expects lines mentioning glass/backer'
}
$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine("# Auradesktop behaviour parity report"); [void]$sb.AppendLine(""); [void]$sb.AppendLine("Generated $(Get-Date -Format s). Native exe: ``$NativeExe``"); [void]$sb.AppendLine("")
[void]$sb.AppendLine("| check | native | electron | result | note |"); [void]$sb.AppendLine("|---|---|---|---|---|")
foreach ($r in $rows) { [void]$sb.AppendLine("| $($r.check) | $($r.native) | $($r.electron) | $($r.result) | $($r.note) |") }
foreach ($app in @($N, $E)) {
  [void]$sb.AppendLine(""); [void]$sb.AppendLine("## Windows ($($app.name))"); if (-not $app.running) { [void]$sb.AppendLine("not running"); continue }
  [void]$sb.AppendLine("| pid | class | title | visible | pos | size | styles |"); [void]$sb.AppendLine("|---|---|---|---|---|---|---|")
  foreach ($w in $app.windows) { [void]$sb.AppendLine("| $($w.pid) | $($w.cls) | $($w.title) | $($w.vis) | $($w.pos) | $($w.size) | $($w.style) |") }
  if ($app.errors.Count) { [void]$sb.AppendLine(""); [void]$sb.AppendLine("Error lines ($($app.name)):"); foreach ($e in ($app.errors | Select -First 10)) { [void]$sb.AppendLine("- ``$e``") } }
  if ($app.glass.Count) { [void]$sb.AppendLine(""); [void]$sb.AppendLine("Glass lines ($($app.name)):"); foreach ($e in $app.glass) { [void]$sb.AppendLine("- ``$e``") } }
}
New-Item -ItemType Directory -Force (Split-Path $Report) | Out-Null
Set-Content -Path $Report -Value $sb.ToString() -Encoding UTF8
$fails = @($rows | ? { $_.result -eq 'FAIL' }).Count
Write-Output "report: $Report  fails=$fails"; exit $(if ($fails) { 1 } else { 0 })
