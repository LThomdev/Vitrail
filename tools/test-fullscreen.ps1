# Tests the app bar over full-screen apps (FullscreenBar), and clicks on Vitrail's pills while the taskbar
# has the focus. Moves the mouse, covers the screen with a striped window and switches the taskbar's
# auto-hide off and on again.
#
#   powershell -STA -ExecutionPolicy Bypass -File tools\test-fullscreen.ps1
#
# Leaves Vitrail stopped, and settings.ini and auto-hide as they were. Don't touch the mouse meanwhile. It
# clicks only on its own window, the taskbar and Vitrail's windows, and stops if anything else is in the way.

. (Join-Path $PSScriptRoot 'lib.ps1')
$ErrorActionPreference = 'Stop'
$results = [System.Collections.Generic.List[object]]::new()
function Check([string]$Name, $Ok, [string]$Detail = '') {
    $r = if ($Ok) { 'PASS' } else { 'FAIL' }
    $results.Add([pscustomobject]@{ Test = $Name; Result = $r })
    Write-Host ("{0}  {1}  {2}" -f $r, $Name, $Detail)
}
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices; using System.Text;
public static class FS {
  public struct RECT { public int L, T, R, B; }
  public struct POINT { public int X, Y; }
  [StructLayout(LayoutKind.Sequential)] struct BAR { public int cb; public IntPtr h; public uint m, e; public RECT r; public IntPtr l; }
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string n);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p, IntPtr a, string c, string n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] static extern int GetWindowRgnBox(IntPtr h, out RECT r);
  [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(POINT p);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] static extern int GetWindowLong(IntPtr h, int i);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int x, int y, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern void keybd_event(byte v, byte s, uint f, IntPtr e);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("shell32.dll")] static extern UIntPtr SHAppBarMessage(uint m, ref BAR d);
  public static string Class(IntPtr h) { var s = new StringBuilder(128); GetClassName(h, s, 128); return s.ToString(); }
  public static string At(int x, int y) { var p = new POINT(); p.X = x; p.Y = y; return Class(WindowFromPoint(p)); }
  public static bool Topmost(IntPtr h) { return (GetWindowLong(h, -20) & 8) != 0; }
  // The visible part: the monitor pill's window is always as wide as the unfolded pill.
  public static RECT Rect(IntPtr h) { RECT r, g; GetWindowRect(h, out r); if (GetWindowRgnBox(h, out g) > 1) { int l = r.L; r.L = l + g.L; r.R = l + g.R; } return r; }
  public static long State() { var d = new BAR(); d.cb = Marshal.SizeOf(d); return (long)SHAppBarMessage(4, ref d); }
  public static void SetState(long s) { var d = new BAR(); d.cb = Marshal.SizeOf(d); d.l = (IntPtr)s; SHAppBarMessage(10, ref d); }
}
'@
[void][FS]::SetProcessDPIAware()
$W = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds.Width; $H = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds.Height
function Wait($ms) { [Threading.Thread]::Sleep($ms) }
# Real (injected) mouse moves: SetCursorPos alone does not reach the taskbar's XAML.
function Glide([int]$x, [int]$y) {
    $c = [System.Windows.Forms.Cursor]::Position; $v = [System.Windows.Forms.SystemInformation]::VirtualScreen
    $n = [Math]::Max(1, [int]([Math]::Max([Math]::Abs($x - $c.X), [Math]::Abs($y - $c.Y)) / 14))
    foreach ($i in 1..$n) {
        $px = $c.X + ($x - $c.X) * $i / $n; $py = $c.Y + ($y - $c.Y) * $i / $n
        [FS]::mouse_event(0xC001, [int](($px + 0.5 - $v.X) * 65536 / $v.Width), [int](($py + 0.5 - $v.Y) * 65536 / $v.Height), 0, [IntPtr]::Zero)
        Wait 6
    }
}
function Press($x, $y) {
    Glide $x $y; Wait 250
    $under = [FS]::At($x, $y)
    if ($under -notmatch '^(WindowsForms10|Vitrail\.Glass|Vitrail\.Edge|Shell_TrayWnd|MSTask|ReBar|TrayNotify|Start$)') { throw "Not clicking: $under is under the pointer." }
    [FS]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); Wait 40; [FS]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
}
function Esc { [FS]::keybd_event(0x1B, 0, 0, [IntPtr]::Zero); Wait 40; [FS]::keybd_event(0x1B, 0, 2, [IntPtr]::Zero) }
function Bar { [FS]::FindWindow('Shell_TrayWnd', [NullString]::Value) }
function Pill($title) { [FS]::FindWindow('Vitrail.Glass', $title) }
function Shown($title) { [FS]::IsWindowVisible((Pill $title)) }
function Front { [FS]::Class([FS]::GetForegroundWindow()) }
# In front of the full-screen window and on the screen.
function BarUp { [FS]::Topmost((Bar)) -and [FS]::Rect((Bar)).T -lt $H - 20 }
function Behind { -not [FS]::Topmost((Bar)) }
function Say { "top $([FS]::Rect((Bar)).T), topmost $([FS]::Topmost((Bar))), in front: $(Front)" }
function Edge($x) { Glide $x ($H - 200); Glide $x ($H - 1); Wait 1000 }
function Away { Glide ([int]($W * 0.3)) ([int]($H * 0.4)); Wait 1700 }

