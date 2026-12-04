<#
.SYNOPSIS
  Measures Vitrail's memory and CPU use, and its effect on explorer.exe and dwm.exe.

.DESCRIPTION
  Memory is the private working set ("Working Set - Private"), read from the
  Win32_PerfRawData_PerfProc_Process class. That works for dwm.exe without admin rights and
  does not depend on the Windows display language.
  CPU is the average over the sampling window, as a percentage of all logical processors.

  Step 1, with Vitrail NOT running:   .\tools\measure.ps1 -Baseline
  Step 2, with Vitrail running:       .\tools\measure.ps1 -Label "M0 idle" -Append

  explorer.exe and dwm.exe memory drifts on its own, so the deltas are approximate.

.PARAMETER Seconds
  Length of the sampling window. Memory is sampled every 5 seconds; the peak is reported.
#>
param(
  [int]$Seconds = 60,
  [string]$Label = "",
  [switch]$Baseline,
  [switch]$Append
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
$dataDir = Join-Path $env:LOCALAPPDATA 'Vitrail'
$baselineFile = Join-Path $dataDir 'measure-baseline.json'
$cpuCount = [Environment]::ProcessorCount
$budgetMB = 80

function Get-Snapshot {
  $filter = "Name LIKE 'Vitrail%' OR Name LIKE 'explorer%' OR Name LIKE 'dwm%'"
  Get-CimInstance -ClassName Win32_PerfRawData_PerfProc_Process -Filter $filter |
    Where-Object { $_.IDProcess -ne 0 } |
    ForEach-Object {
      $group = switch -Regex ($_.Name) {
        '^Vitrail' { 'Vitrail' }
        '^explorer' { 'explorer' }
        '^dwm' { 'dwm' }
      }
      [pscustomobject]@{
        Pid       = [int]$_.IDProcess
        Group     = $group
        PrivateWS = [double]$_.WorkingSetPrivate
        Cpu       = [double]$_.PercentProcessorTime
        Ts        = [double]$_.Timestamp_Sys100NS
      }
    }
}

if (-not (Test-Path $dataDir)) { New-Item -ItemType Directory -Force $dataDir | Out-Null }

$first = @(Get-Snapshot)
$peak = @{}
$deadline = (Get-Date).AddSeconds($Seconds)
$last = $first
while ((Get-Date) -lt $deadline) {
  Start-Sleep -Seconds ([Math]::Min(5, [Math]::Max(1, ($deadline - (Get-Date)).TotalSeconds)))
  $last = @(Get-Snapshot)
  foreach ($g in ($last | Group-Object Group)) {
    $sum = ($g.Group | Measure-Object PrivateWS -Sum).Sum
    if (-not $peak.ContainsKey($g.Name) -or $sum -gt $peak[$g.Name]) { $peak[$g.Name] = $sum }
  }
}

$rows = foreach ($group in 'Vitrail', 'explorer', 'dwm') {
  $now = @($last | Where-Object Group -eq $group)
  $cpuTime = 0.0
  $elapsed = 0.0
  foreach ($p in $now) {
    $before = $first | Where-Object { $_.Pid -eq $p.Pid -and $_.Group -eq $group } | Select-Object -First 1
    if ($before) {
      $cpuTime += $p.Cpu - $before.Cpu
      $elapsed = [Math]::Max($elapsed, $p.Ts - $before.Ts)
    }
  }
  $cpuPct = if ($elapsed -gt 0) { 100.0 * $cpuTime / $elapsed / $cpuCount } else { 0.0 }
  [pscustomobject]@{
    Group      = $group
    Processes  = $now.Count
    PrivateMB  = [Math]::Round((($now | Measure-Object PrivateWS -Sum).Sum) / 1MB, 1)
    PeakMB     = [Math]::Round(($(if ($peak.ContainsKey($group)) { $peak[$group] } else { 0 })) / 1MB, 1)
    CpuPercent = [Math]::Round($cpuPct, 3)
  }
}

if ($Baseline) {
  $data = @{
    Taken    = (Get-Date).ToString('s')
    Explorer    = ($rows | Where-Object Group -eq 'explorer').PrivateMB
    Dwm         = ($rows | Where-Object Group -eq 'dwm').PrivateMB
    ExplorerCpu = ($rows | Where-Object Group -eq 'explorer').CpuPercent
    DwmCpu      = ($rows | Where-Object Group -eq 'dwm').CpuPercent
  }
  $data | ConvertTo-Json | Set-Content -Encoding utf8 $baselineFile
  $rows | Format-Table -AutoSize
  Write-Host "Baseline saved to $baselineFile"
  if (($rows | Where-Object Group -eq 'Vitrail').Processes -gt 0) {
    Write-Warning 'Vitrail was running during the baseline. Quit it and take the baseline again.'
  }
  return
}

$vitrail = $rows | Where-Object Group -eq 'Vitrail'
$explorer = $rows | Where-Object Group -eq 'explorer'
$dwm = $rows | Where-Object Group -eq 'dwm'
$explorerDelta = $null
$dwmDelta = $null
$cpuNote = "explorer {0}%, dwm {1}%" -f $explorer.CpuPercent, $dwm.CpuPercent
if (Test-Path $baselineFile) {
  $base = Get-Content -Raw $baselineFile | ConvertFrom-Json
  $explorerDelta = [Math]::Round($explorer.PrivateMB - $base.Explorer, 1)
  $dwmDelta = [Math]::Round($dwm.PrivateMB - $base.Dwm, 1)
  if ($null -ne $base.ExplorerCpu) {
    $cpuNote = "explorer {0}% (baseline {1}%), dwm {2}% (baseline {3}%)" -f `
      $explorer.CpuPercent, $base.ExplorerCpu, $dwm.CpuPercent, $base.DwmCpu
  }
} else {
  Write-Warning 'No baseline found. Run with -Baseline while Vitrail is not running to get explorer/dwm deltas.'
}

# Budget: Vitrail's own processes plus whatever it adds to explorer.exe (never less than zero).
$added = if ($null -ne $explorerDelta) { [Math]::Max(0, $explorerDelta) } else { 0 }
$total = [Math]::Round($vitrail.PeakMB + $added, 1)
$verdict = if ($total -lt $budgetMB) { 'PASS' } else { 'FAIL' }

$rows | Format-Table -AutoSize
Write-Host ("Explorer delta vs baseline: {0} MB   dwm delta vs baseline: {1} MB" -f $explorerDelta, $dwmDelta)
Write-Host ("Budget check: Vitrail peak {0} MB + explorer added {1} MB = {2} MB of {3} MB -> {4}" -f `
    $vitrail.PeakMB, $added, $total, $budgetMB, $verdict)
Write-Host ("Vitrail CPU over {0} s: {1}%   {2}" -f $Seconds, $vitrail.CpuPercent, $cpuNote)

if ($Append) {
  $file = Join-Path $repoRoot 'docs\measurements.md'
  if (-not (Test-Path $file)) {
    @(
      '# Measurements',
      '',
      'Private working set in MB. CPU is the average over the window, as a percentage of all logical processors.',
      'Explorer and dwm deltas compare with a baseline taken while Vitrail was not running, so they are approximate.',
      '',
      '| Date | Label | Window (s) | Vitrail processes | Vitrail MB (peak) | Vitrail CPU % | explorer delta MB | dwm delta MB | explorer / dwm CPU % (baseline) | Budget total MB | Result |',
      '|---|---|---|---|---|---|---|---|---|---|---|'
    ) | Set-Content -Encoding utf8 $file
  }
  $line = '| {0} | {1} | {2} | {3} | {4} ({5}) | {6} | {7} | {8} | {9} | {10} | {11} |' -f `
    (Get-Date).ToString('yyyy-MM-dd HH:mm'), $Label, $Seconds, $vitrail.Processes, $vitrail.PrivateMB, `
    $vitrail.PeakMB, $vitrail.CpuPercent, $explorerDelta, $dwmDelta, $cpuNote, $total, $verdict
  # Insert after the table's last row, so the notes below the table stay below it.
  $lines = [System.Collections.Generic.List[string]](Get-Content -Encoding utf8 $file)
  $last = -1
  for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i].StartsWith('|')) { $last = $i } elseif ($last -ge 0 -and $lines[$i].StartsWith('#')) { break }
  }
  if ($last -ge 0) { $lines.Insert($last + 1, $line) } else { $lines.Add($line) }
  Set-Content -Encoding utf8 $file $lines
  Write-Host "Added a row to $file"
}
