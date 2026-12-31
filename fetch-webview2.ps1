# Downloads Microsoft's WebView2 SDK (the built-in browser's header and loader) into third_party/webview2.
$ErrorActionPreference = 'Stop'
$version = '1.0.4443.33'
$url = "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$version/microsoft.web.webview2.$version.nupkg"
$sha256 = 'a570cb0767db31c525040c4f889aa32cedbd71ff92d5fc2e0e98b85f9530d44b'
$dest = Join-Path $PSScriptRoot 'third_party\webview2'
if (Test-Path "$dest\build\native\include\WebView2.h") { return }

$zip = Join-Path $env:TEMP "webview2-$version.zip"
Invoke-WebRequest $url -OutFile $zip -UseBasicParsing
if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $sha256) { throw 'WebView2 download does not match the expected hash.' }
New-Item -ItemType Directory -Force $dest | Out-Null
Expand-Archive $zip -DestinationPath $dest -Force
Remove-Item $zip
