# Builds the Inno Setup installer from the package of build_release.ps1 and
# rewrites out\SHA256SUMS.txt with the zip and the installer.
. (Join-Path $PSScriptRoot 'common.ps1')
Start-Log 'installer.log'
$iscc = @()
foreach ($root in ${env:ProgramFiles(x86)}, $env:ProgramFiles, (Join-Path $env:LOCALAPPDATA 'Programs')) {
    foreach ($v in 'Inno Setup 7', 'Inno Setup 6') { $iscc += Join-Path $root "$v\ISCC.exe" }
}
$iscc = $iscc | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (-not $iscc) { Say 'RESULT: NOT AVAILABLE - Inno Setup is not installed. GitHub Actions builds the installer anyway.'; exit 3 }
$out = Join-Path $RepoRoot 'out'
$dir = Get-ChildItem -LiteralPath $out -Directory -Filter 'OMT-Audio-Bridge-*-Windows-x64' | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $dir) { Say 'RESULT: FAIL - build first (build_release.ps1)'; exit 3 }
$version = $dir.Name -replace '^OMT-Audio-Bridge-(.+)-Windows-x64$', '$1'
$code = Run $iscc @("/DAppVersion=$version", (Join-Path $RepoRoot 'tests\installer\omt-audio-bridge.iss'))
if ($code) { Say "RESULT: FAIL - Inno Setup (exit code $code)"; exit 1 }
$lines = foreach ($n in "OMT-Audio-Bridge-$version-Windows-x64.zip", "OMT-Audio-Bridge-$version-Setup.exe") {
    '{0}  {1}' -f (Get-FileHash -LiteralPath (Join-Path $out $n) -Algorithm SHA256).Hash.ToLower(), $n
}
Set-Content -LiteralPath (Join-Path $out 'SHA256SUMS.txt') -Encoding ASCII -Value $lines
$lines | ForEach-Object { Say $_ }
Say 'RESULT: PASS'
exit 0
