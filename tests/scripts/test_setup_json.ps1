# Checks the apps.json editing of scripts/windows/setup.ps1 without installing anything.
# CI runs it with Windows PowerShell 5.1 (what users have); it also runs with pwsh 7.
param([string]$Setup = (Join-Path $PSScriptRoot '..\..\scripts\windows\setup.ps1'))
Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'
if ($PSVersionTable.PSVersion.Major -lt 6) { Remove-TypeData -TypeName System.Array -ErrorAction SilentlyContinue }

# Load only the function definitions, not the script's main part.
$ast = [System.Management.Automation.Language.Parser]::ParseFile((Resolve-Path $Setup).Path, [ref]$null, [ref]$null)
foreach ($f in $ast.FindAll({ $args[0] -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $true)) {
    . ([scriptblock]::Create($f.Extent.Text))
}
$AppName = 'VR (SteamVR)'
$NoServiceRestart = $true
if (-not $env:SystemRoot) { $env:SystemRoot = [IO.Path]::GetTempPath() }
$dir = Join-Path ([IO.Path]::GetTempPath()) ("svb-test-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $dir | Out-Null
$failures = 0
function Assert([bool]$Cond, [string]$What) {
    if ($Cond) { Write-Host "ok   $What" } else { Write-Host "FAIL $What"; $script:failures++ }
}

try {
    $sun = Join-Path $dir 'sunshine.json'
    Write-Utf8File $sun '{"env":{"PATH":"$(PATH)"},"apps":[{"name":"Desktop","image-path":"desktop.png"}]}'
    $apo = Join-Path $dir 'apollo.json'
    Write-Utf8File $apo '{"env":{},"apps":[{"name":"Desktop","uuid":"AAAA","virtual-display":true}]}'
    $empty = Join-Path $dir 'empty.json'
    Write-Utf8File $empty '{"env":{}}'

    foreach ($f in @($sun, $apo, $empty)) {
        Set-HostApp $f $dir
        Set-HostApp $f $dir   # twice: must not duplicate
        $j = [IO.File]::ReadAllText($f) | ConvertFrom-Json
        $vr = @($j.apps | Where-Object { $_.name -eq $AppName })
        Assert ($vr.Count -eq 1) "$(Split-Path -Leaf $f): one VR app"
        Assert ([IO.File]::ReadAllText($f) -notmatch '"Count"') "$(Split-Path -Leaf $f): plain JSON arrays"
        Assert (@($vr[0].detached).Count -eq 1 -and $vr[0].detached[0] -match 'vr-session\.ps1" start$') "$(Split-Path -Leaf $f): detached start command"
        Assert (@($vr[0].'prep-cmd')[0].undo -match 'vr-session\.ps1" stop$') "$(Split-Path -Leaf $f): undo stop command"
        $bytes = [IO.File]::ReadAllBytes($f)
        Assert (-not ($bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB)) "$(Split-Path -Leaf $f): no BOM"
        Assert (Test-HostApp $f) "$(Split-Path -Leaf $f): Test-HostApp"
    }
    $j = [IO.File]::ReadAllText($sun) | ConvertFrom-Json
    Assert ($j.env.PATH -eq '$(PATH)') 'sunshine: env kept'
    Assert (-not ($j.apps | Where-Object { $_.name -eq $AppName }).PSObject.Properties['uuid']) 'sunshine: no uuid added'
    $j = [IO.File]::ReadAllText($apo) | ConvertFrom-Json
    Assert ([bool]($j.apps | Where-Object { $_.name -eq $AppName }).uuid) 'apollo: uuid added'
    Assert ((@($j.apps)[0].'virtual-display') -eq $true) 'apollo: other apps untouched'

    Assert (Remove-HostApp $apo) 'apollo: removed'
    $j = [IO.File]::ReadAllText($apo) | ConvertFrom-Json
    Assert (@($j.apps).Count -eq 1 -and -not (Test-HostApp $apo)) 'apollo: only Desktop left'
    Assert (Remove-HostApp $empty) 'empty: removed'
    Assert ([IO.File]::ReadAllText($empty) -match '"apps":\s*\[\s*\]') 'empty: apps is []'
} finally {
    Remove-Item -LiteralPath $dir -Recurse -Force
}
if ($failures -gt 0) { Write-Host "$failures failure(s)"; exit 1 }
Write-Host 'all passed'
exit 0
