# Validates the built plugin with the VST3 SDK validator (extended tests) and,
# if available, with pluginval.
#   validate.ps1 [-Plugin <path to .vst3>] [-Strictness 1..10] [-Pluginval <pluginval.exe>] [-DownloadPluginval]
# pluginval (GPLv3) is only run as an external tool: it is never linked or shipped.
param([string]$Plugin, [ValidateRange(1, 10)][int]$Strictness = 8, [string]$Pluginval, [switch]$DownloadPluginval)
. (Join-Path $PSScriptRoot 'common.ps1')
Start-Log 'validate.log'
if (-not $Plugin) { $Plugin = $PluginPath }
if (-not (Test-Path -LiteralPath $Plugin)) { Say "RESULT: FAIL - not found: $Plugin (build first)"; exit 3 }

# Pinned pluginval release.
$pvUrl = 'https://github.com/Tracktion/pluginval/releases/download/v1.0.4/pluginval_Windows.zip'
$pvSha = 'c08e61ce3b96db41636f8ec7e76f4c7e2c13ebdac7fa1b5a1f52b4f32ec715ab'

$failed = @()
$validator = Get-ChildItem -LiteralPath $BuildDir -Recurse -Filter validator.exe -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -match 'Release' } | Select-Object -First 1
if ($validator) {
    $env:OMTAUDIO_BACKEND = 'mock'
    $code = Run $validator.FullName @('-e', $Plugin)
    if ($code) { $failed += 'SDK validator' }
} else {
    $failed += 'validator.exe not found'
}

if (-not $Pluginval) {
    $c = Get-Command pluginval -ErrorAction SilentlyContinue
    $local = Join-Path $BuildDir 'pluginval\pluginval.exe'
    if ($c) { $Pluginval = $c.Source } elseif (Test-Path -LiteralPath $local) { $Pluginval = $local }
}
if (-not $Pluginval -and $DownloadPluginval) {
    $dir = Join-Path $BuildDir 'pluginval'
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $zip = Join-Path $dir 'pluginval.zip'
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Say "Downloading $pvUrl"
    Invoke-WebRequest -UseBasicParsing -Uri $pvUrl -OutFile $zip
    $sha = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLower()
    if ($sha -ne $pvSha) { Say "RESULT: FAIL - pluginval checksum mismatch ($sha)"; exit 1 }
    Expand-Archive -LiteralPath $zip -DestinationPath $dir -Force
    $Pluginval = Join-Path $dir 'pluginval.exe'
}
$pv = 'pluginval skipped (use -DownloadPluginval)'
if ($Pluginval) {
    # pluginval is a GUI program: wait for it and take its log from a folder.
    $env:OMTAUDIO_BACKEND = 'mock'
    $pvLogs = Join-Path $LogDir 'pluginval'
    New-Item -ItemType Directory -Force -Path $pvLogs | Out-Null
    $line = '--strictness-level {0} --timeout-ms 120000 --output-dir "{1}" --validate-in-process --validate "{2}"' -f $Strictness, $pvLogs, $Plugin
    Say "`n> $Pluginval $line"
    $stdout = Join-Path $LogDir 'pluginval_stdout.log'
    $p = Start-Process -FilePath $Pluginval -ArgumentList $line -PassThru -Wait -NoNewWindow -RedirectStandardOutput $stdout
    Get-Content -LiteralPath $stdout | ForEach-Object { Say $_ }
    $pv = "pluginval strictness $Strictness, exit code $($p.ExitCode)"
    if ($p.ExitCode) { $failed += 'pluginval' }
}
Say "`n$pv"
if ($failed.Count) { Say ("RESULT: FAIL - {0}" -f ($failed -join ', ')); exit 1 }
Say 'RESULT: PASS'
exit 0
