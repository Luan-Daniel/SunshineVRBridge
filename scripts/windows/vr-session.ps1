<#
.SYNOPSIS
    Starts or stops a VR session: sunshineVRbridge first, then SteamVR.

.DESCRIPTION
    Meant to be called by the "VR (SteamVR)" app that setup.ps1 adds to Sunshine, Apollo,
    Vibeshine or Vibepollo:

      prepare (app "prep-cmd do", which the host waits for before it starts capturing) if
             Windows mirrors the screens, switches to Extend now, so the host captures the
             VR monitor from the first frame instead of whichever screen it saw first.

      start  (app "detached" command) starts the bridge if it is not running, waits until the
             phone sends poses (so SteamVR sees the phone's display size), then starts SteamVR.
      stop   (app "undo" command) stops the bridge and, unless -KeepSteamVR, closes SteamVR.

    Everything is logged to %ProgramData%\sunshineVRbridge\session.log.
    Works with Windows PowerShell 5.1 and PowerShell 7.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File vr-session.ps1 start
#>
[CmdletBinding()]
param(
    [Parameter(Position = 0, Mandatory = $true)]
    [ValidateSet('prepare', 'start', 'stop', 'status')]
    [string]$Action,

    # Seconds to wait for the phone before starting SteamVR anyway.
    [int]$WaitClientSeconds = 20,

    # Do not start SteamVR (for example when another tool starts it).
    [switch]$NoSteamVR,

    # Leave SteamVR running when the stream ends.
    [switch]$KeepSteamVR
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot
$Bridge = Join-Path $Root 'bin\sunshinevrbridge.exe'
$DataDir = Join-Path $env:ProgramData 'sunshineVRbridge'
$Config = Join-Path $DataDir 'sunshinevrbridge.ini'
if (-not (Test-Path $Config)) { $Config = Join-Path $Root 'etc\sunshinevrbridge.ini' }
$LogFile = Join-Path $DataDir 'session.log'

function Write-Log([string]$Message) {
    $line = '{0:yyyy-MM-dd HH:mm:ss} {1}' -f (Get-Date), $Message
    Write-Host $line
    try {
        if (-not (Test-Path $DataDir)) { New-Item -ItemType Directory -Path $DataDir -Force | Out-Null }
        Add-Content -Path $LogFile -Value $line -Encoding UTF8
    } catch { }
}

# Runs "sunshinevrbridge --status" and returns its one-line answer, or $null if no bridge answers.
function Get-BridgeStatus {
    # Windows PowerShell 5.1 turns native stderr into an error record: never let it stop us here.
    $ErrorActionPreference = 'Continue'
    $out = & $Bridge --status --config $Config 2>$null
    if ($LASTEXITCODE -ne 0) { return $null }
    return ($out | Select-Object -First 1)
}

function Test-SteamVRRunning {
    return [bool](Get-Process -Name 'vrserver', 'vrmonitor' -ErrorAction SilentlyContinue)
}

function Start-Session {
    Write-Log ("start: client {0}x{1} @ {2} fps, HDR {3}, app '{4}'" -f `
            $env:SUNSHINE_CLIENT_WIDTH, $env:SUNSHINE_CLIENT_HEIGHT, $env:SUNSHINE_CLIENT_FPS, `
            $env:SUNSHINE_CLIENT_HDR, $env:SUNSHINE_APP_NAME)
    if (-not (Test-Path $Bridge)) {
        Write-Log "error: $Bridge not found. Run setup.ps1 again."
        exit 1
    }

    if (Get-BridgeStatus) {
        Write-Log 'bridge already running'
    } else {
        Write-Log "starting bridge with $Config"
        Start-Process -FilePath $Bridge -ArgumentList @('--config', "`"$Config`"") `
            -WindowStyle Hidden -WorkingDirectory (Split-Path $Bridge)
        $deadline = (Get-Date).AddSeconds(5)
        while (-not (Get-BridgeStatus)) {
            if ((Get-Date) -gt $deadline) {
                Write-Log 'error: the bridge did not start; see the bridge log (path in [log] file of the config)'
                exit 1
            }
            Start-Sleep -Milliseconds 250
        }
    }

    if ($NoSteamVR) { return }

    # SteamVR reads the display size once, when the headset starts, so let the phone connect first.
    $deadline = (Get-Date).AddSeconds($WaitClientSeconds)
    $status = Get-BridgeStatus
    while ($status -and $status -match 'source=none' -and (Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 250
        $status = Get-BridgeStatus
    }
    if ($status -match 'source=none') {
        Write-Log "warning: no pose from the phone after $WaitClientSeconds s (VR mode on in moonlightVRmod? firewall?); starting SteamVR anyway"
    } else {
        Write-Log "phone connected: $status"
    }

    if (Test-SteamVRRunning) {
        Write-Log 'SteamVR already running'
    } else {
        Write-Log 'starting SteamVR'
        Start-Process 'steam://rungameid/250820'
    }
}

function Invoke-Prepare {
    if (-not (Test-Path $Bridge)) {
        Write-Log "prepare: $Bridge not found. Run setup.ps1 again."
        return
    }
    # Never fail here: a failed prep command would stop the stream from starting.
    $ErrorActionPreference = 'Continue'
    $out = & $Bridge --prepare-display --config $Config 2>&1
    foreach ($line in @($out)) { Write-Log "prepare: $line" }
}

function Stop-Session {
    Write-Log 'stop'
    if (Test-Path $Bridge) {
        $ErrorActionPreference = 'Continue'
        & $Bridge --stop --config $Config 2>$null | Out-Null
        $ErrorActionPreference = 'Stop'
    }
    if ($KeepSteamVR -or -not (Test-SteamVRRunning)) { return }

    # Ask SteamVR to quit like its own window's close button would, then force what is left.
    Get-Process -Name 'vrmonitor' -ErrorAction SilentlyContinue | ForEach-Object { [void]$_.CloseMainWindow() }
    $deadline = (Get-Date).AddSeconds(8)
    while ((Test-SteamVRRunning) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 250 }
    $left = Get-Process -Name 'vrmonitor', 'vrserver', 'vrcompositor', 'vrdashboard', 'vrwebhelper', 'vrstartup' `
        -ErrorAction SilentlyContinue
    if ($left) {
        Write-Log 'SteamVR did not close in time; ending its processes'
        $left | Stop-Process -Force -ErrorAction SilentlyContinue
    } else {
        Write-Log 'SteamVR closed'
    }
}

switch ($Action) {
    'prepare' { Invoke-Prepare; exit 0 }
    'start' { Start-Session }
    'stop' { Stop-Session }
    'status' {
        $s = Get-BridgeStatus
        if ($s) { Write-Host "bridge: $s" } else { Write-Host 'bridge: not running' }
        Write-Host ('SteamVR: ' + $(if (Test-SteamVRRunning) { 'running' } else { 'not running' }))
    }
}
