# Milestone 4 test: clipboard history. Opens a small test window, sends keys to it and to the panel, and
# uses the clipboard.
#
#   powershell -STA -ExecutionPolicy Bypass -File tools\test-m4.ps1 [-Shots <folder>]
#
# Moves the mouse too. The real history is moved aside first and put back at the end, as are settings.ini and the clipboard's
# text or image. Leaves Vitrail running if it was running. Don't type or touch the mouse while it runs.
param([string]$Shots = '')

. (Join-Path $PSScriptRoot 'lib.ps1')
$ErrorActionPreference = 'Stop'
if ([Threading.Thread]::CurrentThread.GetApartmentState() -ne 'STA') { throw 'Run with powershell -STA (the clipboard needs it).' }
$results = [System.Collections.Generic.List[object]]::new()
function Check([string]$Name, $Ok, [string]$Detail = '') {
    $r = if ($Ok) { 'PASS' } else { 'FAIL' }
    $results.Add([pscustomobject]@{ Test = $Name; Result = $r; Detail = $Detail })
    Write-Host ("{0}  {1}  {2}" -f $r, $Name, $Detail)
}

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -Namespace M4 -Name U -MemberDefinition @'
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string n);
[DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint f, IntPtr e);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
[DllImport("user32.dll")] public static extern void mouse_event(uint f, int x, int y, uint d, IntPtr e);
[DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
public struct RECT { public int L, T, R, B; }
'@
$VK = @{ Win = 0x5B; Alt = 0x12; V = 0x56; Enter = 0x0D; Esc = 0x1B; Down = 0x28; Del = 0x2E; Ctrl = 0x11; P = 0x50 }
function Wait-Ms([int]$Ms) {  # keeps the test window responsive
    $until = [DateTime]::Now.AddMilliseconds($Ms)
    while ([DateTime]::Now -lt $until) { [System.Windows.Forms.Application]::DoEvents(); [Threading.Thread]::Sleep(10) }
}
function Key([int[]]$Keys) {
    foreach ($k in $Keys) { [M4.U]::keybd_event($k, 0, 0, [IntPtr]::Zero); Wait-Ms 20 }
    [array]::Reverse($Keys)
    foreach ($k in $Keys) { [M4.U]::keybd_event($k, 0, 2, [IntPtr]::Zero); Wait-Ms 20 }
}
function Pill { [M4.U]::FindWindow('Vitrail.Glass', 'Vitrail clipboard') }
function Panel { [M4.U]::FindWindow('Vitrail.Glass', 'Vitrail clipboard history') }
function Panel-Open { [M4.U]::IsWindowVisible((Panel)) }
$clipDir = Join-Path $Data 'clipboard'
function Files([string]$Ext) { @(Get-ChildItem $clipDir -Filter "*.$Ext" -ErrorAction SilentlyContinue).Count }
# .NET's clipboard calls fail now and then when another program is reading the clipboard.
function Retry([scriptblock]$Do) {
    foreach ($i in 1..8) { try { & $Do; return } catch { if ($i -eq 8) { throw }; Wait-Ms 150 } }
}
function Copy-Text([string]$Text) { Retry { [System.Windows.Forms.Clipboard]::SetText($Text) }; Wait-Ms 500 }
function Set-Data([System.Windows.Forms.DataObject]$Object, [int]$Ms = 500) {
    Retry { [System.Windows.Forms.Clipboard]::SetDataObject($Object, $true) }; Wait-Ms $Ms
}
function Focus-Form {
    if ([M4.U]::GetForegroundWindow() -ne $form.Handle) {
        Key @(0xE8)  # an unassigned key: having sent input lets this process set the foreground window
        [void][M4.U]::SetForegroundWindow($form.Handle); $form.Activate()
    }
    [void]$box.Focus(); Wait-Ms 250
    if ([M4.U]::GetForegroundWindow() -ne $form.Handle) { throw 'The test window is not in front.' }
}
function Open-Panel {
    Focus-Form
    Key @($VK.Win, $VK.Alt, $VK.V); Wait-Ms 400
    if (-not (Panel-Open)) { throw 'The panel did not open.' }
}
# Types in the panel only while it is really in front, never into another window.
function Panel-Key([int[]]$Keys) {
    if ([M4.U]::GetForegroundWindow() -ne (Panel)) { throw 'The panel is not in front.' }
    Key $Keys; Wait-Ms 120
}
function Panel-Type([string]$Text) {
    foreach ($c in $Text.ToCharArray()) { [void][M4.U]::SendMessage((Panel), 0x102, [IntPtr][int]$c, [IntPtr]::Zero) }
    Wait-Ms 150
}
function Click([int]$X, [int]$Y) {
    [System.Windows.Forms.Cursor]::Position = New-Object System.Drawing.Point($X, $Y); Wait-Ms 150
    [M4.U]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); Wait-Ms 40; [M4.U]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero); Wait-Ms 300
}
# Clicks a spot in the panel (DIPs), only while the panel is in front.
function Panel-Click([int]$X, [int]$Y) {
    if ([M4.U]::GetForegroundWindow() -ne (Panel)) { throw 'The panel is not in front.' }
    $scale = [M4.U]::GetDpiForWindow((Panel)) / 96
    $r = New-Object M4.U+RECT; [void][M4.U]::GetWindowRect((Panel), [ref]$r)
    Click ([int]($r.L + $X * $scale)) ([int]($r.T + $Y * $scale))
}
function Shot([string]$Name) {
    if (-not $Shots) { return }
    $r = New-Object M4.U+RECT
    [void][M4.U]::GetWindowRect((Panel), [ref]$r)
    $bmp = New-Object System.Drawing.Bitmap ($r.R - $r.L + 40), ($r.B - $r.T + 90)
    [System.Drawing.Graphics]::FromImage($bmp).CopyFromScreen($r.L - 20, $r.T - 20, 0, 0, $bmp.Size)
    $bmp.Save((Join-Path $Shots "$Name.png")); $bmp.Dispose()
}
function Use-First([string]$Search) {
    $box.Clear(); Open-Panel; Panel-Type $Search; Panel-Key @($VK.Enter); Wait-Ms 700
    $box.Text
}

