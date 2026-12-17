<#
.SYNOPSIS
    Installs and configures sunshineVRbridge on Windows: files, SteamVR driver, firewall and a
    "VR (SteamVR)" app in Sunshine, Apollo, Vibeshine or Vibepollo.

.DESCRIPTION
    Run it from the extracted release package (the folder that has bin\, sunshinevr\ and
    scripts\). It asks for administrator rights by itself. Every step can be run again safely:
    it replaces what an earlier run did and keeps your edited configuration.

      (no switch)     install or update
      -Check          only report what is installed and what is missing
      -Uninstall      undo everything (keeps %ProgramData%\sunshineVRbridge unless -Purge)
      -PrintAppJson   print the app entry, to add it by hand in another Sunshine fork's web UI

    What install does:
      1. copies the package to -InstallDir (default %ProgramFiles%\sunshineVRbridge)
      2. creates %ProgramData%\sunshineVRbridge\sunshinevrbridge.ini (kept if it exists)
      3. registers the SteamVR driver with vrpathreg (-SkipDriver to leave it out)
      4. adds a firewall rule for UDP 6970 from the local network (-SkipFirewall)
      5. adds the "VR (SteamVR)" app to every Sunshine-family host it finds and restarts its
         service (-SkipHostApp; -HostConfigDir for a host installed elsewhere)
      6. -Display picks the monitor SteamVR is shown on and streamed from ([display] target
         in the ini; default auto = the host's virtual display). For auto/virtual the app asks
         Apollo, Vibepollo and Vibeshine for their virtual display ("Always use Virtual
         Display"), so nothing has to be turned on by hand.
      7. optionally: -ForceDriver makes SteamVR use our driver even when another headset
         driver is installed; -ConfigureVRto3D turns on VRto3D's OpenTrack input (M1 path)

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\setup.ps1 -Check
#>
[CmdletBinding()]
param(
    [switch]$Check,
    [switch]$Uninstall,
    [switch]$Purge,
    [switch]$PrintAppJson,
    [string]$InstallDir = (Join-Path $env:ProgramFiles 'sunshineVRbridge'),
    [string[]]$HostConfigDir = @(),
    [string]$AppName = 'VR (SteamVR)',
    [switch]$SkipDriver,
    [switch]$SkipFirewall,
    [switch]$SkipHostApp,
    [switch]$NoServiceRestart,
    [switch]$ForceDriver,
    [switch]$ConfigureVRto3D,
    # auto, virtual, primary, secondary, a monitor number or name. Empty: keep the ini's.
    [string]$Display = '',
    [int]$Port = 6970
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'
# Windows PowerShell 5.1 serialises some arrays as {"value": [...], "Count": n} because of an
# extra type definition on System.Array; dropping it for this session gives plain JSON arrays.
if ($PSVersionTable.PSVersion.Major -lt 6) {
    Remove-TypeData -TypeName System.Array -ErrorAction SilentlyContinue
}

$DriverName = 'sunshinevr'
$FirewallGroup = 'sunshineVRbridge'
$DataDir = Join-Path $env:ProgramData 'sunshineVRbridge'
$KnownHosts = @('Sunshine', 'Apollo', 'Vibeshine', 'Vibepollo')
$PackageRoot = Split-Path -Parent $PSScriptRoot
$script:Problems = 0

# ---- Output helpers -----------------------------------------------------------------------

function Write-Step([string]$Text) { Write-Host ''; Write-Host "== $Text" -ForegroundColor Cyan }
function Write-Ok([string]$Text) { Write-Host "  [ok]   $Text" -ForegroundColor Green }
function Write-Info([string]$Text) { Write-Host "         $Text" }
function Write-Warn([string]$Text) {
    $script:Problems++
    Write-Host "  [!!]   $Text" -ForegroundColor Yellow
}

# ---- Small utilities ----------------------------------------------------------------------

function Test-Admin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    return (New-Object Security.Principal.WindowsPrincipal $id).IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)
}

# Writes UTF-8 without BOM: Sunshine's JSON reader does not accept a BOM.
function Write-Utf8File([string]$Path, [string]$Text) {
    [IO.File]::WriteAllText($Path, $Text, (New-Object Text.UTF8Encoding $false))
}

function Read-Json([string]$Path) {
    $text = [IO.File]::ReadAllText($Path)
    if ($text.Trim().Length -eq 0) { return New-Object PSObject }
    return $text | ConvertFrom-Json
}

function Write-Json([string]$Path, $Object) {
    Write-Utf8File $Path (($Object | ConvertTo-Json -Depth 32) + "`n")
}

function Backup-File([string]$Path) {
    $bak = '{0}.bak-{1:yyyyMMdd-HHmmss}' -f $Path, (Get-Date)
    Copy-Item -LiteralPath $Path -Destination $bak
    return $bak
}

function Set-JsonProperty($Object, [string]$Name, $Value) {
    if ($Object.PSObject.Properties[$Name]) { $Object.$Name = $Value }
    else { $Object | Add-Member -NotePropertyName $Name -NotePropertyValue $Value }
}

# ---- Steam / SteamVR discovery ------------------------------------------------------------

function Get-SteamRoots {
    $roots = New-Object System.Collections.Generic.List[string]
    foreach ($key in @('HKCU:\Software\Valve\Steam', 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam',
            'HKLM:\SOFTWARE\Valve\Steam')) {
        $p = Get-ItemProperty -Path $key -ErrorAction SilentlyContinue
        if (-not $p) { continue }
        foreach ($name in @('SteamPath', 'InstallPath')) {
            if ($p.PSObject.Properties[$name] -and $p.$name) {
                $dir = $p.$name -replace '/', '\'
                if ((Test-Path $dir) -and -not $roots.Contains($dir)) { $roots.Add($dir) }
            }
        }
    }
    $default = Join-Path ${env:ProgramFiles(x86)} 'Steam'
    if ((Test-Path $default) -and -not $roots.Contains($default)) { $roots.Add($default) }
    return $roots
}

function Get-SteamVRDir {
    # 1. Where SteamVR says it is (written the first time SteamVR runs, per user).
    $vrpath = Join-Path $env:LOCALAPPDATA 'openvr\openvrpaths.vrpath'
    if (Test-Path $vrpath) {
        try {
            foreach ($r in @((Read-Json $vrpath).runtime)) {
                if ($r -and (Test-Path (Join-Path $r 'bin\win64\vrpathreg.exe'))) { return $r }
            }
        } catch { }
    }
    # 2. Every Steam library.
    foreach ($steam in Get-SteamRoots) {
        $libs = @($steam)
        $vdf = Join-Path $steam 'steamapps\libraryfolders.vdf'
        if (Test-Path $vdf) {
            foreach ($m in [regex]::Matches([IO.File]::ReadAllText($vdf), '"path"\s+"([^"]+)"')) {
                $libs += ($m.Groups[1].Value -replace '\\\\', '\')
            }
        }
        foreach ($lib in $libs) {
            $dir = Join-Path $lib 'steamapps\common\SteamVR'
            if (Test-Path (Join-Path $dir 'bin\win64\vrpathreg.exe')) { return $dir }
        }
    }
    return $null
}

function Get-RegisteredDrivers {
    $vrpath = Join-Path $env:LOCALAPPDATA 'openvr\openvrpaths.vrpath'
    if (-not (Test-Path $vrpath)) { return @() }
    try {
        $j = Read-Json $vrpath
        if ($j.PSObject.Properties['external_drivers'] -and $j.external_drivers) { return @($j.external_drivers) }
    } catch { }
    return @()
}

function Get-SteamConfigFile([string]$Relative) {
    foreach ($steam in Get-SteamRoots) {
        $f = Join-Path $steam (Join-Path 'config' $Relative)
        if (Test-Path $f) { return $f }
    }
    return $null
}

# ---- Sunshine-family hosts ----------------------------------------------------------------

function Find-HostConfigs {
    $found = New-Object System.Collections.Generic.List[string]
    $dirs = @()
    foreach ($h in $KnownHosts) { $dirs += (Join-Path $env:ProgramFiles "$h\config") }
    # Other forks keep the same layout: <Program Files>\<name>\config\{apps.json,*.conf}.
    Get-ChildItem -Path $env:ProgramFiles -Directory -ErrorAction SilentlyContinue | ForEach-Object {
        $c = Join-Path $_.FullName 'config'
        if ((Test-Path (Join-Path $c 'apps.json')) -and (Get-ChildItem -Path $c -Filter '*.conf' -ErrorAction SilentlyContinue)) {
            $dirs += $c
        }
    }
    $dirs += $HostConfigDir
    foreach ($d in $dirs) {
        $f = Join-Path $d 'apps.json'
        if ((Test-Path $f) -and -not $found.Contains((Resolve-Path $f).Path)) { $found.Add((Resolve-Path $f).Path) }
    }
    return $found
}

function Get-HostName([string]$AppsJson) {
    return Split-Path -Leaf (Split-Path -Parent (Split-Path -Parent $AppsJson))
}

# [display] target of the installed ini (or of -Display when given).
function Get-DisplayTarget {
    if ($Display) { return $Display }
    $ini = Join-Path $DataDir 'sunshinevrbridge.ini'
    if (Test-Path $ini) {
        $m = [regex]::Match([IO.File]::ReadAllText($ini), '(?ms)^\[display\][^\[]*?^target\s*=\s*([^\r\n;]*)')
        if ($m.Success -and $m.Groups[1].Value.Trim()) { return $m.Groups[1].Value.Trim() }
    }
    return 'auto'
}

# True when the VR app should run on the host's own virtual display.
function Test-WantsVirtualDisplay([string]$Target) {
    return @('', 'auto', 'virtual') -contains $Target.Trim().ToLowerInvariant()
}

# Writes [display] target into the ini, adding the section to an ini from an older version.
function Set-IniDisplayTarget([string]$Ini, [string]$Target) {
    $text = [IO.File]::ReadAllText($Ini)
    if ($text -match '(?m)^\[display\]') {
        if ($text -match '(?ms)^\[display\][^\[]*?^target\s*=') {
            $text = [regex]::Replace($text, '(?ms)(^\[display\][^\[]*?^target\s*=)[^\r\n]*', "`$1 $Target")
        } else {
            $text = [regex]::Replace($text, '(?m)^\[display\]\s*$', "[display]`r`ntarget = $Target")
        }
    } else {
        $text = $text.TrimEnd() + "`r`n`r`n[display]`r`ntarget = $Target`r`nextend = true`r`n"
    }
    Write-Utf8File $Ini $text
}

function New-AppEntry([string]$Dir, [bool]$WithUuid, [bool]$VirtualDisplay = $true) {
    $ps = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $script = Join-Path $Dir 'scripts\vr-session.ps1'
    $base = "`"$ps`" -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$script`""
    $app = [ordered]@{
        'name'     = $AppName
        'detached' = @("$base start")
        'prep-cmd' = @([ordered]@{ 'do' = "$base prepare"; 'undo' = "$base stop"; 'elevated' = $false })
    }
    # The host's own virtual display, at the phone's resolution, without a client that asks
    # for it (Moonlight does not): Apollo "Always use Virtual Display" (virtual-display),
    # Vibeshine/Vibepollo "virtual-screen", next to the real screens (extended). Sunshine and
    # forks without one ignore these keys.
    $app['virtual-display'] = $VirtualDisplay
    $app['virtual-screen'] = $VirtualDisplay
    if ($VirtualDisplay) { $app['virtual-display-layout'] = 'extended' }
    # Apollo and its forks identify apps by uuid.
    if ($WithUuid) { $app['uuid'] = ([guid]::NewGuid().ToString().ToUpper()) }
    return New-Object PSObject -Property $app
}

function Restart-HostService([string]$HostName) {
    if ($NoServiceRestart) { Write-Info "restart the $HostName service yourself to load the new app"; return }
    $svc = Get-Service -ErrorAction SilentlyContinue | Where-Object {
        $_.Name -like "*$HostName*" -or $_.DisplayName -like "*$HostName*" }
    if (-not $svc) {
        Write-Info "no $HostName service found: restart $HostName yourself to load the new app"
        return
    }
    foreach ($s in $svc) {
        if ($s.Status -eq 'Running') {
            Restart-Service -InputObject $s -Force
            Write-Ok "restarted service $($s.Name)"
        }
    }
}

function Set-HostApp([string]$AppsJson, [string]$Dir, [bool]$VirtualDisplay = $true) {
    $json = Read-Json $AppsJson
    if (-not $json.PSObject.Properties['apps']) { Set-JsonProperty $json 'apps' @() }
    $apps = @($json.apps | Where-Object { $_ -ne $null })
    $withUuid = [bool]($apps | Where-Object { $_.PSObject.Properties['uuid'] })
    $entry = New-AppEntry $Dir $withUuid $VirtualDisplay
    $index = -1
    for ($i = 0; $i -lt $apps.Count; $i++) { if ($apps[$i].name -eq $AppName) { $index = $i } }
    if ($index -ge 0) {
        # Keep the host's own fields (cover image, uuid, per-app options) and refresh ours.
        foreach ($p in $entry.PSObject.Properties) {
            if ($p.Name -eq 'uuid' -and $apps[$index].PSObject.Properties['uuid']) { continue }
            Set-JsonProperty $apps[$index] $p.Name $p.Value
        }
        if (-not $VirtualDisplay -and $apps[$index].PSObject.Properties['virtual-display-layout']) {
            $apps[$index].PSObject.Properties.Remove('virtual-display-layout')
        }
    } else {
        $apps += $entry
    }
    $json.apps = $apps
    $bak = Backup-File $AppsJson
    Write-Json $AppsJson $json
    Write-Ok "app '$AppName' in $AppsJson (backup: $(Split-Path -Leaf $bak))"
}

function Remove-HostApp([string]$AppsJson) {
    $json = Read-Json $AppsJson
    if (-not $json.PSObject.Properties['apps']) { return $false }
    $apps = @($json.apps | Where-Object { $_ -ne $null })
    $keep = @($apps | Where-Object { $_.name -ne $AppName })
    if ($keep.Count -eq $apps.Count) { return $false }
    $json.apps = $keep
    [void](Backup-File $AppsJson)
    Write-Json $AppsJson $json
    return $true
}

function Test-HostApp([string]$AppsJson) {
    try {
        $json = Read-Json $AppsJson
        return [bool]($json.PSObject.Properties['apps'] -and ($json.apps | Where-Object { $_.name -eq $AppName }))
    } catch { return $false }
}

# ---- Steps --------------------------------------------------------------------------------

function Stop-RunningBridge([string]$Dir) {
    $exe = Join-Path $Dir 'bin\sunshinevrbridge.exe'
    if (Test-Path $exe) {
        $ErrorActionPreference = 'Continue'
        & $exe --stop 2>$null | Out-Null
        $ErrorActionPreference = 'Stop'
        Start-Sleep -Milliseconds 500
    }
    Get-Process -Name 'sunshinevrbridge' -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
}

function Install-Files {
    Write-Step "Files -> $InstallDir"
    if (-not (Test-Path (Join-Path $PackageRoot 'bin\sunshinevrbridge.exe'))) {
        throw "bin\sunshinevrbridge.exe not found next to this script's folder ($PackageRoot). " +
        'Run setup.ps1 from the extracted release package, or build one with: ' +
        'cmake --install build\windows-msvc --config Release --prefix <folder>'
    }
    $src = (Resolve-Path $PackageRoot).Path.TrimEnd('\')
    $dst = $InstallDir.TrimEnd('\')
    if ($src -ieq $dst) {
        Write-Ok 'running from the install folder, nothing to copy'
    } else {
        Stop-RunningBridge $dst
        if (-not (Test-Path $dst)) { New-Item -ItemType Directory -Path $dst | Out-Null }
        foreach ($item in @('bin', 'etc', 'sunshinevr', 'scripts', 'docs', 'LICENSE', 'README.md')) {
            $from = Join-Path $src $item
            if (-not (Test-Path $from)) { continue }
            $to = Join-Path $dst $item
            if (Test-Path $to) { Remove-Item -LiteralPath $to -Recurse -Force }
            Copy-Item -LiteralPath $from -Destination $to -Recurse
        }
        Write-Ok 'copied'
    }

    Write-Step "Configuration -> $DataDir"
    if (-not (Test-Path $DataDir)) { New-Item -ItemType Directory -Path $DataDir | Out-Null }
    # The bridge runs as the logged-in user (started by the streaming host): let users write
    # the log and edit the configuration without administrator rights.
    $sid = New-Object Security.Principal.SecurityIdentifier 'S-1-5-32-545' # BUILTIN\Users
    $acl = Get-Acl $DataDir
    $rule = New-Object Security.AccessControl.FileSystemAccessRule($sid, 'Modify',
        'ContainerInherit,ObjectInherit', 'None', 'Allow')
    $acl.AddAccessRule($rule)
    Set-Acl -Path $DataDir -AclObject $acl
    $ini = Join-Path $DataDir 'sunshinevrbridge.ini'
    if (Test-Path $ini) {
        Write-Ok "kept existing $ini"
    } else {
        $text = [IO.File]::ReadAllText((Join-Path $dst 'etc\sunshinevrbridge.ini'))
        $log = Join-Path $DataDir 'bridge.log'
        $text = [regex]::Replace($text, '(?m)^file\s*=\s*$', "file = $log")
        $text = [regex]::Replace($text, '(?m)^listen_port\s*=.*$', "listen_port = $Port")
        Write-Utf8File $ini $text
        Write-Ok "created $ini (log: $log)"
    }
    if ($Display) {
        Set-IniDisplayTarget $ini $Display
        Write-Ok "[display] target = $Display"
    }
}

function Install-Driver {
    Write-Step 'SteamVR driver'
    if ($SkipDriver) { Write-Info 'skipped (-SkipDriver)'; return }
    $vr = Get-SteamVRDir
    if (-not $vr) {
        Write-Warn 'SteamVR not found. Install SteamVR from Steam, start it once, then run this script again.'
        return
    }
    $reg = Join-Path $vr 'bin\win64\vrpathreg.exe'
    $driverDir = Join-Path $InstallDir $DriverName
    foreach ($d in Get-RegisteredDrivers) {
        if ((Split-Path -Leaf $d) -ieq $DriverName -and $d -ine $driverDir) {
            & $reg removedriver $d | Out-Null
            Write-Info "unregistered old copy $d"
        }
    }
    & $reg adddriver $driverDir | Out-Null
    if ((Get-RegisteredDrivers) -contains $driverDir) {
        Write-Ok "registered $driverDir"
    } else {
        Write-Warn ("vrpathreg did not record the driver. If you ran this from another administrator " +
            "account, run as your own user: `"$reg`" adddriver `"$driverDir`"")
    }
    $others = @(Get-RegisteredDrivers | Where-Object { (Split-Path -Leaf $_) -ine $DriverName })
    if ($others.Count -gt 0) { Write-Info ('other registered drivers: ' + ($others -join ', ')) }
    $vrto3d = Join-Path $vr 'drivers\vrto3d'
    if (Test-Path $vrto3d) { Write-Info "VRto3D is installed in $vrto3d" }
    if ($ForceDriver) { Set-ForcedDriver $DriverName }
}

function Set-ForcedDriver([string]$Name) {
    $f = Get-SteamConfigFile 'steamvr.vrsettings'
    if (-not $f) { Write-Warn 'steamvr.vrsettings not found (start SteamVR once first)'; return }
    $json = Read-Json $f
    if (-not $json.PSObject.Properties['steamvr']) { Set-JsonProperty $json 'steamvr' (New-Object PSObject) }
    if ($Name) {
        Set-JsonProperty $json.steamvr 'forcedDriver' $Name
    } elseif ($json.steamvr.PSObject.Properties['forcedDriver'] -and $json.steamvr.forcedDriver -eq $DriverName) {
        $json.steamvr.PSObject.Properties.Remove('forcedDriver')
    } else {
        return
    }
    [void](Backup-File $f)
    Write-Json $f $json
    if ($Name) { Write-Ok "SteamVR forced to use '$Name' ($f)" } else { Write-Ok "removed forcedDriver from $f" }
}

function Set-VRto3D {
    Write-Step 'VRto3D (OpenTrack input)'
    $f = Get-SteamConfigFile 'vrto3d\default_config.json'
    if (-not $f) {
        Write-Warn 'VRto3D config not found: install VRto3D and start SteamVR once, then run with -ConfigureVRto3D again.'
        return
    }
    $json = Read-Json $f
    Set-JsonProperty $json 'use_open_track' $true
    Set-JsonProperty $json 'open_track_port' 4242
    [void](Backup-File $f)
    Write-Json $f $json
    Write-Ok "use_open_track = true, open_track_port = 4242 in $f"
}

function Install-Firewall {
    Write-Step "Firewall (UDP $Port from the local network)"
    if ($SkipFirewall) { Write-Info 'skipped (-SkipFirewall)'; return }
    Get-NetFirewallRule -Group $FirewallGroup -ErrorAction SilentlyContinue | Remove-NetFirewallRule
    New-NetFirewallRule -DisplayName "sunshineVRbridge pose input (UDP $Port)" -Group $FirewallGroup `
        -Direction Inbound -Action Allow -Protocol UDP -LocalPort $Port -RemoteAddress LocalSubnet `
        -Program (Join-Path $InstallDir 'bin\sunshinevrbridge.exe') -Profile Any | Out-Null
    Write-Ok 'rule added (only devices on the same subnet can reach the bridge)'
}

function Install-HostApps {
    Write-Step "Streaming host app '$AppName'"
    if ($SkipHostApp) { Write-Info 'skipped (-SkipHostApp)'; return }
    $configs = @(Find-HostConfigs)
    if ($configs.Count -eq 0) {
        Write-Warn ('no Sunshine, Apollo, Vibeshine or Vibepollo found in Program Files. Install one, ' +
            'pass -HostConfigDir <its config folder>, or add the app by hand (-PrintAppJson).')
        return
    }
    $target = Get-DisplayTarget
    $virtual = Test-WantsVirtualDisplay $target
    if ($virtual) {
        Write-Info "display target '$target': the app uses the host's virtual display (Apollo-family hosts)"
    } else {
        Write-Info "display target '$target': the app does not ask for a virtual display; make the host capture that monitor"
    }
    foreach ($c in $configs) {
        $hostName = Get-HostName $c
        Set-HostApp $c $InstallDir $virtual
        Restart-HostService $hostName
    }
}

function Show-NextSteps {
    Write-Step 'Next steps'
    Write-Info '1. On the phone: install moonlightVRmod, pair it with this PC as usual (host web UI, PIN).'
    Write-Info '2. Long-press the PC in moonlightVRmod and turn VR mode on; pick your viewer (or scan its QR).'
    Write-Info '3. Set the stream resolution to the size SteamVR should render (both eyes side by side).'
    $t = Get-DisplayTarget
    if (Test-WantsVirtualDisplay $t) {
        Write-Info '   Apollo/Vibepollo/Vibeshine: nothing else; the app creates the virtual display itself.'
        Write-Info '   Sunshine: install a virtual display driver (or a dummy plug) - see "Which monitor" in the guide.'
    } else {
        Write-Info "   Display target '$t': make the host capture that same monitor (Sunshine: output_name)."
    }
    Write-Info "4. Start the '$AppName' app. SteamVR starts once the phone sends poses."
    Write-Info "   Session log: $DataDir\session.log   Bridge log: $DataDir\bridge.log"
    Write-Info "Full guide: $InstallDir\docs\setup.md"
}

function Invoke-Check {
    Write-Step 'Files'
    $exe = Join-Path $InstallDir 'bin\sunshinevrbridge.exe'
    if (Test-Path $exe) { Write-Ok $exe } else { Write-Warn "$exe missing (run setup.ps1 without -Check)" }
    $ini = Join-Path $DataDir 'sunshinevrbridge.ini'
    if (Test-Path $ini) { Write-Ok $ini } else { Write-Warn "$ini missing" }

    Write-Step 'Bridge'
    if (Test-Path $exe) {
        $ErrorActionPreference = 'Continue'
        $s = & $exe --status --config $ini 2>$null
        $ok = $LASTEXITCODE -eq 0
        $ErrorActionPreference = 'Stop'
        if ($ok) { Write-Ok "running: $s" } else { Write-Info 'not running (it is started by the streaming app)' }
    }
    if (Test-Path $exe) {
        Write-Step 'Monitors'
        $ErrorActionPreference = 'Continue'
        $lines = & $exe --list-displays --config $ini 2>&1
        $ErrorActionPreference = 'Stop'
        foreach ($l in $lines) { Write-Info "$l" }
        if (($lines -join "`n") -match 'duplicating') {
            Write-Info 'Windows mirrors displays (Win+P "Duplicate"): the driver switches to Extend when VR starts.'
        }
    }
    $busy = Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue
    if ($busy) {
        $owner = (Get-Process -Id $busy[0].OwningProcess -ErrorAction SilentlyContinue).ProcessName
        Write-Info "UDP $Port is in use by $owner"
    }

    Write-Step 'SteamVR'
    $vr = Get-SteamVRDir
    if ($vr) { Write-Ok "SteamVR at $vr" } else { Write-Warn 'SteamVR not found (install it and start it once)' }
    $driverDir = Join-Path $InstallDir $DriverName
    if ((Get-RegisteredDrivers) -contains $driverDir) { Write-Ok "driver registered: $driverDir" }
    else { Write-Warn 'driver not registered' }
    $others = @(Get-RegisteredDrivers | Where-Object { (Split-Path -Leaf $_) -ine $DriverName })
    if ($others.Count -gt 0) { Write-Info ('other registered drivers: ' + ($others -join ', ')) }
    $f = Get-SteamConfigFile 'steamvr.vrsettings'
    if ($f) {
        try {
            $j = Read-Json $f
            if ($j.PSObject.Properties['steamvr'] -and $j.steamvr.PSObject.Properties['forcedDriver']) {
                Write-Info "forcedDriver = $($j.steamvr.forcedDriver)"
            }
        } catch { }
    }

    Write-Step 'Firewall'
    if (Get-NetFirewallRule -Group $FirewallGroup -ErrorAction SilentlyContinue) { Write-Ok 'rule present' }
    else { Write-Warn "no firewall rule for UDP ${Port}: the phone's poses may be blocked" }

    Write-Step 'Streaming hosts'
    $configs = @(Find-HostConfigs)
    if ($configs.Count -eq 0) { Write-Warn 'no Sunshine-family host found' }
    foreach ($c in $configs) {
        if (Test-HostApp $c) { Write-Ok "$(Get-HostName $c): app '$AppName' present" }
        else { Write-Warn "$(Get-HostName $c): app '$AppName' missing ($c)" }
    }
    Write-Host ''
    if ($script:Problems -eq 0) { Write-Host 'Everything looks set up.' -ForegroundColor Green }
    else { Write-Host "$script:Problems problem(s) found." -ForegroundColor Yellow }
}

function Invoke-Uninstall {
    Write-Step 'Streaming host apps'
    foreach ($c in Find-HostConfigs) {
        if (Remove-HostApp $c) {
            Write-Ok "removed '$AppName' from $c"
            Restart-HostService (Get-HostName $c)
        }
    }
    Write-Step 'SteamVR driver'
    $vr = Get-SteamVRDir
    if ($vr) {
        $reg = Join-Path $vr 'bin\win64\vrpathreg.exe'
        foreach ($d in Get-RegisteredDrivers) {
            if ((Split-Path -Leaf $d) -ieq $DriverName) { & $reg removedriver $d | Out-Null; Write-Ok "unregistered $d" }
        }
        Set-ForcedDriver $null
    }
    Write-Step 'Firewall'
    Get-NetFirewallRule -Group $FirewallGroup -ErrorAction SilentlyContinue | Remove-NetFirewallRule
    Write-Ok 'rule removed'
    Write-Step 'Files'
    Stop-RunningBridge $InstallDir
    $self = (Resolve-Path $PackageRoot).Path.TrimEnd('\')
    if ($self -ieq $InstallDir.TrimEnd('\')) {
        Write-Info "running from ${InstallDir}: delete that folder yourself once this window is closed"
    } elseif (Test-Path $InstallDir) {
        Remove-Item -LiteralPath $InstallDir -Recurse -Force
        Write-Ok "deleted $InstallDir"
    }
    if ($Purge -and (Test-Path $DataDir)) {
        Remove-Item -LiteralPath $DataDir -Recurse -Force
        Write-Ok "deleted $DataDir"
    } else {
        Write-Info "kept $DataDir (configuration and logs; -Purge deletes it)"
    }
}

# ---- Main ---------------------------------------------------------------------------------

if ($PrintAppJson) {
    (New-AppEntry $InstallDir $false (Test-WantsVirtualDisplay (Get-DisplayTarget))) | ConvertTo-Json -Depth 8
    return
}

$needsAdmin = -not $Check
if ($needsAdmin -and -not (Test-Admin)) {
    Write-Host 'Asking for administrator rights...'
    $argv = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-NoExit', '-File', "`"$PSCommandPath`"")
    foreach ($kv in $PSBoundParameters.GetEnumerator()) {
        if ($kv.Value -is [System.Management.Automation.SwitchParameter]) {
            if ($kv.Value.IsPresent) { $argv += "-$($kv.Key)" }
        } elseif ($kv.Value -is [array]) {
            $argv += "-$($kv.Key)"; $argv += (($kv.Value | ForEach-Object { "`"$_`"" }) -join ',')
        } else {
            $argv += "-$($kv.Key)"; $argv += "`"$($kv.Value)`""
        }
    }
    Start-Process -FilePath (Get-Process -Id $PID).Path -Verb RunAs -ArgumentList $argv
    return
}

Write-Host "sunshineVRbridge setup  (install folder: $InstallDir)"
if ($Check) { Invoke-Check; return }
if ($Uninstall) { Invoke-Uninstall; return }

Install-Files
Install-Driver
if ($ConfigureVRto3D) { Set-VRto3D }
Install-Firewall
Install-HostApps
Show-NextSteps
Write-Host ''
if ($script:Problems -eq 0) { Write-Host 'Done.' -ForegroundColor Green }
else { Write-Host "Done, with $script:Problems warning(s) above." -ForegroundColor Yellow }
