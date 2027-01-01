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

# Every build of the app itself is the next nightly: 0.1, 0.2 ... 0.9, 1.0. The x.y.z in front is
# changed by hand only. Test builds (-Out, Debug) keep the number.
$versionFile = Join-Path $PSScriptRoot 'VERSION'
$previous = $null
if ($Config -eq 'Release' -and -not $Out) {
    $previous = (Get-Content $versionFile -TotalCount 1).Trim()
    if ($previous -notmatch '^(\d+\.\d+\.\d+)(?:-nightly-(\d+)\.(\d))?$') { throw "VERSION reads '$previous'." }
    $tenths = [int]$Matches[2] * 10 + [int]$Matches[3] + 1
    $next = '{0}-nightly-{1}.{2}' -f $Matches[1], [int][math]::Floor($tenths / 10), ($tenths % 10)
    Set-Content $versionFile $next -Encoding ascii
    Write-Host "Version $next"
}
# A build that fails does not use up its number.
function Stop-Build($code) {
    if ($previous) { Set-Content $versionFile $previous -Encoding ascii }
    exit $code
}

$build = Join-Path $PSScriptRoot "build\$($Config.ToLower())"
if ($Out) { $build = Join-Path $PSScriptRoot "build\$Out" }
cmake -S $PSScriptRoot -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Config" -DCMAKE_CXX_COMPILER=cl
if ($LASTEXITCODE) { Stop-Build $LASTEXITCODE }
cmake --build $build
if ($LASTEXITCODE) { Stop-Build $LASTEXITCODE }

# Only the newest nightly installer is kept.
$version = (Get-Content $versionFile -TotalCount 1).Trim()
Get-ChildItem "$build\bin\T3Setup-*-nightly-*.exe" -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -ne "T3Setup-$version.exe" } | Remove-Item -Force

if ($Run) { Start-Process "$build\bin\T3Native.exe" }
