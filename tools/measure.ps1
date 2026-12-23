# Runs Auradesktop.exe --mode=measure for each variant, samples our process tree at 20 s idle, writes .verify\measure-<variant>.json
param([string[]]$Variants = @('separate','persite','limit1','opener'))
$root = Split-Path $PSScriptRoot; $exe = Join-Path $root 'dist\Auradesktop.exe'; $ver = Join-Path $root '.verify'
function Descendants($rootPid) {
  $all = Get-CimInstance Win32_Process; $set = @{}; $q = @($rootPid)
  while ($q.Count) { $n = @(); foreach ($p in $q) { foreach ($c in ($all | ? { $_.ParentProcessId -eq $p })) { if (-not $set.ContainsKey($c.ProcessId)) { $set[$c.ProcessId] = $c; $n += $c.ProcessId } } }; $q = $n }
  $set.Values
}
foreach ($v in $Variants) {
  foreach ($f in "measure-$v.ready", "measure-$v.done", "measure-$v.txt", "measure-$v.json") { Remove-Item (Join-Path $ver $f) -Force -ErrorAction SilentlyContinue }
  $p = Start-Process $exe -ArgumentList "--mode=measure", "--variant=$v" -PassThru
  $t0 = Get-Date; while (-not (Test-Path (Join-Path $ver "measure-$v.ready")) -and ((Get-Date) - $t0).TotalSeconds -lt 90 -and -not $p.HasExited) { Start-Sleep -Milliseconds 500 }
  if (-not (Test-Path (Join-Path $ver "measure-$v.ready"))) { "$v : not ready"; if (-not $p.HasExited) { $p.Kill() }; continue }
  $d = Descendants $p.Id
  $rows = @(); $rows += Get-Process -Id $p.Id | % { [pscustomobject]@{ pid = $_.Id; role = 'Auradesktop.exe'; ws = $_.WorkingSet64; priv = $_.PrivateMemorySize64 } }
  foreach ($c in $d) { $pr = Get-Process -Id $c.ProcessId -ErrorAction SilentlyContinue; if ($pr) { $type = if ($c.CommandLine -match '--type=([a-z\-]+)') { $Matches[1] } else { 'browser' }; $rows += [pscustomobject]@{ pid = $pr.Id; role = "$($c.Name):$type"; ws = $pr.WorkingSet64; priv = $pr.PrivateMemorySize64 } } }
  $sumWs = ($rows | measure ws -Sum).Sum; $sumPr = ($rows | measure priv -Sum).Sum
  $out = [pscustomobject]@{ variant = $v; count = $rows.Count; wsMB = [math]::Round($sumWs / 1MB, 1); privMB = [math]::Round($sumPr / 1MB, 1); rows = $rows }
  $out | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $ver "measure-$v.json") -Encoding utf8
  "{0}: procs={1} WS={2} MB Private={3} MB (renderers={4}, gpu={5})" -f $v, $rows.Count, $out.wsMB, $out.privMB, @($rows | ? role -like '*renderer').Count, @($rows | ? role -like '*gpu*').Count
  New-Item (Join-Path $ver "measure-$v.done") -ItemType File -Force | Out-Null
  $null = $p.WaitForExit(15000); if (-not $p.HasExited) { $p.Kill() }
}