$pointer = [System.Windows.Forms.Cursor]::Position
$wasRunning = [bool](Get-Process Vitrail -ErrorAction SilentlyContinue)
$savedText = if ([System.Windows.Forms.Clipboard]::ContainsText()) { [System.Windows.Forms.Clipboard]::GetText() }
$savedImage = if (-not $savedText -and [System.Windows.Forms.Clipboard]::ContainsImage()) { [System.Windows.Forms.Clipboard]::GetImage() }
Stop-VitrailAll
$ini = Join-Path $Data 'settings.ini'
$iniBytes = [IO.File]::ReadAllBytes($ini)
$aside = Join-Path $Data 'clipboard-before-test'
if (Test-Path $aside) { throw "$aside exists: an earlier run did not finish. Look at it first." }
if (Test-Path $clipDir) { Rename-Item $clipDir $aside }
$form = New-Object System.Windows.Forms.Form -Property @{ Text = 'Vitrail clipboard test'; Width = 460; Height = 220; TopMost = $true; StartPosition = 'Manual'; Left = 60; Top = 60 }
$box = New-Object System.Windows.Forms.TextBox -Property @{ Multiline = $true; Dock = 'Fill'; MaxLength = 0 }
$form.Controls.Add($box)

function Start-AndWait {
    $script:t0 = Get-Date
    Start-Vitrail
    if (-not (Wait-Until { (Get-LogSince $HostLog $t0) -match 'Clipboard history started' } 30000)) { throw 'The clipboard history did not start.' }
    Wait-Ms 800
}

