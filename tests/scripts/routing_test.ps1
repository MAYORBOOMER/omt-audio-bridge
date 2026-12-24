# OMT routing (redirect) against the real libomt. ASCII only (PowerShell 5.1).
#   routing_test.ps1 [-Times 50]             omtaudio_redirect_check: the 10 steps, then the stress run
#   routing_test.ps1 -Watch [-Source <name>] follows a routed source while its destination is changed by hand
param([switch]$Watch, [string]$Source, [int]$Times = 50, [int]$Minutes = 20)
. (Join-Path $PSScriptRoot 'common.ps1')
$probe = Join-Path $ToolsDir 'omt_probe.exe'
$check = Join-Path $BuildDir 'core\tests\Release\omtaudio_redirect_check.exe'

# Same as Run, with the time in front of each line, to compare with the OMT logs.
function RunTimed([string]$Exe, [string[]]$Arguments) {
    Say ("`n> {0} {1}" -f $Exe, ($Arguments -join ' '))
    $ErrorActionPreference = 'Continue'
    & $Exe @Arguments 2>&1 | ForEach-Object { Say ('{0}  {1}' -f (Get-Date -Format 'HH:mm:ss.f'), $_) }
    return $LASTEXITCODE
}

if ($Watch) {
    Start-Log ('routing_watch_{0}.log' -f (Get-Date -Format 'HHmmss'))
    $cmake = Find-CMake
    if ($cmake) {
        $code = Run $cmake @('--build', $BuildDir, '--config', 'Release', '--target', 'omt_probe')
        if ($code) { Say 'RESULT: FAIL - omt_probe did not compile'; exit 1 }
    }
    if (-not (Test-Path -LiteralPath $probe)) { Say 'RESULT: FAIL - build first (1 - Build release.bat)'; exit 3 }
    if (-not $Source) {
        Say "`nBuscando fuentes / Looking for sources..."
        & $probe --list | ForEach-Object { Say $_ }
        $Source = Read-Host "`nSalida virtual del router (nombre o una parte) / Router output (name or part)"
    }
    Say "Ctrl+C para terminar / to stop"
    # --wait: the router may have no destination yet.
    exit (RunTimed $probe @('--source', $Source, '--any', '--verbose', '--seconds', [string](60 * $Minutes), '--wait', '600'))
}

Start-Log 'routing.log'
if (-not (Test-Path -LiteralPath $check)) { Say 'RESULT: FAIL - build first (1 - Build release.bat)'; exit 3 }
$a = RunTimed $check @()
Say "`nWaiting 15 s: the names of a closed program stay announced for a while"
Start-Sleep -Seconds 15
$b = RunTimed $check @('--stress', [string]$Times)
Say ("`n10 steps: {0}   stress x{1}: {2}" -f $(if ($a) { "FAIL ($a)" } else { 'PASS' }), $Times, $(if ($b) { "FAIL ($b)" } else { 'PASS' }))
if ($a -or $b) { Say 'RESULT: FAIL'; exit 1 }
Say 'RESULT: PASS'
exit 0
