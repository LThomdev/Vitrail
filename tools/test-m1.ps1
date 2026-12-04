# Milestone 1 test: taskbar glass pills. Exercises the real Explorer and restarts it 3 times.
#
#   powershell -ExecutionPolicy Bypass -File tools\test-m1.ps1
#
# Leaves Vitrail stopped and settings.ini as it was. Run it on a fresh Explorer, or one where Vitrail
# has only been used through this build (see kTapUsedEventFormat in src/shared/protocol.h).

. (Join-Path $PSScriptRoot 'lib.ps1')
$ErrorActionPreference = 'Stop'
$results = [System.Collections.Generic.List[object]]::new()
function Check([string]$Name, [bool]$Ok, [string]$Detail = '') {
    $results.Add([pscustomobject]@{ Test = $Name; Result = $(if ($Ok) { 'PASS' } else { 'FAIL' }); Detail = $Detail })
    Write-Host ("{0}  {1}  {2}" -f $(if ($Ok) { 'PASS' } else { 'FAIL' }), $Name, $Detail)
}
function Tap-Since($t) { Get-LogSince $TapLog $t }
function Host-Since($t) { Get-LogSince $HostLog $t }
function Wait-Tap($t, $pattern, $ms = 15000) { Wait-Until { (Tap-Since $t) -match $pattern } $ms }
function Wait-Host($t, $pattern, $ms = 15000) { Wait-Until { (Host-Since $t) -match $pattern } $ms }
function Wait-NewShell($oldId) {
    $ok = Wait-Until { $n = Get-ShellExplorer; $n -and $n.Id -ne $oldId } 30000
    [Threading.Thread]::Sleep(3000)  # let the taskbar finish starting
    return $ok
}

if (-not (Test-Path $Exe)) { throw "Build first: $Exe not found." }
Stop-VitrailAll
$settingsPath = Join-Path $Data 'settings.ini'
$settingsBackup = if (Test-Path $settingsPath) { Get-Content $settingsPath -Raw } else { $null }
$testStart = Get-Date
$shell = Get-ShellExplorer
# If the kill switch already unloaded the DLL from this Explorer (test-m0 does that), Vitrail will not
# inject into it again, by design. Start from a fresh Explorer.
$marker = $null
if ([Threading.EventWaitHandle]::TryOpenExisting("Local\Vitrail.TapUsed.$($shell.Id)", [ref]$marker) -and
    -not (Test-TapLoaded)) {
    $marker.Dispose()
    Write-Host 'This Explorer was used by an earlier Vitrail and the DLL is gone. Restarting Explorer first.'
    Stop-Process -Id $shell.Id -Force
    [void](Wait-Until { $n = Get-ShellExplorer; $n -and $n.Id -ne $shell.Id } 30000)
    [Threading.Thread]::Sleep(5000)
    $shell = Get-ShellExplorer
}
$shellPid = $shell.Id

