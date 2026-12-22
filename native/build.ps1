param([string]$Sdk = "$env:TEMP\7tv-d2d-sdk", [switch]$Test)
$ErrorActionPreference = "Stop"
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw "Install the Visual Studio C++ x64 build tools and Windows SDK." }
$src = Join-Path $Sdk "libwebp-1.6.0"
$out = Join-Path $Sdk "d2d-build"
if (!(Test-Path "$src\src\webp\demux.h")) {
    New-Item -ItemType Directory -Path $Sdk -Force | Out-Null
    Invoke-WebRequest -UseBasicParsing "https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz" -OutFile "$Sdk\libwebp.tar.gz"
    if ((Get-FileHash "$Sdk\libwebp.tar.gz").Hash -ne "E4AB7009BF0629FD11982D4C2AA83964CF244CFFBA7347ECD39019A9E38C4564") { throw "libwebp mismatch" }
    tar.exe -xf "$Sdk\libwebp.tar.gz" -C $Sdk
    if ($LASTEXITCODE) { throw "libwebp extraction failed" }
}
if (!(Test-Path "$out\Release\libwebpdecoder.lib")) {
    cmake -S $src -B $out -G "Visual Studio 17 2022" -A x64 -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DWEBP_BUILD_EXTRAS=OFF -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_LIBWEBPMUX=OFF -DWEBP_BUILD_WEBPMUX=OFF
    if ($LASTEXITCODE) { throw "CMake configure failed" }
    cmake --build $out --config Release --target webpdecoder --parallel 6
    if ($LASTEXITCODE) { throw "libwebp build failed" }
}
Push-Location $PSScriptRoot
try {
    $env:WEBP_SRC = $src
    $env:D2D_BUILD = $out
    $env:VS_INIT = "$vs\VC\Auxiliary\Build\vcvars64.bat"
    $env:TARGET = '/LD picker.cpp /link /OUT:..\7tv-picker.dll /IMPLIB:"%D2D_BUILD%\picker.lib" /Brepro'
    if ($Test) { $env:TARGET = 'picker.test.cpp /link /OUT:"%D2D_BUILD%\picker.test.exe" /IMPLIB:"%D2D_BUILD%\picker.test.lib"' }
    $env:TARGET = $env:TARGET.Replace('%D2D_BUILD%', $out)
    & cmd.exe /d /c 'call "%VS_INIT%" >nul && cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /Fo"%D2D_BUILD%\\" /I"%WEBP_SRC%" /I"%WEBP_SRC%\src" "%WEBP_SRC%\src\demux\anim_decode.c" "%WEBP_SRC%\src\demux\demux.c" "%D2D_BUILD%\Release\libwebpdecoder.lib" windowsapp.lib user32.lib gdi32.lib winhttp.lib d2d1.lib dwrite.lib windowscodecs.lib ole32.lib %TARGET%'
    if ($LASTEXITCODE) { throw "Native build failed" }
    if ($Test) {
        & "$out\picker.test.exe"
        if ($LASTEXITCODE) { throw "Native tests failed" }
        return
    }
    Copy-Item "$src\COPYING" ..\libwebp-LICENSE.txt
    Copy-Item "$src\PATENTS" ..\libwebp-PATENTS.txt
    $hash = (Get-FileHash ..\7tv-picker.dll).Hash.ToLowerInvariant()
    $js = (Resolve-Path ..\7tv.js).Path
    $source = [IO.File]::ReadAllText($js) -replace 'const pickerHash = "[^"]+";', ('const pickerHash = "' + $hash + '";')
    [IO.File]::WriteAllText($js, $source, [Text.UTF8Encoding]::new($false))
    Write-Output $hash
} finally { Pop-Location }
