# Downloads the prebuilt Skia used by the desktop app into third_party/skia.
$ErrorActionPreference = 'Stop'
$url = 'https://github.com/aseprite/skia/releases/download/m124-08a5439a6b/Skia-Windows-Release-x64.zip'
$sha256 = '5a371a4b2819bb4eb96e36cd75fa623585e1d5477e253a970302b6f2471b6934'
$dest = Join-Path $PSScriptRoot 'third_party\skia'
if (Test-Path "$dest\out\Release-x64\skia.lib") { return }

$zip = Join-Path $env:TEMP 'skia-m124-x64.zip'
Invoke-WebRequest $url -OutFile $zip -UseBasicParsing
if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $sha256) { throw 'Skia download does not match the expected hash.' }
New-Item -ItemType Directory -Force $dest | Out-Null
Expand-Archive $zip -DestinationPath $dest -Force
Remove-Item $zip
