# Shared helpers for Vitrail's test scripts.

$script:Root = Split-Path -Parent $PSScriptRoot
$script:Exe = Join-Path $Root 'build\Release\Vitrail.exe'
$script:Data = Join-Path $env:LOCALAPPDATA 'Vitrail'
$script:HostLog = Join-Path $Data 'vitrail.log'
$script:TapLog = Join-Path $Data 'tap.log'
$script:ShellLog = Join-Path $Data 'shell.log'
$script:ShellHosts = @('StartMenuExperienceHost', 'ShellHost')

function Wait-Until([scriptblock]$Condition, [int]$TimeoutMs = 15000) {
    $deadline = [DateTime]::Now.AddMilliseconds($TimeoutMs)
    while ([DateTime]::Now -lt $deadline) {
        if (& $Condition) { return $true }
        [Threading.Thread]::Sleep(250)
    }
    return [bool](& $Condition)
}

function Get-ShellExplorer {
    Add-Type -Namespace Vitrail -Name Win -MemberDefinition @'
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string n);
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
'@ -ErrorAction SilentlyContinue
    $tray = [Vitrail.Win]::FindWindow('Shell_TrayWnd', $null)
    if ($tray -eq [IntPtr]::Zero) { return $null }
    $shellPid = 0
    [void][Vitrail.Win]::GetWindowThreadProcessId($tray, [ref]$shellPid)
    return Get-Process -Id $shellPid -ErrorAction SilentlyContinue
}

function Test-TapLoaded {
    $ex = Get-ShellExplorer
    if (-not $ex) { return $false }
    return [bool]($ex.Modules | Where-Object ModuleName -like 'VitrailTap*')
}

# Log lines written after $Since (a [DateTime]).
function Get-LogSince([string]$Path, [DateTime]$Since) {
    if (-not (Test-Path $Path)) { return @() }
    # Lines start with "yyyy-MM-dd HH:mm:ss.fff", which sorts as text.
    $from = $Since.ToString('yyyy-MM-dd HH:mm:ss.fff')
    Get-Content $Path | Where-Object { $_.Length -ge 23 -and $_.Substring(0, 23) -ge $from }
}

# Starts Vitrail outside any app package context (through explorer.exe), so it sees the real
# %LOCALAPPDATA%. Extra arguments are not passed by explorer; use Send-Vitrail for commands.
function Start-Vitrail {
    Start-Process explorer.exe -ArgumentList "`"$Exe`""
}

function Send-Vitrail([string]$Command) {
    Start-Process $Exe -ArgumentList $Command -Wait
}

function Test-Styled([DateTime]$Since, [int]$TimeoutMs = 40000) {
    Wait-Until { (Get-LogSince $TapLog $Since) -match 'Taskbar styled' } $TimeoutMs
}

function Stop-VitrailAll {
    if (Get-Process Vitrail -ErrorAction SilentlyContinue) {
        Send-Vitrail '--quit'
        [void](Wait-Until { -not (Get-Process Vitrail -ErrorAction SilentlyContinue) } 10000)
    }
}

# The shell processes that have VitrailShell.dll loaded (Start, Quick Settings).
function Get-ShellDllHosts {
    Get-Process $ShellHosts -ErrorAction SilentlyContinue |
        Where-Object { $_.Modules | Where-Object { $_.ModuleName -eq 'VitrailShell.dll' } }
}

# Ends the shell processes holding VitrailShell.dll (Windows starts them again within seconds, as
# they were), so the DLL file can be rebuilt.
function Stop-ShellDllHosts {
    $held = @(Get-ShellDllHosts)
    foreach ($p in $held) { Stop-Process -Id $p.Id -Force }
    if ($held.Count) {
        [void](Wait-Until { @(Get-Process $ShellHosts -ErrorAction SilentlyContinue).Count -eq $ShellHosts.Count } 15000)
    }
    $held.Count
}
