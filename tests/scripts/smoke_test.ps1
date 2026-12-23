# Smoke test of the core against the real libomt on this PC (no DAW needed).
#   smoke_test.ps1 [-Quick] [-Source "OBS"]   -Source adds a receive test of any source on the network
param([switch]$Quick, [string]$Source)
. (Join-Path $PSScriptRoot 'common.ps1')
Start-Log 'smoke.log'
$probe = Join-Path $ToolsDir 'omt_probe.exe'
$gen = Join-Path $ToolsDir 'omt_testgen.exe'
# Bring the tools up to date (seconds if nothing changed).
$cmake = Find-CMake
if ($cmake -and (Test-Path -LiteralPath (Join-Path $BuildDir 'CMakeCache.txt'))) {
    $code = Run $cmake @('--build', $BuildDir, '--config', 'Release', '--target', 'omt_probe', 'omt_testgen')
    if ($code) { Say 'RESULT: FAIL - the tools did not compile'; exit 1 }
}
if (-not (Test-Path -LiteralPath $probe)) { Say 'RESULT: FAIL - build first (build_release.ps1)'; exit 3 }
Say ("PC: {0}   {1}   {2} logical CPUs" -f $env:COMPUTERNAME, (Get-CimInstance Win32_OperatingSystem).Caption, $env:NUMBER_OF_PROCESSORS)
$secs = if ($Quick) { '10' } else { '30' }
$results = New-Object System.Collections.ArrayList
function Test([string]$Name, [int]$Code) {
    $r = switch ($Code) { 0 { 'PASS' } 1 { 'FAIL' } 3 { 'NOT AVAILABLE' } default { "ERROR $Code" } }
    [void]$results.Add(('{0,-15} {1}' -f $r, $Name))
}

# 1. Sender and receiver in one process, over libomt and TCP loopback.
Test 'libomt loopback, one process, 8 ch from 2 senders' (Run $probe @('--loopback', '--verbose', '--seconds', $secs, '--max-speed', '300', '--csv', (Join-Path $LogDir 'loopback.csv')))
Test 'source closed and reopened, one process' (Run $probe @('--loopback', '--verbose', '--expect-drops', '--seconds', '13', '--max-speed', '300'))
Test 'latency target changed live, 40 to 100 ms: one jump' (Run $probe @('--loopback', '--verbose', '--retarget', '100', '--seconds', '15', '--max-speed', '300'))
Test 'latency target changed live, 100 to 40 ms: one jump' (Run $probe @('--loopback', '--verbose', '--target', '100', '--retarget', '40', '--seconds', '15', '--max-speed', '300'))

# 2. Two processes: source rate, device rate, channels, block, clock errors (ppm).
$cases = @(
    @('48000', '48000', '2', '512', '0', '0'),
    @('44100', '48000', '2', '512', '0', '0'),
    @('48000', '44100', '2', '512', '0', '0'),
    @('96000', '48000', '2', '512', '0', '0'),
    @('48000', '96000', '2', '512', '0', '0'),
    @('48000', '48000', '32', '512', '0', '0'),
    @('48000', '48000', '2', '64', '0', '0'),
    @('48000', '48000', '2', '2048', '0', '0'),
    @('48000', '48000', '2', '512', '100', '-100')
)
if ($Quick) { $cases = $cases[0, 1, 5] }
$n = 0
foreach ($c in $cases) {
    $n++
    $name = "OMTtest$n"
    $title = "two processes: $($c[2]) ch, source $($c[0]) Hz ($($c[4]) ppm) -> device $($c[1]) Hz ($($c[5]) ppm), block $($c[3])"
    Say "`n=== $title"
    $g = Start-Process -FilePath $gen -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $LogDir "gen$n.log") `
        -ArgumentList "--name $name --channels $($c[2]) --rate $($c[0]) --block $($c[3]) --ppm $($c[4]) --verbose"
    try {
        Test $title (Run $probe @('--source', "($name)", '--verbose', '--rate', $c[1], '--block', $c[3], '--ppm', $c[5], '--max-speed', $(if ($c[4] -eq '0') { '300' } else { '500' }), '--seconds', $secs, '--csv', (Join-Path $LogDir "case$n.csv")))
    } finally {
        if (-not $g.HasExited) { $g.Kill(); $g.WaitForExit() }
        Say ('generator: ' + (Get-Content -LiteralPath (Join-Path $LogDir "gen$n.log") -Tail 1))
    }
}

# 3. What is on the network, and one external source if asked for.
[void](Run $probe @('--list'))
if ($Source) { Test "receive `"$Source`"" (Run $probe @('--source', $Source, '--any', '--seconds', $secs, '--wav', (Join-Path $LogDir 'external.wav'))) }

Say "`n=== SMOKE TEST ==="
$results | ForEach-Object { Say $_ }
if ($results -match '^(FAIL|ERROR|NOT)') { Say 'RESULT: FAIL'; exit 1 }
Say 'RESULT: PASS'
exit 0
