# Receives a source for a long time and checks for dropouts.
#   long_test.ps1 [-Source <name or unique part>] [-Minutes 30]
param([string]$Source, [int]$Minutes = 30)
. (Join-Path $PSScriptRoot 'common.ps1')
$probe = Join-Path $ToolsDir 'omt_probe.exe'
if (-not (Test-Path -LiteralPath $probe)) { Write-Host 'Build first (1 - Build release.bat)'; exit 3 }
if (-not $Source) {
    & $probe --list | Out-Host
    $Source = Read-Host "`nNombre de la fuente o una parte / Source name or part"
}
Start-Log 'long.log'
$code = Run $probe @('--source', $Source, '--any', '--seconds', [string](60 * $Minutes), '--wait', '30', '--csv', (Join-Path $LogDir 'long.csv'))
exit $code
