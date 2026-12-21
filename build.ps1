param([string]$ObsBin, [switch]$FreecShot)
if (!$ObsBin) {
    $ObsBin = if ($FreecShot) { "$HOME\AppData\Local\SOOPStudio\SOOPStudio\bin\64bit" }
              else { "$env:ProgramFiles\obs-studio\bin\64bit" }
}
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -version '[17.0,18.0)' -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) {throw 'Missing VS C++ x64 tools'}
$tools = Get-ChildItem "$vs\VC\Tools\MSVC" -Directory | Sort-Object Name -Descending | Select-Object -First 1
$bin = Join-Path $tools.FullName 'bin\Hostx64\x64'
$cmake = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if (!(Test-Path $cmake)) {$cmake='cmake.exe'}
if ($FreecShot) {
    $version='31.0.2'
    $sdkHash='B2BB5A45BFF1E7C204056AC8BAE178E65F94DA9211B6294F9555229625887F85'
    $qtRelease='2024-09-12'
    $qtHash='4D15CE13DBB0A8A2CABCCE5AE0DA5E80EE589B482A61B2025378465C1DA32C4F'
    $qt='deps/qt6-fs'
    $work='build/freecshot'
    $name='NoisyTypeFreecShot'
    $label='V6 FreecShot Preview 1'
    $option='ON'
    if ((Get-Item "$ObsBin/Qt6Core.dll").VersionInfo.FileVersion -notlike '6.6.3*') {
        throw 'FreecShot Plus build requires the tested Qt 6.6.3 runtime'
    }
} else {
    $version='33.0.3'
    $sdkHash='85A9D6D3DCDB6C972A445E8F0B3C03E1DB9D914E9666C3A94BF0A15DF4CADCE7'
    $qtRelease='2026-10-23'
    $qtHash='78CD7A138464BB6EDCDD3B85FCD63A5A7C69E369629963F3BC395BAB74FB3F47'
    $qt='deps/qt6'
    $work='build'
    $name='NoisyTyping'
    $label='V6 Beta 3'
    $option='OFF'
}
if ((Get-Item "$ObsBin/obs.dll").VersionInfo.ProductVersion -notlike "$version*") {throw "Tested SDK requires libobs $version"}
New-Item -ItemType Directory -Force $work,deps,dist | Out-Null
$zip = "deps/obs-$version.zip"
if (!(Test-Path $zip)) {
    curl.exe -fLsS "https://codeload.github.com/obsproject/obs-studio/zip/refs/tags/$version" -o $zip
    if ($LASTEXITCODE) {throw 'OBS download failed'}
}
if ((Get-FileHash $zip).Hash -ne $sdkHash) {throw 'OBS source archive hash mismatch'}
if (!(Test-Path "deps/obs-studio-$version/libobs/obs.h")) {
    tar -xf $zip -C deps "obs-studio-$version/libobs" "obs-studio-$version/deps/w32-pthreads"
    if ($LASTEXITCODE) {throw 'Header extraction failed'}
}
# Only headers and import libraries. The host supplies its own Qt runtime.
if (!(Test-Path "$qt/lib/Qt6Widgets.lib")) {
    if (!(Test-Path "$qt.zip")) {
        curl.exe -fsSL --retry 2 "https://github.com/obsproject/obs-deps/releases/download/$qtRelease/windows-deps-qt6-$qtRelease-x64.zip" -o "$qt.zip"
        if ($LASTEXITCODE) {throw 'Qt SDK download failed'}
    }
    if ((Get-FileHash "$qt.zip").Hash -ne $qtHash) {throw 'Qt SDK hash mismatch'}
    New-Item -ItemType Directory -Force $qt | Out-Null
    tar -xf "$qt.zip" -C $qt include/QtCore include/QtWidgets include/QtGui lib/Qt6Core.lib lib/Qt6Gui.lib lib/Qt6Widgets.lib mkspecs/win32-msvc
    if ($LASTEXITCODE) { throw 'Qt SDK extraction failed' }
}
# Build a local import library using the installed binary, without copying OBS.
$exports = & "$bin\dumpbin.exe" /nologo /exports "$ObsBin\obs.dll" | ForEach-Object {
    if ($_ -match '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(\w+)') {$Matches[1]}
}
if ($exports -notcontains 'obs_startup') {throw 'No OBS exports'}
# Avoid relinking the installed, tested DLL on documentation-only rebuilds.
$definition = @('LIBRARY obs.dll','EXPORTS') + $exports
if (!(Test-Path "$work/obs.lib") -or !(Test-Path "$work/obs.def") -or
    ((Get-Content "$work/obs.def") -join "`n") -cne ($definition -join "`n")) {
    $definition | Set-Content "$work/obs.def" -Encoding ascii
    & "$bin\lib.exe" /nologo /machine:x64 "/def:$work/obs.def" "/out:$work/obs.lib"
    if ($LASTEXITCODE) {throw 'Import library failed'}
}
& $cmake -S . -B $work "-DNT_FREECSHOT=$option" -G "Visual Studio 17 2022" -A x64
if ($LASTEXITCODE) {throw 'Configure failed'}
& $cmake --build $work --config Release --parallel 1 -- /nodeReuse:false
if ($LASTEXITCODE) {throw 'Compile failed'}
$env:PATH = "$ObsBin;$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$ObsBin\platforms"
$out=Join-Path $PSScriptRoot "$work/Release"
if ($FreecShot) {
    # Keep test scenes, calibration blobs and panel snapshots out of the OBS test tree.
    New-Item -ItemType Directory -Force "$work/build" | Out-Null
    Set-Location $work
}
& "$out/rate_check.exe"
if ($LASTEXITCODE) {throw 'Sample rate test failed'}
foreach ($hz in 48000,44100,96000,192000) {
    foreach ($layout in 'mono','stereo') {
        & "$out/obs_check.exe" "$out/$name.dll" $label $hz $layout
        if ($LASTEXITCODE) {throw "libobs smoke test failed at $hz Hz ($layout)"}
    }
}
& "$out/panel_check.exe"
if ($LASTEXITCODE) {throw 'Qt panel test failed'}
$helper = Start-Process -FilePath "$out/KeyboardActivity.exe" -ArgumentList '--self-test' -WindowStyle Hidden -PassThru -Wait
if ($helper.ExitCode) {throw 'Keyboard activity self-test failed'}
Write-Host 'Keyboard activity self-test PASS'

