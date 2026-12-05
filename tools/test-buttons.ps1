# Test of the taskbar button effects: Dock magnify on hover, round highlights, no hover highlight.
# Moves the real mouse over the taskbar (don't touch it while this runs) and toggles settings.
#
#   powershell -ExecutionPolicy Bypass -File tools\test-buttons.ps1
#
# Needs an Explorer where Vitrail can attach (a fresh one, or one it already styles). Leaves Vitrail
# stopped and settings.ini as it was.

. (Join-Path $PSScriptRoot 'lib.ps1')
$ErrorActionPreference = 'Stop'
$results = [System.Collections.Generic.List[object]]::new()
function Check([string]$Name, [bool]$Ok, [string]$Detail = '') {
    $results.Add([pscustomobject]@{ Test = $Name; Result = $(if ($Ok) { 'PASS' } else { 'FAIL' }); Detail = $Detail })
    Write-Host ("{0}  {1}  {2}" -f $(if ($Ok) { 'PASS' } else { 'FAIL' }), $Name, $Detail)
}
function Tap-Since($t) { Get-LogSince $TapLog $t }
function Wait-Tap($t, $pattern, $ms = 15000) { Wait-Until { (Tap-Since $t) -match $pattern } $ms }

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -Namespace TB -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
'@
$screenH = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds.Height

# Real relative mouse moves (SetCursorPos alone does not produce pointer input in the taskbar's XAML).
function Move-Rel([int]$dx, [int]$dy) { [TB.U]::mouse_event(0x0001, $dx, $dy, 0, [IntPtr]::Zero); [Threading.Thread]::Sleep(6) }
function Enter-Taskbar([int]$x) {
    [System.Windows.Forms.Cursor]::Position = New-Object System.Drawing.Point($x, ($screenH - 1))
    [Threading.Thread]::Sleep(600)
    for ($i = 0; $i -lt 23; $i++) { Move-Rel 0 -1 }
}
# Glide sideways until the cursor reaches $x (pointer acceleration makes relative steps uneven).
function Glide-To([int]$x) {
    for ($n = 0; $n -lt 800; $n++) {
        $cx = [System.Windows.Forms.Cursor]::Position.X
        if ([math]::Abs($cx - $x) -le 1) { break }
        Move-Rel ([math]::Sign($x - $cx)) 0
    }
    [Threading.Thread]::Sleep(400)
}
# The icon around screen x: its height in pixels and its top edge relative to the top of the taskbar
# (negative = it pops out above the bar). Looks at a narrow column (so neighbouring icons stay out) that
# starts 16 px above the taskbar (below where tooltips sit), for saturated or bright pixels.
function Measure-Icon([int]$x) {
    $above = 16
    $bmp = New-Object System.Drawing.Bitmap 20, (48 + $above - 4)
    [System.Drawing.Graphics]::FromImage($bmp).CopyFromScreen($x - 10, $screenH - 48 - $above, 0, 0, $bmp.Size)
    $y0 = 999; $y1 = -1
    for ($i = 0; $i -lt $bmp.Width; $i++) { for ($j = 0; $j -lt $bmp.Height; $j++) {
        $p = $bmp.GetPixel($i, $j)
        $sat = [math]::Max([math]::Max($p.R, $p.G), $p.B) - [math]::Min([math]::Min($p.R, $p.G), $p.B)
        if ($sat -gt 50 -or ($p.R + $p.G + $p.B) -gt 600) { $y0 = [math]::Min($y0, $j); $y1 = [math]::Max($y1, $j) } } }
    $bmp.Dispose()
    [pscustomobject]@{ Size = [math]::Max(0, $y1 - $y0 + 1); Top = $y0 - $above }
}
function Get-Dump {
    $t = Get-Date
    Send-Vitrail '--dump-tree'
    [void](Wait-Tap $t 'Dumped' 5000)
    Get-Content (Join-Path $Data 'tap-tree.txt')
}
# Corner radii of the app buttons' highlights (TaskListButton only).
function Get-AppCorners($dump) {
    $inApp = $false
    foreach ($line in $dump) {
        # Closed apps' buttons that Explorer parked off-screen for reuse (negative position) don't count.
        if ($line -match 'Taskbar\.(TaskListButton|ExperienceToggleButton|AugmentedEntryPointButton) ') { $inApp = $line -match 'TaskListButton  \[\d' }
        if ($inApp -and $line -match '#BackgroundElement .*\[[\d.,-]+ (\d+)x(\d+)\](.*)') {
            if ($line -match 'CornerRadius=([\d.]+)') { [double]$Matches[1] } else { 0 }
        }
    }
}

