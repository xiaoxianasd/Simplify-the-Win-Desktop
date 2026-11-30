param(
    [switch]$Clean,
    [switch]$RunSelfTest
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$buildDir = Join-Path $root 'build'

if ($Clean) {
    if (Test-Path $buildDir) {
        Remove-Item -Recurse -Force $buildDir
        Write-Host "Cleaned $buildDir"
    }
    exit 0
}

function Resolve-Tool([string]$name, [string[]]$fallbacks) {
    $cmd = Get-Command $name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($candidate in $fallbacks) {
        if (Test-Path $candidate) { return $candidate }
    }
    throw "Required tool '$name' was not found on PATH or fallback locations."
}

$mingwFallbacks = @('F:\vs 2022\MinGW\mingw64\bin')
$gxx = Resolve-Tool 'g++' ($mingwFallbacks | ForEach-Object { Join-Path $_ 'g++.exe' })
$windres = Resolve-Tool 'windres' ($mingwFallbacks | ForEach-Object { Join-Path $_ 'windres.exe' })

# Ensure the compiler's bin directory is on PATH so cc1plus/as/ld resolve cleanly.
$toolBin = Split-Path -Parent $gxx
if ($env:PATH -notlike "*$toolBin*") {
    $env:PATH = "$toolBin;$env:PATH"
}

New-Item -ItemType Directory -Force -Path $buildDir | Out-Null

$cxxFlags = @(
    '-std=c++17',
    '-DUNICODE',
    '-D_UNICODE',
    '-D_WIN32_WINNT=0x0A00',
    '-DWINVER=0x0A00',
    '-DNTDDI_VERSION=0x0A000000',
    '-Os',
    '-Wall',
    '-Wextra',
    '-ffunction-sections',
    '-fdata-sections'
)

$sources = @(
    'src\main.cpp',
    'src\win_compat.cpp',
    'src\desktop_store.cpp',
    'src\renderer.cpp',
    'src\app_controller.cpp'
)

$objects = @()
foreach ($src in $sources) {
    $srcPath = Join-Path $root $src
    $objName = [System.IO.Path]::GetFileNameWithoutExtension($src) + '.o'
    $objPath = Join-Path $buildDir $objName
    Write-Host "[CXX] $src"
    & $gxx @cxxFlags -c $srcPath -o $objPath
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed for $src" }
    $objects += $objPath
}

$rcPath = 'resources\resource.rc'
$resObj = Join-Path $buildDir 'resource.o'
Write-Host "[RC]  resources\resource.rc"
Push-Location $root
try {
    & $windres --preprocessor="gcc -E -xc -DRC_INVOKED" -I resources -i $rcPath -o $resObj
    if ($LASTEXITCODE -ne 0) { throw "Resource compilation failed" }
} finally {
    Pop-Location
}
$objects += $resObj

$outExe = Join-Path $buildDir 'DeskDrawer.exe'
$ldFlags = @(
    '-municode',
    '-mwindows',
    '-s',
    '-Wl,--gc-sections',
    '-static-libgcc',
    '-static-libstdc++',
    '-Wl,-Bstatic',
    '-lwinpthread',
    '-Wl,-Bdynamic',
    '-lgdiplus',
    '-ldwmapi',
    '-lshell32',
    '-lole32',
    '-lshlwapi',
    '-lcomctl32',
    '-lcomdlg32',
    '-lpsapi',
    '-luuid',
    '-lgdi32',
    '-luser32',
    '-ladvapi32',
    '-lwinmm'
)

Write-Host "[LD]  $outExe"
& $gxx -o $outExe @objects @ldFlags
if ($LASTEXITCODE -ne 0) { throw "Linking failed" }

$info = Get-Item $outExe
$kb = [Math]::Round($info.Length / 1KB, 1)
Write-Host "Build succeeded: $outExe ($kb KB)"

if ($RunSelfTest) {
    Write-Host "Running self-test..."
    & $outExe --self-test
    if ($LASTEXITCODE -ne 0) { throw "Self-test exited with code $LASTEXITCODE" }
}