try {
    $form.Show(); Wait-Ms 300
    Start-AndWait
    $log = Get-LogSince $HostLog $t0
    Check 'starts empty' ($log -match 'started with 0 items')
    Check 'hotkey Win+Alt+V registered' ($log -match 'Clipboard hotkey registered')
    Check 'settings.ini has [Clipboard]' ((Get-Content $ini) -contains '[Clipboard]')

    # Text
    Copy-Text 'first apple'
    Copy-Text 'second banana'
    $long = ('lorem cherry ' * 400).Trim()
    Copy-Text $long
    Check 'a long text goes to its own file' ((Files 'txt') -eq 1) "$(Files 'txt') file(s)"
    Check 'paste: short text' ((Use-First 'apple') -eq 'first apple') $box.Text
    Check 'panel closed after use' (-not (Panel-Open))
    Check 'focus is back in the window' ([M4.U]::GetForegroundWindow() -eq $form.Handle)
    Check 'paste: the whole long text' ((Use-First 'cherry') -eq $long) "$($box.Text.Length) of $($long.Length) characters"
    Copy-Text $long
    Check 'a repeat is not stored twice' ((Files 'txt') -eq 1) "$(Files 'txt') file(s)"

    # What apps mark as private
    foreach ($mark in 'ExcludeClipboardContentFromMonitorProcessing', 'Clipboard Viewer Ignore', 'CanIncludeInClipboardHistory') {
        $t = Get-Date
        $d = New-Object System.Windows.Forms.DataObject
        $d.SetData([System.Windows.Forms.DataFormats]::UnicodeText, "secret $mark")
        $d.SetData($mark, (New-Object IO.MemoryStream (, [byte[]](0, 0, 0, 0))))
        Set-Data $d
        Check "private copy skipped ($mark)" ((Get-LogSince $HostLog $t) -match 'marked it as private')
    }
    Open-Panel; Panel-Type 'secret'; Shot 'no-matches'
    Panel-Key @($VK.Enter); Check 'nothing private in the list' (Panel-Open) 'Enter found nothing to use'
    Panel-Key @($VK.Esc); Check 'Esc clears the search first' (Panel-Open)
    Panel-Key @($VK.Esc); Check 'Esc then closes the panel' (-not (Panel-Open))

    # Images: a plain bitmap, and a PNG with transparency
    $image = New-Object System.Drawing.Bitmap 300, 120
    $g = [System.Drawing.Graphics]::FromImage($image)
    $g.Clear([System.Drawing.Color]::SteelBlue)
    $g.FillRectangle([System.Drawing.Brushes]::Gold, 0, 0, 100, 40)  # top left, to catch a flipped image
    $g.Dispose()
    Retry { [System.Windows.Forms.Clipboard]::SetImage($image) }; Wait-Ms 900
    Check 'image stored with a thumbnail' ((Files 'png') -eq 1 -and (Files 'thumb') -eq 1) "$(Files 'png') image(s)"
    Retry { [System.Windows.Forms.Clipboard]::SetImage($image) }; Wait-Ms 900
    Check 'the same image is stored once' ((Files 'png') -eq 1) "$(Files 'png') image(s)"
    $clear = New-Object System.Drawing.Bitmap 64, 64, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($clear); $g.FillEllipse([System.Drawing.Brushes]::Crimson, 8, 8, 48, 48); $g.Dispose()
    $stream = New-Object IO.MemoryStream; $clear.Save($stream, [System.Drawing.Imaging.ImageFormat]::Png)
    $d = New-Object System.Windows.Forms.DataObject; $d.SetData('PNG', $false, $stream); Set-Data $d 900
    Check 'PNG stored as it is' ((Files 'png') -eq 2) "$(Files 'png') image(s)"
    Copy-Text 'after the images'

    Open-Panel; Shot 'list'
    foreach ($i in 1..3) { Panel-Key @($VK.Down) }  # after the images, the PNG, the bitmap
    Shot 'selected'
    Panel-Key @($VK.Enter); Wait-Ms 700
    $back = [System.Windows.Forms.Clipboard]::GetImage()
    $ok = $back -and $back.Width -eq 300 -and $back.Height -eq 120
    if ($ok) {
        $a = $back.GetPixel(20, 20); $b = $back.GetPixel(20, 100); $c = $back.GetPixel(250, 20)
        $ok = $a.R -eq 255 -and $a.G -eq 215 -and $b.B -eq 180 -and $c.B -eq 180
    }
    Check 'image comes back the same, right way up' $ok
    Check 'and as PNG' ([System.Windows.Forms.Clipboard]::ContainsData('PNG'))

    # Nothing readable on disk
    $plain = $false
    foreach ($f in Get-ChildItem $clipDir) {
        $bytes = [IO.File]::ReadAllBytes($f.FullName)
        $asText = [Text.Encoding]::Unicode.GetString($bytes) + [Text.Encoding]::GetEncoding(28591).GetString($bytes)
        if ($asText -match 'apple|cherry|banana|IHDR') { $plain = $true }
    }
    Check 'files are encrypted' (-not $plain)
    Check 'the log never shows content' (-not ((Get-LogSince $HostLog $t0) -match 'apple|cherry|banana|secret'))

    # Pin, remove, clear
    Open-Panel; Panel-Type 'banana'; Panel-Key @($VK.Ctrl, $VK.P); Panel-Key @($VK.Esc); Shot 'pinned'
    Panel-Type 'apple'; Panel-Key @($VK.Del); Panel-Key @($VK.Esc)
    Panel-Type 'apple'; Panel-Key @($VK.Enter); Check 'Del removes an item' (Panel-Open)
    Panel-Key @($VK.Esc)
    Panel-Click 320 24; Shot 'clear-asks'; Check 'Clear asks first' ((Files 'png') -eq 2)
    Panel-Click 320 24
    Check 'Clear deletes the unpinned files' ((Files 'png') -eq 0 -and (Files 'txt') -eq 0 -and (Files 'thumb') -eq 0)
    Shot 'cleared'
    Panel-Key @($VK.Esc)

    # The pill on the taskbar (slides in if the taskbar auto-hides), and a click on an item
    $screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    Focus-Form; $box.Clear()
    $r = New-Object M4.U+RECT; [void][M4.U]::GetWindowRect((Pill), [ref]$r)
    [System.Windows.Forms.Cursor]::Position = New-Object System.Drawing.Point((($r.L + $r.R) / 2), ($screen.Bottom - 1))
    foreach ($i in 1..10) { [M4.U]::mouse_event(1, 0, 0, 0, [IntPtr]::Zero); Wait-Ms 100 }
    Check 'pill shows on the taskbar' ([M4.U]::IsWindowVisible((Pill)))
    [void][M4.U]::GetWindowRect((Pill), [ref]$r)
    Click (($r.L + $r.R) / 2) (($r.T + $r.B) / 2)
    Check 'click on the pill opens the panel' (Panel-Open); Shot 'from-pill'
    Panel-Click 120 130; Wait-Ms 600
    Check 'click on an item pastes it' ($box.Text -eq 'second banana') $box.Text

    # Restart: pinned items and the history survive
    Copy-Text 'kept over a restart'
    Stop-VitrailAll
    Start-AndWait
    Check 'history survives a restart' ((Get-LogSince $HostLog $t0) -match 'started with 2 items')
    Check 'pinned item still works' ((Use-First 'banana') -eq 'second banana') $box.Text

    # Copy only
    (Get-Content $ini) -replace '^PasteOnClick=1', 'PasteOnClick=0' | Set-Content $ini -Encoding Unicode
    Wait-Ms 1200
    [void](Use-First 'kept')
    Check 'PasteOnClick=0 only copies' ($box.Text -eq '' -and [System.Windows.Forms.Clipboard]::GetText() -eq 'kept over a restart')

    # Off: nothing is recorded, and the pill and hotkey are gone
    (Get-Content $ini) -replace '^\[Clipboard\]', "[Clipboard]`r`nEnabled=0" | Set-Content $ini -Encoding Unicode
    Wait-Ms 1200
    Check 'Enabled=0 turns it off' ((Pill) -eq [IntPtr]::Zero)

    # Unreadable history: set aside, not deleted
    Stop-VitrailAll
    [IO.File]::WriteAllBytes($ini, $iniBytes)
    [IO.File]::WriteAllBytes((Join-Path $clipDir 'index.dat'), [byte[]](1..200))
    Start-AndWait
    $kept = @(Get-ChildItem $Data -Directory -Filter 'clipboard-unreadable-*' | Where-Object CreationTime -ge (Get-Date).AddMinutes(-30))
    Check 'a damaged history is set aside' ($kept.Count -eq 1 -and (Get-LogSince $HostLog $t0) -match 'started with 0 items')
    $kept | Remove-Item -Recurse -Force
}
catch { Check 'ran to the end' $false "$_ (line $($_.InvocationInfo.ScriptLineNumber))" }
finally {
    Stop-VitrailAll
    [IO.File]::WriteAllBytes($ini, $iniBytes)
    if (Test-Path $clipDir) { Remove-Item $clipDir -Recurse -Force }
    if (Test-Path $aside) { Rename-Item $aside $clipDir }
    if ($savedText) { Retry { [System.Windows.Forms.Clipboard]::SetText($savedText) } }
    elseif ($savedImage) { [System.Windows.Forms.Clipboard]::SetImage($savedImage) }
    else { [System.Windows.Forms.Clipboard]::Clear() }
    $form.Close()
    [System.Windows.Forms.Cursor]::Position = $pointer
    if ($wasRunning) { Start-Vitrail }
}
$failed = @($results | Where-Object Result -eq 'FAIL').Count
"`n$($results.Count - $failed) of $($results.Count) passed"
exit $failed