if (-not (Test-Path $Exe)) { throw "Build first: $Exe not found." }
Stop-VitrailAll
$settingsPath = Join-Path $Data 'settings.ini'
$settingsBackup = [IO.File]::ReadAllText($settingsPath)
function Set-Glass([string]$Key, [string]$Value) {
    $text = [IO.File]::ReadAllText($settingsPath)
    $text = $text -replace "(?m)^$Key=.*$", "$Key=$Value"
    [IO.File]::WriteAllText($settingsPath, $text)
}
$mouseBefore = [System.Windows.Forms.Cursor]::Position
$testStart = Get-Date
try {
    $t = Get-Date
    Start-Vitrail
    Check 'Button effects start' (Wait-Tap $t 'Button effects on' 40000)
    [Threading.Thread]::Sleep(1000)

    # Round highlights: every app button's highlight is a circle (radius = half its 40 px height).
    $corners = @(Get-AppCorners (Get-Dump))
    Check 'App highlights are round' ($corners.Count -gt 0 -and -not ($corners | Where-Object { $_ -lt 19 })) "radii: $($corners -join ',')"

    # Dock magnify: the icon under the pointer about doubles (Magnify=100) and pops out above the bar.
    # Pick the second app button that is not the active window (its highlight would stay, by design).
    $candidates = @()
    $pending = $null
    foreach ($line in (Get-Dump)) {
        if ($line -match 'Taskbar\.TaskListButton #TaskListButton  \[(\d+),\d+ (\d+)x') {
            $pending = [int]$Matches[1] + [int]$Matches[2] / 2
        } elseif ($pending -and $line -match 'states CommonStates:') {
            if ($line -match ' InactiveNormal\*') { $candidates += $pending }
            $pending = $null
        }
    }
    $bx = [int]$candidates[[math]::Min(1, $candidates.Count - 1)]
    Enter-Taskbar ($bx - 120)
    Glide-To $bx
    $hovered = Measure-Icon $bx
    # While hovered, the highlight of that (inactive) button is hidden.
    $hiddenNow = @((Get-Dump) | Select-String '#BackgroundElement .*opacity=0%').Count
    Glide-To 1290   # free taskbar space right of the apps: nothing magnified
    $normal = Measure-Icon $bx
    Check 'Hovered icon is magnified' ($hovered.Size -ge $normal.Size * 1.6) "hovered $($hovered.Size) px, normal $($normal.Size) px"
    Check 'It pops out above the bar' ($hovered.Top -lt 0 -and $normal.Top -ge 0) "top edge $($hovered.Top) px (normal $($normal.Top) px) from the bar's top"
    Check 'Hover highlight is hidden' ($hiddenNow -ge 1) "$hiddenNow highlight(s) hidden while hovering"

    # Leaving the taskbar without an exit event (the cursor jumps away) still collapses the icons.
    Glide-To $bx
    [System.Windows.Forms.Cursor]::Position = New-Object System.Drawing.Point($bx, ($screenH - 300))
    [Threading.Thread]::Sleep(1500)
    $hiddenIcons = @((Get-Dump) | Select-String '#Icon .*opacity=0%').Count
    Check 'Icons collapse when the pointer jumps away' ($hiddenIcons -eq 0) "$hiddenIcons real icon(s) still hidden"

    # Live settings: all of them off removes the effects and puts Windows' corners back.
    $t = Get-Date
    Set-Glass 'Magnify' '0'; Set-Glass 'RoundHighlights' '0'; Set-Glass 'HoverHighlight' '1'; Set-Glass 'ActiveHighlight' '1'
    Check 'Turning the effects off in settings.ini' (Wait-Tap $t 'Button effects removed' 8000)
    $corners = @(Get-AppCorners (Get-Dump))
    Check "Windows' corners are back" ($corners.Count -gt 0 -and -not ($corners | Where-Object { $_ -gt 8 })) "radii: $($corners -join ',')"
    $t = Get-Date
    [IO.File]::WriteAllText($settingsPath, $settingsBackup)
    Check 'Turning them on again' (Wait-Tap $t 'Button effects on' 8000)

    # Safe mode restores the buttons too.
    $t = Get-Date
    Send-Vitrail '--shell-off'
    [void](Wait-Tap $t 'Taskbar restored' 8000)
    $corners = @(Get-AppCorners (Get-Dump))
    Check 'Safe mode restores the corners' ($corners.Count -gt 0 -and -not ($corners | Where-Object { $_ -gt 8 })) "radii: $($corners -join ',')"
    $t = Get-Date
    Send-Vitrail '--shell-on'
    Check 'Leaving safe mode brings them back' (Wait-Tap $t 'Button effects on' 15000)

    $errors = @(Tap-Since $testStart) -match 'error|failed|could not'
    Check 'No errors in tap.log' ($errors.Count -eq 0) ($errors -join ' | ')
} finally {
    [IO.File]::WriteAllText($settingsPath, $settingsBackup)
    [System.Windows.Forms.Cursor]::Position = $mouseBefore
    Stop-VitrailAll
}

$failed = @($results | Where-Object Result -eq 'FAIL').Count
Write-Host ''
Write-Host ("{0} passed, {1} failed" -f @($results | Where-Object Result -eq 'PASS').Count, $failed)
exit $failed
