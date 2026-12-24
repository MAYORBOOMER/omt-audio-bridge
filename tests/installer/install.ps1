# Installs or removes "OMT Audio Bridge.vst3" (libomt.dll is inside the bundle).
#   install.ps1                 C:\Program Files\Common Files\VST3   (asks for administrator)
#   install.ps1 -User           %LOCALAPPDATA%\Programs\Common\VST3  (no administrator)
#   install.ps1 -Uninstall [-User]
#   -Source <path to .vst3>     default: next to this script
param([switch]$User, [switch]$Uninstall, [string]$Source, [switch]$Quiet)
$ErrorActionPreference = 'Stop'
$name = 'OMT Audio Bridge.vst3'

function Stop-Here([int]$Code, [string]$Text) {
    Write-Host ''
    Write-Host $Text
    if (-not $Quiet) { Read-Host 'Press Enter to close' | Out-Null }
    exit $Code
}

$userRoot = Join-Path $env:LOCALAPPDATA 'Programs\Common\VST3'
$allRoot = Join-Path $env:CommonProgramW6432 'VST3'
$root = if ($User) { $userRoot } else { $allRoot }
$target = Join-Path $root $name
# A copy of the other kind: DAWs would find both, so say so.
$other = Join-Path $(if ($User) { $allRoot } else { $userRoot }) $name
$otherBat = if ($User) { 'Uninstall.bat' } else { 'Uninstall for this user only.bat' }
$note = if (Test-Path -LiteralPath $other) { "`nNOTE: there is another copy in $other`nTo remove it, run `"$otherBat`"." } else { '' }
if (-not $Source) { $Source = Join-Path $PSScriptRoot $name }

$me = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
if (-not $User -and -not $me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    $a = '-NoProfile -ExecutionPolicy Bypass -File "{0}" -Source "{1}"' -f $PSCommandPath, $Source
    if ($Uninstall) { $a += ' -Uninstall' }
    if ($Quiet) { $a += ' -Quiet' }
    try { $p = Start-Process powershell -Verb RunAs -ArgumentList $a -PassThru -Wait } catch { Stop-Here 2 'Cancelled: administrator permission is needed. "Install for this user only" does not need it.' }
    exit $p.ExitCode
}

try {
    if ($Uninstall) {
        if (-not (Test-Path -LiteralPath $target)) { Stop-Here 0 "Not installed: $target$note" }
        # Renaming fails as a whole while a DAW has the plugin loaded, so nothing is left half removed.
        $old = "$target.old-$PID"
        try { Rename-Item -LiteralPath $target -NewName (Split-Path $old -Leaf) } catch { Stop-Here 1 'The plugin is in use. Close your DAW and try again.' }
        Remove-Item -LiteralPath $old -Recurse -Force
        Stop-Here 0 "Removed: $target$note"
    }

    $dll = Join-Path $Source 'Contents\x86_64-win\OMT Audio Bridge.vst3'
    $omt = Join-Path $Source 'Contents\x86_64-win\libomt.dll'
    foreach ($f in $dll, $omt) { if (-not (Test-Path -LiteralPath $f)) { Stop-Here 1 "Missing file: $f (unzip the whole package first)" } }

    New-Item -ItemType Directory -Force -Path $root | Out-Null
    $new = "$target.new-$PID"
    Copy-Item -LiteralPath $Source -Destination $new -Recurse
    Get-ChildItem -LiteralPath $new -Recurse -File | Unblock-File
    $old = $null
    if (Test-Path -LiteralPath $target) {
        $old = "$target.old-$PID"
        try { Rename-Item -LiteralPath $target -NewName (Split-Path $old -Leaf) } catch {
            Remove-Item -LiteralPath $new -Recurse -Force
            Stop-Here 1 'The previous version is in use. Close your DAW and try again.'
        }
    }
    Rename-Item -LiteralPath $new -NewName $name
    if ($old) { Remove-Item -LiteralPath $old -Recurse -Force }
    Stop-Here 0 "Installed: $target`nOpen your DAW and rescan VST3 plugins. If Windows asks, allow the DAW through the firewall on private networks.$note"
} catch {
    Stop-Here 1 ("Error: {0}" -f $_.Exception.Message)
}