$ini = Join-Path $Data 'settings.ini'
$script:form = $null
$formCode = @'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -Namespace D -Name P -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();'; [void][D.P]::SetProcessDPIAware()
# Topmost until it has been clicked, so that the first click can only land on it.
$f = New-Object System.Windows.Forms.Form -Property @{ Text = 'Vitrail full-screen test'; FormBorderStyle = 'None'; WindowState = 'Maximized'; BackColor = 'DarkSlateGray'; TopMost = $true }
$f.add_Paint({ param($s, $e) for ($x = 0; $x -lt 8000; $x += 160) { $e.Graphics.FillRectangle([System.Drawing.Brushes]::Goldenrod, $x, 0, 80, 5000) } })
$f.add_MouseUp({ $f.TopMost = $false; $f.Activate() })
$t = New-Object System.Windows.Forms.Timer; $t.Interval = 180000; $t.add_Tick({ $f.Close() }); $t.Start()
[System.Windows.Forms.Application]::Run($f)
'@
function Open-Fullscreen {
    $code = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($formCode))
    $script:form = Start-Process powershell "-NoProfile -EncodedCommand $code" -PassThru -WindowStyle Hidden
    $x = [int]($W * 0.3); $y = [int]($H * 0.4)
    if (-not (Wait-Until { [FS]::At($x, $y) -like 'WindowsForms10*' } 20000)) { throw 'The full-screen window did not open.' }
    Wait 500; Press $x $y; Wait 2500
    if ((Front) -notlike 'WindowsForms10*') { throw "The full-screen window is not in front: $(Front)" }
}
function Close-Fullscreen { if ($form -and -not $form.HasExited) { $form.Kill(); Wait 1500 } }
function Set-Mode($mode) {
    $text = [IO.File]::ReadAllText($ini) -replace '(?m)^FullscreenBar=\w+', "FullscreenBar=$mode"
    [IO.File]::WriteAllText($ini, $text); Wait 1300
}

