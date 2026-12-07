# Milestone 2 test: system monitor pill and panel. Moves the mouse, opens a full-screen window and
# restarts Explorer once.
#
#   powershell -ExecutionPolicy Bypass -File tools\test-m2.ps1
#
# Leaves Vitrail stopped and settings.ini as it was. Don't touch the mouse while it runs.

. (Join-Path $PSScriptRoot 'lib.ps1')
$ErrorActionPreference = 'Stop'
$results = [System.Collections.Generic.List[object]]::new()
function Check([string]$Name, $Ok, [string]$Detail = '') {
    $r = if ($Ok -is [string]) { $Ok } elseif ($Ok) { 'PASS' } else { 'FAIL' }
    $results.Add([pscustomobject]@{ Test = $Name; Result = $r; Detail = $Detail })
    Write-Host ("{0}  {1}  {2}" -f $r, $Name, $Detail)
}
function Host-Since($t) { Get-LogSince $HostLog $t }

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -Namespace M2 -Name U -MemberDefinition @'
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string n);
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p, IntPtr a, string c, string n);
[DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern int GetWindowRgnBox(IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern void mouse_event(uint f, uint x, uint y, uint d, IntPtr e);
[DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint f, IntPtr e);
[DllImport("shell32.dll")] public static extern IntPtr SHAppBarMessage(uint msg, ref APPBARDATA d);
public struct RECT { public int L, T, R, B; }
[StructLayout(LayoutKind.Sequential)] public struct APPBARDATA {
  public int cbSize; public IntPtr hWnd; public uint msg; public uint edge; public RECT rc; public IntPtr lParam; }
'@

function Get-Pill { [M2.U]::FindWindow('Vitrail.Glass', 'Vitrail system monitor') }
function Get-Panel { [M2.U]::FindWindow('Vitrail.Glass', 'Vitrail system monitor details') }
function Test-Shown($h) { $h -ne [IntPtr]::Zero -and [M2.U]::IsWindowVisible($h) }
# The visible part of a window: the monitor pill's window is always as wide as the unfolded pill.
function Get-Rect($h) {
    $r = New-Object M2.U+RECT; [void][M2.U]::GetWindowRect($h, [ref]$r)
    $g = New-Object M2.U+RECT
    if ([M2.U]::GetWindowRgnBox($h, [ref]$g) -gt 1) { $left = $r.L; $r.L = $left + $g.L; $r.R = $left + $g.R }
    $r
}
function Get-ClipPill { [M2.U]::FindWindow('Vitrail.Glass', 'Vitrail clipboard') }
function Click-Arrow {
    Show-Taskbar
    $r = Get-Rect (Get-Pill)
    Move-Mouse ($r.L + 12) ([int](($r.T + $r.B) / 2))
    [Threading.Thread]::Sleep(250)
    [M2.U]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    [M2.U]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
}
function Move-Mouse($x, $y) { [System.Windows.Forms.Cursor]::Position = New-Object System.Drawing.Point($x, $y) }
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
function Show-Taskbar { Move-Mouse ([int]($screen.Width * 0.3)) ($screen.Bottom - 1); [Threading.Thread]::Sleep(900) }
function Click-Pill {
    Show-Taskbar
    $r = Get-Rect (Get-Pill)
    Move-Mouse ([int](($r.L + $r.R) / 2)) ([int](($r.T + $r.B) / 2))
    [Threading.Thread]::Sleep(250)
    [M2.U]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    [M2.U]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
}
function Get-AutoHide {
    $d = New-Object M2.U+APPBARDATA
    $d.cbSize = [Runtime.InteropServices.Marshal]::SizeOf($d)
    ([int64][M2.U]::SHAppBarMessage(4, [ref]$d) -band 1) -ne 0   # ABM_GETSTATE, ABS_AUTOHIDE
}
# Taskbar landmarks, in screen pixels.
function Get-Landmarks {
    $tb = [M2.U]::FindWindow('Shell_TrayWnd', [NullString]::Value)
    $start = [M2.U]::FindWindowEx($tb, [IntPtr]::Zero, 'Start', [NullString]::Value)
    $tray = [M2.U]::FindWindowEx($tb, [IntPtr]::Zero, 'TrayNotifyWnd', [NullString]::Value)
    $b = Get-Rect $tb
    $s = Get-Rect $start
    $center = [int](($b.L + $b.R) / 2)
    [pscustomobject]@{ Taskbar = $b; StartLeft = $s.L; AppsRight = 2 * $center - $s.L; TrayLeft = (Get-Rect $tray).L }
}

# Shown, inside the taskbar's height, and between the apps and the tray or left of the apps.
function Test-Placed {
    $lm = Get-Landmarks
    $p = Get-Rect (Get-Pill)
    $inside = $p.T -ge $lm.Taskbar.T -and $p.B -le $lm.Taskbar.B
    $clear = ($p.L -ge $lm.AppsRight -and $p.R -le $lm.TrayLeft) -or ($p.R -le $lm.StartLeft)
    (Test-Shown (Get-Pill)) -and $inside -and $clear
}
function Get-PlacementText {
    $lm = Get-Landmarks
    $p = Get-Rect (Get-Pill)
    "pill $($p.L)-$($p.R), apps $($lm.StartLeft)-$($lm.AppsRight), tray $($lm.TrayLeft)"
}

$settingsPath = Join-Path $Data 'settings.ini'
$settingsBackup = [IO.File]::ReadAllText($settingsPath)
function Set-Monitor([string]$Key, [string]$Value) {
    $text = [IO.File]::ReadAllText($settingsPath)
    $text = $text -replace "(?m)^$Key=.*$", "$Key=$Value"
    [IO.File]::WriteAllText($settingsPath, $text)
}
if ($settingsBackup -notmatch '(?m)^\[Monitor\]') { throw 'settings.ini has no [Monitor] section. Start Vitrail once first.' }

if (-not (Test-Path $Exe)) { throw "Build first: $Exe not found." }
Stop-VitrailAll
$mouseBefore = [System.Windows.Forms.Cursor]::Position
$testStart = Get-Date
$fullscreen = $null
try {
    # 1. Start: the pill appears in a free slot of the taskbar.
    $t = Get-Date
    Start-Vitrail
    Check 'Monitor starts' (Wait-Until { (Host-Since $t) -match 'System monitor started' } 20000)
    Show-Taskbar
    Check 'Pill is shown' (Wait-Until { Test-Shown (Get-Pill) } 5000)
    $lm = Get-Landmarks
    Check 'Pill sits inside the taskbar, clear of apps and tray' (Test-Placed) (Get-PlacementText)

    # 2. Panel: click opens it above the taskbar, Esc closes it, a second click toggles it closed.
    Click-Pill
    Check 'Click opens the panel' (Wait-Until { Test-Shown (Get-Panel) } 3000)
    $q = Get-Rect (Get-Panel)
    Check 'Panel sits above the taskbar, on screen' ($q.B -le $lm.Taskbar.T -and $q.L -ge $screen.Left -and $q.R -le $screen.Right) "panel $($q.L),$($q.T)-$($q.R),$($q.B)"
    [Threading.Thread]::Sleep(1500)
    [M2.U]::keybd_event(0x1B, 0, 0, [IntPtr]::Zero); [M2.U]::keybd_event(0x1B, 0, 2, [IntPtr]::Zero)
    Check 'Esc closes the panel' (Wait-Until { -not (Test-Shown (Get-Panel)) } 3000)
    [Threading.Thread]::Sleep(400)
    Click-Pill
    [void](Wait-Until { Test-Shown (Get-Panel) } 3000)
    [Threading.Thread]::Sleep(800)
    Click-Pill
    Check 'Clicking the pill again closes the panel' (Wait-Until { -not (Test-Shown (Get-Panel)) } 3000)

    # 3. Folding: the clipboard button stays right beside the pill, and shown all the way.
    if (Test-Shown (Get-ClipPill)) {
        foreach ($step in 1, 2) {
            $before = Get-Rect (Get-Pill)
            Click-Arrow
            $hidden = 0
            for ($i = 0; $i -lt 40; $i++) {
                if (-not (Test-Shown (Get-ClipPill))) { $hidden++ }
                [Threading.Thread]::Sleep(15)
            }
            $p = Get-Rect (Get-Pill); $c = Get-Rect (Get-ClipPill)
            $what = if ($p.R - $p.L -gt $before.R - $before.L) { 'Unfolding' } else { 'Folding' }
            Check "$what keeps the clipboard button beside the pill" ($hidden -eq 0 -and $p.R -eq $before.R -and $p.R - $p.L -ne $before.R - $before.L -and $c.R -lt $p.L -and $p.L - $c.R -le 16 -and (Test-Placed)) "clipboard $($c.L)-$($c.R), $(Get-PlacementText)"
        }
    } else {
        Check 'Folding with the clipboard button' 'SKIP' 'the button is not shown'
    }

    # 4. Live settings.
    foreach ($pos in 'left', 'right') {
        Set-Monitor 'Position' $pos
        [Threading.Thread]::Sleep(1500)
        Show-Taskbar
        $p = Get-Rect (Get-Pill)
        $ok = if ($pos -eq 'left') { $p.R -le $lm.StartLeft } else { $p.L -ge $lm.AppsRight -and $p.R -le $lm.TrayLeft }
        Check "Position=$pos" ((Test-Shown (Get-Pill)) -and $ok) "pill $($p.L)-$($p.R)"
    }
    Set-Monitor 'Position' 'auto'
    Set-Monitor 'Enabled' '0'
    Check 'Enabled=0 removes the pill' (Wait-Until { (Get-Pill) -eq [IntPtr]::Zero } 5000)
    Set-Monitor 'Enabled' '1'
    Show-Taskbar
    Check 'Enabled=1 brings it back' (Wait-Until { Test-Shown (Get-Pill) } 5000)

    # 5. Auto-hide: the pill follows the taskbar (only if auto-hide is already on; not changed here).
    if (Get-AutoHide) {
        Move-Mouse ([int]($screen.Width / 2)) ([int]($screen.Height / 3))
        Check 'Pill hides with the auto-hidden taskbar' (Wait-Until { -not (Test-Shown (Get-Pill)) } 4000)
        Show-Taskbar
        Check 'Pill comes back when the taskbar slides in' (Wait-Until { Test-Shown (Get-Pill) } 4000)
    } else {
        Check 'Auto-hide following' 'SKIP' 'taskbar auto-hide is off'
    }

    # 6. Full screen: a borderless window covering the monitor hides the pill.
    $fs = Join-Path $env:TEMP 'vitrail-fullscreen.ps1'
    Set-Content $fs -Encoding utf8 -Value @'
Add-Type -AssemblyName System.Windows.Forms
$f = New-Object System.Windows.Forms.Form
$f.FormBorderStyle = 'None'; $f.WindowState = 'Maximized'; $f.BackColor = 'DarkSlateGray'; $f.TopMost = $true
$f.Add_Shown({ $f.Activate() })
[System.Windows.Forms.Application]::Run($f)
'@
    $fullscreen = Start-Process powershell -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$fs`"" -PassThru
    Check 'Pill hides behind a full-screen app' (Wait-Until { -not (Test-Shown (Get-Pill)) } 8000)
    Stop-Process -Id $fullscreen.Id -ErrorAction SilentlyContinue
    $fullscreen = $null
    Show-Taskbar
    Check 'Pill returns after the full-screen app closes' (Wait-Until { Test-Shown (Get-Pill) } 6000)

    # 7. Safe mode: the shell is restored but the monitor keeps running.
    $t = Get-Date
    Send-Vitrail '--shell-off'
    [Threading.Thread]::Sleep(1500)
    Show-Taskbar
    Check 'Monitor stays in safe mode' (Test-Shown (Get-Pill))
    Send-Vitrail '--shell-on'
    [Threading.Thread]::Sleep(1500)

    # 8. Explorer restart: the tracker reattaches and the pill returns.
    $old = (Get-ShellExplorer).Id
    $t = Get-Date
    Send-Vitrail '--restart-explorer'
    $ok = Wait-Until { $n = Get-ShellExplorer; $n -and $n.Id -ne $old } 30000
    [Threading.Thread]::Sleep(4000)
    Show-Taskbar
    Check 'Pill returns after an Explorer restart' ($ok -and (Wait-Until { Test-Shown (Get-Pill) } 20000))
    # Watch it for a few seconds: it must never sit over the tray while the new taskbar fills in.
    $bad = @()
    for ($i = 0; $i -lt 16; $i++) {
        if ((Test-Shown (Get-Pill)) -and -not (Test-Placed)) { $bad += Get-PlacementText }
        [Threading.Thread]::Sleep(250)
    }
    Check 'Pill is placed correctly on the new taskbar' ((Test-Placed) -and $bad.Count -eq 0) ((Get-PlacementText) + $(if ($bad) { "; wrong at times: $($bad[0])" }))

    $errors = @(Host-Since $testStart) -match 'could not|failed|error'
    Check 'No errors in vitrail.log' ($errors.Count -eq 0) ($errors -join ' | ')
} finally {
    if ($fullscreen) { Stop-Process -Id $fullscreen.Id -ErrorAction SilentlyContinue }
    [IO.File]::WriteAllText($settingsPath, $settingsBackup)
    [System.Windows.Forms.Cursor]::Position = $mouseBefore
    Stop-VitrailAll
}

$failed = @($results | Where-Object Result -eq 'FAIL').Count
Write-Host ''
Write-Host ("{0} passed, {1} failed, {2} skipped" -f @($results | Where-Object Result -eq 'PASS').Count, $failed,
    @($results | Where-Object Result -eq 'SKIP').Count)
exit $failed