# Package only the runtime files and instructions from this build.
Set-Location $PSScriptRoot
$archiveName = if ($FreecShot) {'NoisyType-FreecShotPlus-V6-preview.1-windows-x64.zip'}
               else {'NoisyType-v0.6.0-beta.3-windows-x64.zip'}
$archive = Join-Path $PSScriptRoot "dist/$archiveName"
$stage = Join-Path $PSScriptRoot ("$work/package-" + [guid]::NewGuid().ToString('N'))
if ($FreecShot) {
    $plugin = Join-Path $stage 'SOOPStudio'
    $binary = "$plugin/obs-plugins/64bit"
    $locale = "$plugin/data/obs-plugins/$name/locale"
} else {
    $plugin = Join-Path $stage $name
    $binary = "$plugin/bin/64bit"
    $locale = "$plugin/data/locale"
}
New-Item -ItemType Directory -Force $binary,$locale | Out-Null
Copy-Item "$out/$name.dll" -Destination $binary
Set-Content -LiteralPath "$locale/ko-KR.ini" -Value 'FilterName="NoisyTyping"' -Encoding ascii
$guide = if ($FreecShot) {'FREECSHOT.md'} else {'README.md'}
Copy-Item "$out/KeyboardActivity.exe" -Destination $stage
Copy-Item $guide -Destination "$stage/README.md"
Compress-Archive -Path $plugin,"$stage/KeyboardActivity.exe","$stage/README.md" -DestinationPath $archive -Force
Get-FileHash $archive | Format-List