Stop-VitrailAll
$iniBefore = [IO.File]::ReadAllBytes($ini); $state = [FS]::State(); $mouse = [System.Windows.Forms.Cursor]::Position
$start = Get-Date
try {
    Start-Vitrail
    if (-not (Wait-Until { (Get-LogSince $HostLog $start) -match 'styling DLL connected' } 40000)) { throw 'Vitrail did not start.' }
    Wait 3000
    Check 'settings.ini has FullscreenBar' ([IO.File]::ReadAllText($ini) -match '(?m)^FullscreenBar=')
    [FS]::SetState(1); Wait 1000

    foreach ($p in @('Vitrail clipboard', 'Vitrail clipboard history'), @('Vitrail system monitor', 'Vitrail system monitor details')) {
        Edge ([int]($W * 0.25))
        if (-not (Shown $p[0])) { Write-Host "SKIP  $($p[0]): not on the taskbar"; continue }
        Press ([int]($W * 0.25)) ($H - 10); Wait 500
        $front = Front; $r = [FS]::Rect((Pill $p[0]))
        Press ([int](($r.L + $r.R) / 2 + 8)) ($H - 24); Wait 800
        Check "$($p[0]): a click works while the taskbar has the focus" ($front -eq 'Shell_TrayWnd' -and (Shown $p[1])) "had the focus: $front"
        Esc; Wait 800
    }

    Set-Mode 'apps'
    Open-Fullscreen
    Check 'Full screen: the taskbar is behind the app' (Behind) (Say)
    Edge ([int]($W * 0.15))
    Check 'apps: the left part of the edge brings the bar up' (BarUp) (Say)
    $mid = [int]($W / 2)
    Check 'apps: only the app buttons take the pointer' ([FS]::At($mid, $H - 24) -notlike 'WindowsForms10*' -and [FS]::At($W - 100, $H - 24) -like 'WindowsForms10*' -and [FS]::At(60, $H - 24) -like 'WindowsForms10*')
    Check 'apps: the pills stay away' (-not (Shown 'Vitrail clipboard') -and -not (Shown 'Vitrail system monitor'))
    Check 'apps: the app keeps the focus' ((Front) -like 'WindowsForms10*') (Front)
    Wait 1500; Check 'apps: the bar stays while the pointer rests there' (BarUp) (Say)
    Away; Check 'apps: the bar goes when the pointer leaves' (Behind) (Say)
    Edge ([int]($W * 0.85)); Check 'apps: the right part of the edge works too' (BarUp) (Say)
    Away

    Edge $mid
    $s = [FS]::Rect([FS]::FindWindowEx((Bar), [IntPtr]::Zero, 'Start', [NullString]::Value))
    Press ([int](($s.L + $s.R) / 2)) ($H - 22); Wait 1500
    Check 'apps: Start opens over the app, without the pills' ((Front) -eq 'Windows.UI.Core.CoreWindow' -and -not (Shown 'Vitrail system monitor')) (Front)
    Esc; Wait 800; Away
    Press ([int]($W * 0.3)) ([int]($H * 0.4)); Wait 1500
    Check 'apps: back behind the app after Start' ((Behind) -and (Front) -like 'WindowsForms10*') (Say)

    Set-Mode 'all'
    Edge ([int]($W * 0.25))
    Check 'all: the whole taskbar comes up' ((BarUp) -and [FS]::At($W - 100, $H - 24) -notlike 'WindowsForms10*') (Say)
    if (Shown 'Vitrail system monitor') {
        $r = [FS]::Rect((Pill 'Vitrail system monitor'))
        Press ([int](($r.L + $r.R) / 2 + 8)) ($H - 24); Wait 900
        Check 'all: the monitor pill is there and opens its panel' (Shown 'Vitrail system monitor details')
        Press ([int]($W * 0.3)) ([int]($H * 0.4)); Wait 1800
        Check 'all: back behind the app after using a panel' (Behind) (Say)
    } else { Check 'all: the monitor pill is there' $false }

    Set-Mode 'off'
    Edge ([int]($W * 0.25)); Check 'off: the edge does nothing' (Behind) (Say); Away

    Set-Mode 'apps'
    [FS]::SetState(2); Wait 1500
    Press ([int]($W * 0.3)) ([int]($H * 0.4)); Wait 1000
    Check 'No auto-hide: the taskbar is behind the app' (Behind) (Say)
    Edge ([int]($W * 0.25)); Check 'No auto-hide: the edge brings it up' (BarUp) (Say)
    Away; Check 'No auto-hide: it goes when the pointer leaves' (Behind) (Say)
    [FS]::SetState(1); Wait 1500

    Edge ([int]($W * 0.25)); $was = BarUp
    Get-Process Vitrail | Stop-Process -Force; Wait 1500
    Check 'Vitrail ended while the bar was up: the taskbar goes back' ($was -and (Behind)) (Say)
    Away; Close-Fullscreen
    Check 'Full screen over: the taskbar is on top again' ([FS]::Topmost((Bar))) (Say)
    Edge $mid
    Check 'and all of it takes the pointer again' ([FS]::At($W - 100, $H - 24) -match 'Tray|Shell|Bridge') ([FS]::At($W - 100, $H - 24))
    $errors = @(Get-LogSince $TapLog $start) -match 'could not|failed|error'
    Check 'No errors in tap.log' ($errors.Count -eq 0) ($errors -join ' | ')
} finally {
    Close-Fullscreen
    [FS]::SetState($state)
    [IO.File]::WriteAllBytes($ini, $iniBefore)
    [System.Windows.Forms.Cursor]::Position = $mouse
    Stop-VitrailAll
}
$failed = @($results | Where-Object Result -eq 'FAIL').Count
Write-Host ("`n{0} passed, {1} failed" -f @($results | Where-Object Result -eq 'PASS').Count, $failed)
exit $failed
