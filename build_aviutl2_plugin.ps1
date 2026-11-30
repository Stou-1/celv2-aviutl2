# AviUtl2 出力プラグイン（CelV2）のビルドと配布 zip 作り。MSVC（vswhere で探す。CELV2_VS で指定可）。
# 使い方: powershell -ExecutionPolicy Bypass -File build_aviutl2_plugin.ps1 [-Encoder <exe> -EncoderMd5 <md5> -EncoderRev <commit> | -Tools -Celv2Src <dir>] [-Test] [-Package] [-DryRun]
#   既定        : aviutl2_plugin\bin\ に celv2.auo2（配布用）、celv2_test.auo2（host.exe 用: 環境変数 CELV2_AVIUTL2_INI
#                 の ini を使う）、tests.exe、host.exe を作る
#   -Tools      : 同梱する celv2enc.exe と av2_mux.exe を静的 CRT（/MT）で作り直し、aviutl2_plugin\bin\celv2\ に置く
#                 （AVM も /MT で作り直す。初回は 10 分ほど）。ソースはコピーしてから使い、元の場所には書かない
#   -Encoder    : CelV2 のリリースの celv2enc.exe（/MD）を bin\celv2\ に置く（作り直さない）。-EncoderMd5 と違えば止まる。
#                 その exe が読む VC++ ランタイムの DLL（msvcp140、vcruntime140、vcruntime140_1）を Visual Studio の
#                 VC\Redist から隣にコピーし、celv2enc.version.txt に -EncoderRev と md5 を書く。-Tools とは同時に使えない
#   -Test       : tests.exe を bin\celv2\ の celv2enc / av2_mux で走らせる（-Tools を一度も走らせていなければ、
#                 オプション名の照合に -Celv2Src の作業ツリーを読むだけ使う。それもなければ SKIP と出す）
#   -Package    : aviutl2_plugin\dist\CelV2-AviUtl2-<日付>.zip を作る
#   -DryRun     : 引数と見つけた道具（VS、-Celv2Src の HEAD、av2-tools の _deps）を表示して、何も作らずに終わる
param(
    [switch]$Tools, [switch]$Test, [switch]$Package, [switch]$DryRun,
    [string]$Celv2Src,                           # celv2enc: この git の HEAD を使う（-Tools では必須）
    [string]$Encoder, [string]$EncoderMd5, [string]$EncoderRev,  # -Encoder: リリースの celv2enc.exe、その md5 と commit
    [string]$AvmRoot = "$HOME\avm",              # AVM v1.0.0（git 管理のファイルと作業ツリーの変更）
    [string]$Av2Tools = "$HOME\av2-tools",       # av2-tools: ffbcb39 + aviutl2_plugin\third_party\av2-tools の 2 つの patch
    [string]$BuildDir = "$env:TEMP\celv2-aviutl2-build")
$ErrorActionPreference = 'Stop'
$root = Join-Path $PSScriptRoot 'aviutl2_plugin'
$bin = Join-Path $root 'bin'
$toolsOut = Join-Path $bin 'celv2'
function Fail($m) { Write-Host "build_aviutl2_plugin: $m"; exit 1 }
function Run([string]$what) { if ($LASTEXITCODE) { Fail "$what failed ($LASTEXITCODE)" } }

