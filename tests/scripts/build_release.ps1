# Release build + unit tests + SDK validator + distributable folder and zip.
#   powershell -ExecutionPolicy Bypass -File tests\scripts\build_release.ps1 [-Clean] [-SkipTests] [-NoPackage]
param([switch]$Clean, [switch]$SkipTests, [switch]$NoPackage)
. (Join-Path $PSScriptRoot 'common.ps1')
Start-Log 'build.log'

function Finish([int]$Code, [string]$Text) {
    Say "`nRESULT: $Text"
    exit $Code
}

try {
    $vs = Find-VS2022
    if (-not $vs) { Finish 3 'FAIL - Visual Studio 2022 with "Desktop development with C++" was not found. Add it in the Visual Studio Installer.' }
    $cmake = Find-CMake
    if (-not $cmake) { Finish 3 'FAIL - CMake was not found. Add "C++ CMake tools for Windows" in the Visual Studio Installer.' }
    Say "Visual Studio: $vs"
    Say "CMake:         $cmake"
    if (Get-Command git -ErrorAction SilentlyContinue) {
        $head = & cmd /c "git -c safe.directory=* -C `"$RepoRoot`" log -1 --format=%h_%s 2>nul"
        Say "Commit:        $head"
    }
    if (-not (Test-Path -LiteralPath (Join-Path $RepoRoot 'third_party\vst3sdk\CMakeLists.txt'))) {
        Finish 3 'FAIL - VST3 SDK missing. Run: git submodule update --init --recursive'
    }
    if ($Clean -and (Test-Path -LiteralPath (Join-Path $BuildDir 'CMakeCache.txt'))) {
        Say "Removing $BuildDir"
        Get-ChildItem -LiteralPath $BuildDir -Force | Where-Object { $_.Name -ne 'logs' } | Remove-Item -Recurse -Force
    }

    $sw = [Diagnostics.Stopwatch]::StartNew()
    $code = Run $cmake @('-S', $RepoRoot, '-B', $BuildDir, '-G', 'Visual Studio 17 2022', '-A', 'x64')
    if ($code) { Finish 1 "FAIL - CMake configuration (exit code $code)" }
    $code = Run $cmake @('--build', $BuildDir, '--config', 'Release', '--parallel')
    if ($code) { Finish 1 "FAIL - compilation (exit code $code). Look for 'error' in build\logs\build.log" }
    Say ("Build time: {0:N0} s" -f $sw.Elapsed.TotalSeconds)
    $warnings = @(Select-String -LiteralPath $script:LogFile -Pattern '\\(core|plugins|tests)\\.*: warning ' | ForEach-Object { $_.Line.Trim() } | Sort-Object -Unique)
    Say ("Warnings in our own code: {0}" -f $warnings.Count)

    if (-not (Test-Path -LiteralPath $PluginPath)) { Finish 1 "FAIL - $PluginPath was not produced" }

    if (-not $SkipTests) {
        $ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
        $code = Run $ctest @('--test-dir', $BuildDir, '-C', 'Release', '--output-on-failure', '--repeat', 'until-pass:3')
        if ($code) { Finish 1 'FAIL - tests, three times in a row (see above)' }
        # The tests run in real time and a busy PC can break one. A retry is allowed, but never silent.
        $retried = @(Select-String -LiteralPath $script:LogFile -Pattern 'Test\s+#\d+: (\S+) .*\*\*\*' | ForEach-Object { $_.Matches[0].Groups[1].Value } | Sort-Object -Unique)
        if ($retried.Count) { Say ("WARNING: passed only after a retry: {0}" -f ($retried -join ', ')) }
    }

    # Editor pictures with this PC's fonts (Segoe UI). The tools fail if a text
    # does not fit, in English or Spanish. Reported, but it does not stop the build.
    $shots = Join-Path $BuildDir 'snapshots'
    New-Item -ItemType Directory -Force -Path $shots | Out-Null
    $script:TextsFit = $true
    foreach ($t in 'omt_receive_snapshot.exe', 'omt_send_snapshot.exe') {
        $exe = Join-Path $BuildDir "bin\Release\$t"
        if (Test-Path -LiteralPath $exe) { if (Run $exe @($shots)) { $script:TextsFit = $false } }
        else { Say "WARNING: $t not found"; $script:TextsFit = $false }
    }
    Say ("Editor texts fit: {0}   (pictures in {1})" -f $script:TextsFit, $shots)

    if (-not $NoPackage) {
        # out\OMT Audio Bridge <version> Windows x64\  +  .zip  +  SHA256SUMS.txt
        $version = (Select-String -LiteralPath (Join-Path $BuildDir 'CMakeCache.txt') -Pattern '^CMAKE_PROJECT_VERSION:STATIC=(.+)$').Matches[0].Groups[1].Value
        $out = Join-Path $RepoRoot 'out'
        $name = "OMT-Audio-Bridge-$version-Windows-x64"
        $dir = Join-Path $out $name
        if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse -Force }
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
        Copy-Item -LiteralPath $PluginPath -Destination $dir -Recurse
        # Linker by-products do not belong in the package.
        Get-ChildItem -LiteralPath $dir -Recurse -File | Where-Object { '.exp', '.lib', '.pdb', '.ilk' -contains $_.Extension } | Remove-Item -Force
        $inst = Join-Path $RepoRoot 'tests\installer'
        foreach ($f in 'install.ps1', 'Install.bat', 'Install for this user only.bat', 'Uninstall.bat', 'Uninstall for this user only.bat', 'README.txt') {
            Copy-Item -LiteralPath (Join-Path $inst $f) -Destination $dir
        }
        Copy-Item -LiteralPath (Join-Path $RepoRoot 'LICENSE') -Destination (Join-Path $dir 'LICENSE.txt')
        Copy-Item -LiteralPath (Join-Path $RepoRoot 'THIRD_PARTY_NOTICES.md') -Destination $dir
        $zip = "$dir.zip"
        if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
        # Not Compress-Archive: in PowerShell 5.1 it writes "\" inside the zip, which other systems do not read as folders.
        Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
        $archive = [IO.Compression.ZipFile]::Open($zip, 'Create')
        try {
            foreach ($f in Get-ChildItem -LiteralPath $dir -Recurse -File -Force) {
                $entry = "$name/" + $f.FullName.Substring($dir.Length + 1).Replace('\', '/')
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $f.FullName, $entry, 'Optimal')
            }
        } finally { $archive.Dispose() }
        $hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLower()
        Set-Content -LiteralPath (Join-Path $out 'SHA256SUMS.txt') -Encoding ASCII -Value "$hash  $name.zip"
        Say "Package: $zip"
        Say "SHA-256: $hash"
    }
    Finish 0 'PASS'
} catch {
    Finish 1 ("FAIL - {0} (line {1})" -f $_.Exception.Message, $_.InvocationInfo.ScriptLineNumber)
}