try {
    # 1. Start and style.
    $t = Get-Date
    Start-Vitrail
    Check 'Start styles the taskbar' (Wait-Tap $t 'Taskbar styled' 40000)
    Check 'DLL loaded in Explorer' (Test-TapLoaded)
    $errors = @(Tap-Since $t) -match 'error|failed|Gave up'
    Check 'No errors in tap.log' (-not $errors) ($errors -join ' | ')

    # 2. Live settings reload, every blur mode.
    foreach ($mode in 'gaussian', 'none', 'acrylic') {
        $t = Get-Date
        $ini = if ($settingsBackup) { $settingsBackup } else { "[Glass]`r`n" }
        if ($ini -match '(?m)^\s*Blur\s*=') { $ini = $ini -replace '(?m)^\s*Blur\s*=.*$', "Blur=$mode" }
        else { $ini = $ini -replace '(?m)^\[Glass\]\s*$', "[Glass]`r`nBlur=$mode" }
        [IO.File]::WriteAllText($settingsPath, $ini)
        $ok = Wait-Tap $t 'Reloading settings' 5000
        [Threading.Thread]::Sleep(500)
        $errors = @(Tap-Since $t) -match 'error|failed'
        Check "Live reload, Blur=$mode" ($ok -and -not $errors) ($errors -join ' | ')
    }

    # 3. Quit restores; the DLL goes dormant. 4. Start again reattaches (no second injection).
    for ($i = 1; $i -le 3; $i++) {
        $t = Get-Date
        Send-Vitrail '--quit'
        $gone = Wait-Until { -not (Get-Process Vitrail -ErrorAction SilentlyContinue) } 10000
        $restored = Wait-Tap $t 'dormant'
        Check "Quit $i restores the taskbar" ($gone -and $restored)
        $t = Get-Date
        Start-Vitrail
        $re = Wait-Host $t 'Reattach to the styling DLL already in Explorer confirmed' 20000
        $styled = Wait-Tap $t 'Taskbar styled' 10000
        $injected = (Host-Since $t) -match 'Inject helper started'
        Check "Start $i reattaches without injecting" ($re -and $styled -and -not $injected)
    }
    Check 'Explorer did not restart during quit/start' ((Get-ShellExplorer).Id -eq $shellPid)

    # 5. Safe mode off/on from the command line.
    $t = Get-Date
    Send-Vitrail '--shell-off'
    Check 'Safe mode restores the taskbar' (Wait-Tap $t 'dormant')
    $t = Get-Date
    Send-Vitrail '--shell-on'
    Check 'Leaving safe mode restyles' (Wait-Tap $t 'Taskbar styled')

    # 6. Host killed: the DLL restores by itself; a new Vitrail reattaches.
    $t = Get-Date
    Get-Process Vitrail | Stop-Process -Force
    Check 'Host death restores the taskbar' (Wait-Tap $t 'dormant' 5000)
    $t = Get-Date
    Start-Vitrail
    Check 'Restart after host death reattaches' (Wait-Tap $t 'Taskbar styled' 20000)

    # 7. Kill switch: restores and unloads the DLL completely.
    $t = Get-Date
    Send-Vitrail '--kill'
    $gone = Wait-Until { -not (Get-Process Vitrail -ErrorAction SilentlyContinue) } 10000
    $unloaded = Wait-Until { -not (Test-TapLoaded) } 5000
    Check 'Kill switch restores, unloads and exits' ($gone -and $unloaded -and ((Tap-Since $t) -match 'Taskbar restored'))
    Check 'Kill switch did not need an Explorer restart' ((Get-ShellExplorer).Id -eq $shellPid)

    # 8. Start after the kill switch: no second injection into this Explorer.
    $t = Get-Date
    Start-Vitrail
    $refused = Wait-Host $t 'Not injecting again' 20000
    Check 'Start after kill switch does not re-inject' ($refused -and -not ((Host-Since $t) -match 'Inject helper started'))

    # 9. Restart Explorer on request: styled again on the new Explorer.
    $t = Get-Date
    Send-Vitrail '--restart-explorer'
    $newShell = Wait-NewShell $shellPid
    $shellPid = (Get-ShellExplorer).Id
    Check 'Restart Explorer restyles the new Explorer' ($newShell -and (Wait-Tap $t 'Taskbar styled' 40000))
    $crashGuardCount = (Host-Since $t) -match 'switched to safe mode'
    Check 'Requested restart is not counted by the crash guard' (-not $crashGuardCount)

    # 10. Explorer crash (simulated) while styled: reapplied.
    $t = Get-Date
    Stop-Process -Id $shellPid -Force
    $newShell = Wait-NewShell $shellPid
    $shellPid = (Get-ShellExplorer).Id
    Check 'Explorer crash: styling reapplied' ($newShell -and (Wait-Tap $t 'Taskbar styled' 40000))

    # 11. Second crash within 5 minutes: crash guard switches to safe mode.
    $t = Get-Date
    Stop-Process -Id $shellPid -Force
    $newShell = Wait-NewShell $shellPid
    $shellPid = (Get-ShellExplorer).Id
    $guard = Wait-Host $t 'switched to safe mode' 10000
    [Threading.Thread]::Sleep(3000)
    Check 'Second crash: crash guard turns on safe mode' ($newShell -and $guard -and -not (Test-TapLoaded))

    # 12. --shell-on clears the crash guard and styles again.
    $t = Get-Date
    Send-Vitrail '--shell-on'
    Check 'Shell-on after crash guard restyles' (Wait-Tap $t 'Taskbar styled' 40000)
    $ini = Get-Content $settingsPath -Raw
    Check 'Shell-on clears the saved safe mode' (-not ($ini -match '(?m)^\s*SafeMode\s*=\s*1'))

    # 13. Final quit.
    $t = Get-Date
    Send-Vitrail '--quit'
    Check 'Final quit restores' ((Wait-Tap $t 'dormant') -and (Wait-Until { -not (Get-Process Vitrail -ErrorAction SilentlyContinue) } 10000))
}
finally {
    Stop-VitrailAll
    if ($null -ne $settingsBackup) { [IO.File]::WriteAllText($settingsPath, $settingsBackup) }
}

# Real Explorer crashes during the run (the restarts above are Stop-Process, which logs no crash).
$crashes = Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000; StartTime = $testStart } -ErrorAction SilentlyContinue |
    Where-Object { $_.Message -match 'explorer\.exe' }
Check 'No Explorer crash reported by Windows' (-not $crashes) ("$(@($crashes).Count) crash event(s)")

$failed = @($results | Where-Object Result -eq 'FAIL').Count
Write-Host ''
Write-Host ("{0} of {1} checks passed." -f ($results.Count - $failed), $results.Count)
exit $failed