if ($Tools) {
    if (-not $Celv2Src) { Fail '-Tools needs -Celv2Src <a git work tree of CelV2> (its HEAD is built)' }
    if (-not (Test-Path (Join-Path $Celv2Src 'src\main.cpp'))) { Fail "-Celv2Src $Celv2Src has no src\main.cpp" }
    if (-not (Test-Path (Join-Path $AvmRoot 'av2\av2.cmake'))) { Fail "-AvmRoot $AvmRoot is not an AVM tree" }
    if (-not (Test-Path (Join-Path $Av2Tools 'CMakeLists.txt'))) { Fail "-Av2Tools $Av2Tools is not an av2-tools tree" }
}
if ($Encoder) {
    if ($Tools) { Fail '-Encoder and -Tools both write bin\celv2\celv2enc.exe: pass one' }
    if (-not $EncoderMd5 -or -not $EncoderRev) { Fail '-Encoder needs -EncoderMd5 <md5 of the release file> and -EncoderRev <its celv2 commit>' }
    if (-not (Test-Path -LiteralPath $Encoder)) { Fail "-Encoder $Encoder not found" }
    $encMd5 = (Get-FileHash -Algorithm MD5 -LiteralPath $Encoder).Hash.ToLowerInvariant()
    if ($encMd5 -ne $EncoderMd5.ToLowerInvariant()) { Fail "-Encoder $Encoder has md5 $encMd5, not $EncoderMd5" }
}
# The VC++ runtime DLLs a /MD celv2enc imports (dumpbin /dependents; the api-ms-win-crt-* ones ship with Windows 10+), as CelV2's gui\package.ps1.
$crtDlls = 'msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll'
# FetchContent sources from an earlier configure of -Av2Tools (its _build\_deps) are used offline; without them CMake downloads.
$deps = (Join-Path $Av2Tools '_build\_deps').Replace('\', '/')
$haveDeps = @('cli11', 'spdlog', 'nlohmann_json' | Where-Object { Test-Path "$deps/$_-src" }).Count -eq 3

# Visual Studio: $env:CELV2_VS, else the newest install with the C++ x64 tools (as CelV2's scripts\env.ps1).
$env:PATH = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer;$env:PATH"
$vs = if ($env:CELV2_VS) { $env:CELV2_VS } else {
    vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
}
if (-not $vs -or -not (Test-Path "$vs\VC\Auxiliary\Build\vcvars64.bat")) { Fail 'Visual Studio with the C++ x64 tools not found (set CELV2_VS to its folder)' }
if ($DryRun) {
    Write-Host "build_aviutl2_plugin: dry run: Tools=$Tools Test=$Test Package=$Package"
    Write-Host "  VS        $vs"
    if ($Celv2Src) { Write-Host "  Celv2Src  $Celv2Src (HEAD $(git -C $Celv2Src rev-parse --short HEAD))" } else { Write-Host '  Celv2Src  (none)' }
    Write-Host "  AvmRoot   $AvmRoot"
    Write-Host ("  Av2Tools  $Av2Tools (" + $(if ($haveDeps) { "offline: FetchContent sources in $deps" } else { 'no _build\_deps: CMake downloads CLI11, spdlog, nlohmann/json' }) + ')')
    Write-Host "  BuildDir  $BuildDir"
    exit 0
}
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object { if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($matches[1])" $matches[2] } }
$env:PATH = "$env:LOCALAPPDATA\bin\NASM;$env:ProgramFiles\LLVM\bin;$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;$env:ProgramFiles\Git\usr\bin;$env:ProgramFiles\Git\bin;$env:PATH"
New-Item -ItemType Directory -Force $BuildDir, $bin, $toolsOut | Out-Null

# An initial-cache file: flags with a trailing backslash (d1trimfile) cannot pass through PowerShell's quoting.
function InitCache([string]$file, [string]$trim, [string[]]$extra) {
    $t = ($trim + '\').Replace('\', '\\')
    $lines = @('set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded CACHE STRING "")',
        "set(CMAKE_C_FLAGS `"/DWIN32 /D_WINDOWS /utf-8 /d1trimfile:$t`" CACHE STRING `"`")",
        "set(CMAKE_CXX_FLAGS `"/DWIN32 /D_WINDOWS /GR /EHsc /utf-8 /d1trimfile:$t`" CACHE STRING `"`")") + $extra
    $lines | Set-Content -Encoding ascii $file
}
function Fresh([string]$dir) { if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }; New-Item -ItemType Directory $dir | Out-Null }

if ($Tools) {
    # 1. AVM as a static library with the static CRT (celv2enc links it; a /MD avm.lib cannot go into a /MT exe).
    $avmSrc = Join-Path $BuildDir 'avmsrc'; $avmBld = Join-Path $BuildDir 'avm'
    if (-not (Test-Path "$avmBld\avm.lib")) {
        Fresh $avmSrc
        Push-Location $AvmRoot
        cmd /c "git ls-files -z | tar --null -T - -cf - | tar -xf - -C `"$($avmSrc.Replace('\', '/'))`""; Run 'copy of AVM'
        Pop-Location
        # __FILE__ in AVM's sources and in files generated in its build folder: no builder's path.
        $map = ('/clang:-ffile-prefix-map={0}=avm /clang:-ffile-prefix-map={1}=avm /clang:-ffile-prefix-map={2}=avm-build /clang:-ffile-prefix-map={3}=avm-build' -f
            $avmSrc.Replace('\', '/'), $avmSrc, $avmBld.Replace('\', '/'), $avmBld)
        # TFLite off (ML_PART_SPLIT and DIP_EXT_PRUNING would force it on): CelV2 never calls AVM's ML pruning; keeps third-party notices to AVM only.
        cmake -S $avmSrc -B $avmBld -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl `
            -DCMAKE_POLICY_DEFAULT_CMP0091=NEW -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -Dprotobuf_MSVC_STATIC_RUNTIME=ON `
            "-DCMAKE_C_FLAGS=/DWIN32 /D_WINDOWS $map" "-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /GR /EHsc $map" `
            -DENABLE_TESTS=0 -DENABLE_DOCS=0 "-DCMAKE_ASM_NASM_COMPILER=$((Get-Command nasm.exe).Source)" `
            -DCONFIG_TENSORFLOW_LITE=0 -DCONFIG_ML_PART_SPLIT=0 -DCONFIG_DIP_EXT_PRUNING=0; Run 'AVM configure'
        cmake --build $avmBld --target avmenc --parallel $env:NUMBER_OF_PROCESSORS; Run 'AVM build'
    }

    # 2. celv2enc from the HEAD of $Celv2Src, against that AVM.
    $cSrc = Join-Path $BuildDir 'celv2src'; $cBld = Join-Path $BuildDir 'celv2'
    Fresh $cSrc
    Push-Location $Celv2Src
    cmd /c "git archive HEAD | tar -x -C `"$($cSrc.Replace('\', '/'))`""; Run 'git archive of celv2'
    $rev = git rev-parse --short HEAD
    Pop-Location
    InitCache "$BuildDir\celv2-init.cmake" $cSrc @()
    if (Test-Path $cBld) { Remove-Item -Recurse -Force $cBld }
    cmake -C "$BuildDir\celv2-init.cmake" -S $cSrc -B $cBld -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl `
        "-DAVM_ROOT=$avmSrc" "-DAVM_LIB_BUILD=$avmBld"; Run 'celv2 configure'
    # Without the Vulkan headers or slangc CelV2 configures with no GPU path (CELV2_VULKAN OFF) and says so only in a
    # STATUS line. CELV2_VULKAN is a plain variable, so check the two cache entries cmake\vulkan.cmake turns it on with.
    $cache = Get-Content "$cBld\CMakeCache.txt"
    foreach ($k in 'CELV2_VK_INCLUDE', 'CELV2_SLANGC') {
        if (-not ($cache | Where-Object { $_ -match "^${k}:\w+=(.+)$" -and $matches[1] -notmatch 'NOTFOUND$' })) {
            Fail "celv2 configured without Vulkan ($k not found, so CELV2_VULKAN is OFF): install the Vulkan headers and slangc (LunarG Vulkan SDK)"
        }
    }
    cmake --build $cBld --target celv2enc --parallel $env:NUMBER_OF_PROCESSORS; Run 'celv2enc build'
    Copy-Item "$cBld\celv2enc.exe" $toolsOut -Force
    foreach ($n in $crtDlls) { Remove-Item -LiteralPath (Join-Path $toolsOut $n) -ErrorAction SilentlyContinue }  # a /MT exe needs none
    Set-Content -Encoding ascii (Join-Path $toolsOut 'celv2enc.version.txt') "celv2 $rev"

    # 3. av2_mux: av2-tools ffbcb39 with the CelV2 GUI's own MP4 writer and the loop-restoration bounds fix.
    $aSrc = Join-Path $BuildDir 'av2tools'; $aBld = Join-Path $BuildDir 'av2mux'
    Fresh $aSrc
    Push-Location $Av2Tools
    cmd /c "git archive ffbcb39 | tar -x -C `"$($aSrc.Replace('\', '/'))`""; Run 'git archive of av2-tools'
    Pop-Location
    Push-Location $aSrc
    foreach ($p in 'av2-tools-celv2.patch', 'av2-tools-lr-fix.patch') { git apply (Join-Path $root "third_party\av2-tools\$p"); Run "git apply $p" }
    Pop-Location
    $offline = if ($haveDeps) { @('set(FETCHCONTENT_FULLY_DISCONNECTED ON CACHE BOOL "")',
        "set(FETCHCONTENT_SOURCE_DIR_CLI11 `"$deps/cli11-src`" CACHE PATH `"`")",
        "set(FETCHCONTENT_SOURCE_DIR_SPDLOG `"$deps/spdlog-src`" CACHE PATH `"`")",
        "set(FETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON `"$deps/nlohmann_json-src`" CACHE PATH `"`")") } else { @() }
    InitCache "$BuildDir\av2-init.cmake" $aSrc (@($offline) + 'set(BUILD_TESTS OFF CACHE BOOL "")')
    if (Test-Path $aBld) { Remove-Item -Recurse -Force $aBld }
    cmake -C "$BuildDir\av2-init.cmake" -S $aSrc -B $aBld -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl; Run 'av2-tools configure'
    cmake --build $aBld --target av2_mux --parallel $env:NUMBER_OF_PROCESSORS; Run 'av2_mux build'
    Copy-Item "$aBld\apps\av2_mux\av2_mux.exe" $toolsOut -Force
    # UTF-8 argv for paths outside the code page, as the CelV2 GUI ships it.
    & powershell -NoProfile -ExecutionPolicy Bypass -File "$cSrc\gui\utf8-manifest.ps1" -Exe (Join-Path $toolsOut 'av2_mux.exe'); Run 'utf8-manifest'
}

if ($Encoder) {
    # The default redist version's x64 CRT folder of this Visual Studio, as CelV2's gui\package.ps1 picks it.
    $verFile = "$vs\VC\Auxiliary\Build\Microsoft.VCRedistVersion.default.txt"
    if (-not (Test-Path -LiteralPath $verFile)) { Fail "missing $verFile (the C++ redist component)" }
    $redist = "$vs\VC\Redist\MSVC\$((Get-Content -LiteralPath $verFile -TotalCount 1).Trim())\x64"
    $crtDir = Get-ChildItem -LiteralPath $redist -Directory -Filter 'Microsoft.VC*.CRT' -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty FullName
    if (-not $crtDir) { Fail "no Microsoft.VC*.CRT folder in $redist" }
    Copy-Item -LiteralPath $Encoder (Join-Path $toolsOut 'celv2enc.exe') -Force
    foreach ($n in $crtDlls) { Copy-Item -LiteralPath (Join-Path $crtDir $n) $toolsOut -Force }
    # Only the file name of the source: this text ships in the zip, a full path would carry the builder's folder.
    Set-Content -Encoding ascii (Join-Path $toolsOut 'celv2enc.version.txt') "celv2 $EncoderRev", "md5 $encMd5", "from $(Split-Path -Leaf $Encoder)"
    Write-Host "build_aviutl2_plugin: celv2enc $encMd5 and $($crtDlls -join ', ') from $crtDir"
}

# The plugin, its tests and the stand-in host. No /Zi or /DEBUG: a PDB path would carry the builder's folder.
$obj = Join-Path $bin 'obj'
New-Item -ItemType Directory -Force $obj | Out-Null
$env:CL = $null
$flags = '/nologo', '/c', '/O2', '/MT', '/EHsc', '/std:c++17', '/utf-8', '/W4', '/DUNICODE', '/D_UNICODE', '/DNOMINMAX', '/D_CRT_SECURE_NO_WARNINGS',
    "/I$root\third_party\aviutl2_sdk", "/d1trimfile:$root\"
$srcs = @(Get-ChildItem (Join-Path $root 'src') -Filter *.cpp | ForEach-Object { $_.FullName })
& cl @flags "/Fo$obj\" @srcs (Join-Path $root 'tests\tests.cpp') (Join-Path $root 'tests\host.cpp'); Run 'cl'
# CELV2_TEST_INI (settings.cpp reads CELV2_AVIUTL2_INI): only in tests.exe and celv2_test.auo2 (for host.exe), never celv2.auo2.
& cl @flags /DCELV2_TEST_INI "/Fo$obj\settings_test.obj" (Join-Path $root 'src\settings.cpp'); Run 'cl settings_test'
& rc /nologo /c65001 "/fo$obj\plugin.res" (Join-Path $root 'src\plugin.rc'); Run 'rc'
$link = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\link.exe'  # Git's usr\bin has its own link
$libs = 'user32.lib', 'gdi32.lib', 'comctl32.lib', 'shell32.lib', 'ole32.lib', 'comdlg32.lib', 'mfplat.lib', 'mfreadwrite.lib', 'mfuuid.lib'
$objs = @($srcs | ForEach-Object { Join-Path $obj ([IO.Path]::GetFileNameWithoutExtension($_) + '.obj') }) + "$obj\plugin.res"
$testObjs = @($objs | ForEach-Object { $_ -replace '\\settings\.obj$', '\settings_test.obj' })
& $link /nologo /DLL "/OUT:$bin\celv2.auo2" "/IMPLIB:$obj\celv2.lib" @objs @libs; Run 'link celv2.auo2'
& $link /nologo /DLL "/OUT:$bin\celv2_test.auo2" "/IMPLIB:$obj\celv2_test.lib" @testObjs @libs; Run 'link celv2_test.auo2'
& $link /nologo "/OUT:$bin\tests.exe" @testObjs "$obj\tests.obj" @libs; Run 'link tests.exe'
& $link /nologo "/OUT:$bin\host.exe" "$obj\host.obj" user32.lib; Run 'link host.exe'
if ([IO.File]::ReadAllText("$bin\celv2.auo2", [Text.Encoding]::Unicode).Contains('CELV2_AVIUTL2_INI')) { Fail 'celv2.auo2 reads CELV2_AVIUTL2_INI' }
Write-Host "build_aviutl2_plugin: $bin\celv2.auo2"

if ($Test) {
    # tests.exe <celv2 source root, for its option list> <tools folder>. Without a -Tools run, the celv2 work tree
    # (read only); without either, TestOptionNamesExist prints SKIP.
    $cSrc = Join-Path $BuildDir 'celv2src'
    if (-not (Test-Path "$cSrc\src\main.cpp")) { $cSrc = if ($Celv2Src) { $Celv2Src } else { Join-Path $BuildDir 'no-celv2-source' } }
    & (Join-Path $bin 'tests.exe') $cSrc $toolsOut; Run 'tests'
}

if ($Package) {
    foreach ($f in 'celv2enc.exe', 'av2_mux.exe') { if (-not (Test-Path (Join-Path $toolsOut $f))) { Fail "missing $toolsOut\$f (run with -Encoder or -Tools)" } }
    $stage = Join-Path $root 'dist\stage'
    Fresh $stage
    New-Item -ItemType Directory "$stage\celv2" | Out-Null
    Copy-Item "$bin\celv2.auo2" $stage
    Copy-Item "$toolsOut\celv2enc.exe", "$toolsOut\celv2enc.version.txt", "$toolsOut\av2_mux.exe" "$stage\celv2"
    # A /MD celv2enc (from -Encoder) has its runtime DLLs beside it; a /MT one (from -Tools) has none.
    foreach ($n in $crtDlls) { if (Test-Path (Join-Path $toolsOut $n)) { Copy-Item (Join-Path $toolsOut $n) "$stage\celv2" } }
    Copy-Item "$root\README_ja.txt", "$root\LICENSE" $stage
    Copy-Item -Recurse "$root\third_party" "$stage\third_party"
    Remove-Item "$stage\third_party\aviutl2_sdk\*.h", "$stage\third_party\aviutl2_sdk\README.txt" -ErrorAction SilentlyContinue
    # A build path in a binary (__FILE__, a PDB path) would publish the builder's user name.
    foreach ($f in Get-ChildItem -Recurse -File $stage -Include *.exe, *.dll, *.auo2) {
        $b = [IO.File]::ReadAllBytes($f.FullName)
        $s = ([Text.Encoding]::ASCII.GetString($b) + [Text.Encoding]::Unicode.GetString($b)).ToLowerInvariant()
        if ($s.Contains(':\users\') -or $s.Contains(':/users/')) { Fail "$($f.Name) holds a path under C:\Users" }
    }
    $zip = Join-Path $root ("dist\CelV2-AviUtl2-{0}.zip" -f (Get-Date -Format 'yyyyMMdd'))
    if (Test-Path $zip) { Remove-Item -Force $zip }
    # ZipFile.CreateFromDirectory in .NET Framework 4.x writes backslash separators; build entries by hand with '/'.
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $za = [System.IO.Compression.ZipFile]::Open($zip, 'Create')
    try {
        foreach ($f in Get-ChildItem -Recurse -File $stage) {
            $rel = $f.FullName.Substring($stage.Length + 1).Replace('\', '/')
            [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($za, $f.FullName, $rel)
        }
    } finally { $za.Dispose() }
    Write-Host "build_aviutl2_plugin: $zip"
}
