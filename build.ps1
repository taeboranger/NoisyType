param([string]$ObsBin = "$env:ProgramFiles\obs-studio\bin\64bit")
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -version '[17.0,18.0)' -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) {throw 'Missing VS C++ x64 tools'}
$tools = Get-ChildItem "$vs\VC\Tools\MSVC" -Directory | Sort-Object Name -Descending | Select-Object -First 1
$bin = Join-Path $tools.FullName 'bin\Hostx64\x64'
$cmake = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if (!(Test-Path $cmake)) {$cmake='cmake.exe'}
if ((Get-Item "$ObsBin\obs.dll").VersionInfo.ProductVersion -notlike '33.0.3*') {throw 'Tested SDK requires OBS 33.0.3'}
New-Item -ItemType Directory -Force build,deps,dist | Out-Null
$zip = "deps/obs-33.0.3.zip"
if (!(Test-Path $zip)) {
    curl.exe -fLsS "https://codeload.github.com/obsproject/obs-studio/zip/refs/tags/33.0.3" -o $zip
    if ($LASTEXITCODE) {throw 'OBS download failed'}
}
if ((Get-FileHash $zip).Hash -ne '85A9D6D3DCDB6C972A445E8F0B3C03E1DB9D914E9666C3A94BF0A15DF4CADCE7') {throw 'OBS source archive hash mismatch'}
if (!(Test-Path deps/obs-studio-33.0.3/libobs/obs.h)) {
    tar -xf $zip -C deps 'obs-studio-33.0.3/libobs' 'obs-studio-33.0.3/deps/w32-pthreads'
    if ($LASTEXITCODE) {throw 'Header extraction failed'}
}
# Use OBS 33.0.3's pinned Qt development files. Never ship a second Qt runtime.
if (!(Test-Path deps/qt6/lib/Qt6Widgets.lib)) {
    if (!(Test-Path deps/qt6.zip)) {
        curl.exe -fsSL --retry 2 "https://github.com/obsproject/obs-deps/releases/download/2026-10-23/windows-deps-qt6-2026-10-23-x64.zip" -o deps/qt6.zip
        if ($LASTEXITCODE) {throw 'Qt download failed'}
    }
    if ((Get-FileHash deps/qt6.zip).Hash -ne '78CD7A138464BB6EDCDD3B85FCD63A5A7C69E369629963F3BC395BAB74FB3F47') { throw 'Qt SDK hash mismatch' }
    New-Item -ItemType Directory -Force deps/qt6 | Out-Null
    tar -xf deps/qt6.zip -C deps/qt6 include/QtCore include/QtWidgets include/QtGui lib/Qt6Core.lib lib/Qt6Gui.lib lib/Qt6Widgets.lib mkspecs/win32-msvc
    if ($LASTEXITCODE) { throw 'Qt SDK extraction failed' }
}
# Build a local import library using the installed binary, without copying OBS.
$exports = & "$bin\dumpbin.exe" /nologo /exports "$ObsBin\obs.dll" | ForEach-Object {
    if ($_ -match '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(\w+)') {$Matches[1]}
}
if ($exports -notcontains 'obs_startup') {throw 'No OBS exports'}
@('LIBRARY obs.dll','EXPORTS') + $exports | Set-Content build/obs.def -Encoding ascii
& "$bin\lib.exe" /nologo /machine:x64 /def:build/obs.def /out:build/obs.lib
if ($LASTEXITCODE) {throw 'Import library failed'}
& $cmake -S . -B build -G "Visual Studio 17 2022" -A x64
if ($LASTEXITCODE) {throw 'Configure failed'}
& $cmake --build build --config Release --parallel 1 -- /nodeReuse:false
if ($LASTEXITCODE) {throw 'Compile failed'}
$env:PATH = "$ObsBin;$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$ObsBin\platforms"
& .\build\Release\rate_check.exe
if ($LASTEXITCODE) {throw 'Sample rate test failed'}
foreach ($hz in 48000,44100,96000,192000) {
    foreach ($layout in 'mono','stereo') {
        & .\build\Release\obs_check.exe 'build/Release/NoisyTyping.dll' V6 $hz $layout
        if ($LASTEXITCODE) {throw "libobs smoke test failed at $hz Hz ($layout)"}
    }
}
& .\build\Release\panel_check.exe
if ($LASTEXITCODE) {throw 'Qt panel test failed'}
$helper = Start-Process -FilePath "$PSScriptRoot\build\Release\KeyboardActivity.exe" -ArgumentList '--self-test' -WindowStyle Hidden -PassThru -Wait
if ($helper.ExitCode) {throw 'Keyboard activity self-test failed'}
Write-Host 'Keyboard activity self-test PASS'

# Package only the runtime files and instructions from this build.
$archive = Join-Path $PSScriptRoot 'dist\NoisyType-v0.6.0-beta.3-windows-x64.zip'
$stage = Join-Path $PSScriptRoot ('build\package-' + [guid]::NewGuid().ToString('N'))
$plugin = Join-Path $stage 'NoisyTyping'
New-Item -ItemType Directory -Force "$plugin\bin\64bit","$plugin\data\locale" | Out-Null
Copy-Item build/Release/NoisyTyping.dll "$plugin\bin\64bit\"
Set-Content -LiteralPath "$plugin\data\locale\ko-KR.ini" -Value 'FilterName="NoisyTyping"' -Encoding ascii
Copy-Item build/Release/KeyboardActivity.exe,README.md -Destination $stage
Compress-Archive -Path $plugin,"$stage\KeyboardActivity.exe","$stage\README.md" -DestinationPath $archive -Force
Get-FileHash $archive | Format-List
