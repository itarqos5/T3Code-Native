# Builds T3 Native Connect, the phone app, into build\android. No Gradle: the Tailscale helper
# is compiled with Go and the NDK, then aapt2, javac, d8 and apksigner put the APK together.
#   .\android\build.ps1             a release APK for phones (arm64)
#   .\android\build.ps1 -Emulator   a debuggable APK that also runs on the x86_64 emulator
param([switch]$Emulator)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$out = Join-Path $root $(if ($Emulator) { 'build\android-test' } else { 'build\android' })

$sdk = @($env:ANDROID_HOME, $env:ANDROID_SDK_ROOT, 'D:\Dev\Android\sdk', "$env:LOCALAPPDATA\Android\Sdk") |
    Where-Object { $_ -and (Test-Path "$_\platforms") } | Select-Object -First 1
if (-not $sdk) { throw 'No Android SDK found. Set ANDROID_HOME.' }
$tools = (Get-ChildItem "$sdk\build-tools" | Sort-Object { [version]$_.Name } | Select-Object -Last 1).FullName
$platform = (Get-ChildItem "$sdk\platforms" -Filter 'android-*' |
    Sort-Object { [double]($_.Name -replace 'android-', '') } | Select-Object -Last 1).FullName + '\android.jar'
$ndk = (Get-ChildItem "$sdk\ndk" | Sort-Object { [version]$_.Name } | Select-Object -Last 1).FullName
$clang = "$ndk\toolchains\llvm\prebuilt\windows-x86_64\bin"
$java = if ($env:JAVA_HOME) { "$env:JAVA_HOME\bin\" } else { '' }

# No parameter names of its own: a tool's "-p" would be taken for one.
function Run {
    $program, $rest = $args
    & $program @rest
    if ($LASTEXITCODE -ne 0) { throw "$program failed" }
}

Remove-Item -Recurse -Force "$out\work" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$out\work\assets", "$out\work\res\drawable", "$out\work\res\values", "$out\work\classes" | Out-Null
Copy-Item "$root\src\desktop\Inter.ttf" "$out\work\assets"
Copy-Item "$root\docs\icon.png" "$out\work\res\drawable\icon.png"
Copy-Item "$PSScriptRoot\res\values\*.xml" "$out\work\res\values"
Copy-Item "$PSScriptRoot\res\drawable\*.xml" "$out\work\res\drawable"

# The version is the PC app's: 1.0.0-nightly-0.7 is code 1000007, and a plain 1.0.0 is above its
# nightlies.
$version = (Get-Content "$root\VERSION" -Raw).Trim()
if ($version -notmatch '^(\d+)\.(\d+)\.(\d+)(?:-nightly-(\d+)\.(\d))?$') { throw "Bad VERSION: $version" }
$step = if ($Matches[4]) { [int]$Matches[4] * 10 + [int]$Matches[5] } else { 999 }
$code = (([int]$Matches[1] * 100 + [int]$Matches[2]) * 100 + [int]$Matches[3]) * 1000 + $step

# The same program the PC app carries, with the same parts of Tailscale left out.
$tags = [regex]::Match((Get-Content "$root\src\t3net\CMakeLists.txt" -Raw), 'set\(T3NET_TAGS "([^"]+)"').Groups[1].Value
$tags = ($tags -split ',' | Where-Object { $_ -ne 'ts_omit_androiddns' }) -join ','
$abis = @(@{ abi = 'arm64-v8a'; arch = 'arm64'; cc = 'aarch64-linux-android29-clang.cmd' })
if ($Emulator) { $abis += @{ abi = 'x86_64'; arch = 'amd64'; cc = 'x86_64-linux-android29-clang.cmd' } }
Push-Location "$root\src\t3net"
try {
    foreach ($one in $abis) {
        $env:GOOS = 'android'; $env:GOARCH = $one.arch; $env:CGO_ENABLED = '1'; $env:CC = "$clang\$($one.cc)"
        Run go build -trimpath "-ldflags=-s -w -checklinkname=0" "-tags=$tags" -o "$out\work\lib\$($one.abi)\libt3net.so" .
    }
} finally {
    Remove-Item env:GOOS, env:GOARCH, env:CGO_ENABLED, env:CC -ErrorAction SilentlyContinue
    Pop-Location
}

Run "$tools\aapt2.exe" compile --dir "$out\work\res" -o "$out\work\res.zip"
$link = @('link', '-o', "$out\work\base.apk", '--manifest', "$PSScriptRoot\AndroidManifest.xml", '-I', $platform,
    '-A', "$out\work\assets", '--version-code', $code, '--version-name', $version, "$out\work\res.zip")
if ($Emulator) { $link += '--debug-mode' }
Run "$tools\aapt2.exe" @link

$sources = (Get-ChildItem "$PSScriptRoot\java" -Recurse -Filter *.java).FullName
Run "${java}javac.exe" -nowarn -encoding utf-8 --release 17 -classpath $platform -d "$out\work\classes" @sources
$classes = (Get-ChildItem "$out\work\classes" -Recurse -Filter *.class).FullName
Run "$tools\d8.bat" --release --min-api 29 --lib $platform --output "$out\work" @classes

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$zip = [IO.Compression.ZipFile]::Open("$out\work\base.apk", 'Update')
try {
    [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, "$out\work\classes.dex", 'classes.dex') | Out-Null
    foreach ($one in $abis) {
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
            $zip, "$out\work\lib\$($one.abi)\libt3net.so", "lib/$($one.abi)/libt3net.so") | Out-Null
    }
} finally { $zip.Dispose() }

# Updates only install over an app signed with the same key, so it is made once and kept.
$key = if ($env:T3N_KEYSTORE) { $env:T3N_KEYSTORE } else { "$env:USERPROFILE\.t3native\connect.keystore" }
if (-not (Test-Path $key)) {
    New-Item -ItemType Directory -Force (Split-Path $key) | Out-Null
    Run "${java}keytool.exe" -genkeypair -keystore $key -storepass t3native -keypass t3native -alias connect `
        -keyalg RSA -keysize 2048 -validity 10000 -dname 'CN=T3 Native Connect'
}
$apk = "$out\T3NativeConnect-$version.apk"
Get-ChildItem $out -Filter 'T3NativeConnect-*' | Remove-Item -Force
Run "$tools\zipalign.exe" -f -p 4 "$out\work\base.apk" "$out\work\aligned.apk"
Run "$tools\apksigner.bat" sign --ks $key --ks-pass pass:t3native --ks-key-alias connect --out $apk "$out\work\aligned.apk"
Remove-Item "$apk.idsig" -ErrorAction SilentlyContinue
"Built $apk ($([math]::Round((Get-Item $apk).Length / 1MB, 1)) MB)"
