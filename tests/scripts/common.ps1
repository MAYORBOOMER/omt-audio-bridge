# Shared helpers for the build and test scripts. ASCII only (PowerShell 5.1).
$ErrorActionPreference = 'Stop'
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$BuildDir = if ($env:OMTAUDIO_BUILD_DIR) { $env:OMTAUDIO_BUILD_DIR } else { Join-Path $RepoRoot 'build' }
$LogDir = Join-Path $BuildDir 'logs'
$ToolsDir = Join-Path $BuildDir 'tools\Release'
$PluginPath = Join-Path $BuildDir 'VST3\Release\OMT Audio Bridge.vst3'
$script:LogFile = $null
try { [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch { }   # names with accents from our tools

function Start-Log([string]$Name) {
    New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
    $script:LogFile = Join-Path $LogDir $Name
    Set-Content -LiteralPath $script:LogFile -Encoding UTF8 -Value ("{0}  {1}" -f $Name, (Get-Date -Format 's'))
}

function Say([string]$Text) {
    Write-Host $Text
    if ($script:LogFile) { Add-Content -LiteralPath $script:LogFile -Encoding UTF8 -Value $Text }
}

# Runs a program, shows and logs its output, and returns its exit code.
function Run([string]$Exe, [string[]]$Arguments) {
    Say ("`n> {0} {1}" -f $Exe, ($Arguments -join ' '))
    $old = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'   # 5.1 turns stderr lines into errors
    & $Exe @Arguments 2>&1 | ForEach-Object { Say ([string]$_) }
    $code = $LASTEXITCODE
    $ErrorActionPreference = $old
    return $code
}

# CMake from the PATH, or the one that comes with Visual Studio.
function Find-CMake {
    $c = Get-Command cmake -ErrorAction SilentlyContinue
    if ($c) { return $c.Source }
    $vs = Find-VS2022
    if ($vs) {
        $p = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
        if (Test-Path -LiteralPath $p) { return $p }
    }
    return $null
}

function Find-VS2022 {
    $w = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $w)) { return $null }
    $p = & $w -version '[17.0,18.0)' -latest -products '*' `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($p) { return ($p | Select-Object -First 1) }
    return $null
}
