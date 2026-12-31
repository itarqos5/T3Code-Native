# Builds with MSVC + Ninja. Usage: .\build.ps1 [-Config Debug] [-Run]
param(
    [ValidateSet('Release', 'Debug')][string]$Config = 'Release',
    [switch]$Run,
    [string]$Out  # Another output folder, for building while the app is open.
)
$ErrorActionPreference = 'Stop'

# Load the MSVC environment unless this shell already has it.
if (-not $env:VSCMD_VER) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'No Visual Studio C++ tools found.' }
    $env:PATH += ";$(Split-Path $vswhere)"  # vcvars64.bat expects vswhere on PATH
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
    }
}

& "$PSScriptRoot\fetch-skia.ps1"
& "$PSScriptRoot\fetch-webview2.ps1"

$build = Join-Path $PSScriptRoot "build\$($Config.ToLower())"
if ($Out) { $build = Join-Path $PSScriptRoot "build\$Out" }
cmake -S $PSScriptRoot -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Config" -DCMAKE_CXX_COMPILER=cl
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build $build
if ($LASTEXITCODE) { exit $LASTEXITCODE }

if ($Run) { Start-Process "$build\bin\T3Native.exe" }
