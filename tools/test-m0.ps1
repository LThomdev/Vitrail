<#
.SYNOPSIS
  Automated checks for milestone 0: start/quit, single instance, safe mode (--safe and Shift),
  kill switch (hotkey and --kill) and recovery when Explorer re-creates the taskbar.

  The Explorer restart is simulated by broadcasting the "TaskbarCreated" message, which is what
  Explorer sends after it restarts. This does not restart Explorer.

  Usage: .\tools\test-m0.ps1 [-Exe path\to\Vitrail.exe]
#>
param([string]$Exe = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build\Release\Vitrail.exe'))

$ErrorActionPreference = 'Stop'
$log = Join-Path $env:LOCALAPPDATA 'Vitrail\vitrail.log'
$failures = 0

Add-Type -Namespace Vitrail -Name Native -MemberDefinition @'
[DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, System.UIntPtr extra);
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern uint RegisterWindowMessage(string name);
[DllImport("user32.dll")] public static extern System.IntPtr SendMessageTimeout(System.IntPtr hwnd, uint msg,
    System.UIntPtr wp, System.IntPtr lp, uint flags, uint timeout, out System.UIntPtr result);
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern System.IntPtr FindWindow(string cls, string title);
'@

function Key([byte]$vk, [bool]$down) {
  [Vitrail.Native]::keybd_event($vk, 0, $(if ($down) { 0 } else { 2 }), [UIntPtr]::Zero)
}

function Get-NewLog([int]$from) {
  if (-not (Test-Path $log)) { return '' }
  $text = [IO.File]::ReadAllText($log)
  if ($text.Length -le $from) { return '' }
  return $text.Substring($from)
}

function Get-LogLength { if (Test-Path $log) { ([IO.File]::ReadAllText($log)).Length } else { 0 } }

function Get-Running { @(Get-Process -Name Vitrail -ErrorAction SilentlyContinue) }

function Wait-Until([scriptblock]$cond, [int]$ms = 5000) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  while ($sw.ElapsedMilliseconds -lt $ms) { if (& $cond) { return $true }; Start-Sleep -Milliseconds 100 }
  return $false
}

function Check([string]$name, [bool]$ok, [string]$detail = '') {
  if ($ok) { Write-Host "PASS  $name" -ForegroundColor Green }
  else { Write-Host "FAIL  $name  $detail" -ForegroundColor Red; $script:failures++ }
}

function Start-Vitrail([string[]]$argList = @()) {
  if ($argList.Count) { Start-Process -FilePath $Exe -ArgumentList $argList } else { Start-Process -FilePath $Exe }
  Wait-Until { (Get-Running).Count -ge 1 -and [Vitrail.Native]::FindWindow('Vitrail.Host', $null) -ne [IntPtr]::Zero } | Out-Null
}

function Stop-Vitrail {
  & $Exe --quit
  if (-not (Wait-Until { (Get-Running).Count -eq 0 })) { Get-Running | Stop-Process -Force }
}

if (-not (Test-Path $Exe)) { throw "Not found: $Exe (build first)" }
Stop-Vitrail

# 1. Normal start and quit
$mark = Get-LogLength
Start-Vitrail
Check 'starts and runs one process' ((Get-Running).Count -eq 1)
Start-Sleep -Milliseconds 500
$text = Get-NewLog $mark
Check 'not in safe mode by default' ($text -match 'Safe mode: off') $text
Check 'tray icon added' ($text -match 'Tray icon added') $text
Check 'kill switch hotkey registered' ($text -match 'Kill switch hotkey registered') $text

# 2. Single instance
Start-Process -FilePath $Exe
Start-Sleep -Milliseconds 1500
# The running copy answers by opening its settings window, which is a separate "Vitrail.exe --settings".
$settings = @(Get-CimInstance Win32_Process -Filter "Name='Vitrail.exe'" | Where-Object { $_.CommandLine -match '--settings' })
$hosts = @(Get-CimInstance Win32_Process -Filter "Name='Vitrail.exe'" | Where-Object { $_.CommandLine -notmatch '--settings' })
Check 'second copy exits, one host left' ($hosts.Count -eq 1)
Check 'running copy notified about second copy' ((Get-NewLog $mark) -match 'already running')
Check 'second copy opens the settings window' ($settings.Count -eq 1)
$settings | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Start-Sleep -Milliseconds 300

# 3. Explorer re-creating the taskbar (simulated TaskbarCreated broadcast)
$mark = Get-LogLength
$msg = [Vitrail.Native]::RegisterWindowMessage('TaskbarCreated')
$r = [UIntPtr]::Zero
[Vitrail.Native]::SendMessageTimeout([IntPtr]0xffff, $msg, [UIntPtr]::Zero, [IntPtr]::Zero, 2, 2000, [ref]$r) | Out-Null
Start-Sleep -Milliseconds 500
$text = Get-NewLog $mark
Check 'reacts to TaskbarCreated and re-adds tray icon' ($text -match 'TaskbarCreated received' -and $text -match 'Tray icon added') $text

# 4. Kill switch hotkey Ctrl+Alt+Shift+F12
$mark = Get-LogLength
Key 0x11 $true; Key 0x12 $true; Key 0x10 $true; Key 0x7B $true
Key 0x7B $false; Key 0x10 $false; Key 0x12 $false; Key 0x11 $false
Check 'kill switch hotkey exits the app' (Wait-Until { (Get-Running).Count -eq 0 })
Check 'kill switch logged' ((Get-NewLog $mark) -match 'Kill switch hotkey pressed')

# 5. Kill switch from the command line
Start-Vitrail
$mark = Get-LogLength
& $Exe --kill
Check '--kill exits the app' (Wait-Until { (Get-Running).Count -eq 0 })
Check '--kill logged' ((Get-NewLog $mark) -match 'Kill switch requested from the command line')

# 6. Safe mode via --safe
$mark = Get-LogLength
Start-Vitrail @('--safe')
Start-Sleep -Milliseconds 500
Check '--safe starts in safe mode' ((Get-NewLog $mark) -match 'Safe mode: started with --safe')
Stop-Vitrail

# 7. Safe mode via Shift held at startup
$mark = Get-LogLength
Key 0x10 $true
try { Start-Vitrail; Start-Sleep -Milliseconds 500 } finally { Key 0x10 $false }
Check 'Shift at startup starts in safe mode' ((Get-NewLog $mark) -match 'Safe mode: Shift was held')
Stop-Vitrail

# 8. --quit when nothing runs is harmless (wait for the helper process itself to exit)
Start-Process -FilePath $Exe -ArgumentList '--quit' -Wait
Start-Sleep -Milliseconds 300
Check '--quit with nothing running starts nothing' ((Get-Running).Count -eq 0)

Write-Host ''
if ($failures -eq 0) { Write-Host 'All milestone 0 checks passed.' -ForegroundColor Green; exit 0 }
Write-Host "$failures check(s) failed." -ForegroundColor Red
exit 1
