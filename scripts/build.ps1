# Configures (Ninja + llvm-mingw clang), builds and tests obs-mpv.
# Usage: powershell -ExecutionPolicy Bypass -File scripts\build.ps1 [-Clean] [-Config RelWithDebInfo] [-NoTests]
param(
    [switch]$Clean,
    [string]$Config = "RelWithDebInfo",
    [switch]$NoTests
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Root "build"
$Tools = Join-Path $Root ".tools"
$cmake = Join-Path $Tools "Scripts\cmake.exe"
$ctest = Join-Path $Tools "Scripts\ctest.exe"
$llvmBin = Join-Path $Tools "llvm-mingw\bin"
$clang = Join-Path $llvmBin "x86_64-w64-mingw32-clang.exe"
$windres = Join-Path $llvmBin "x86_64-w64-mingw32-windres.exe"
foreach ($t in @($cmake, $clang)) {
    if (-not (Test-Path $t)) { throw "$t not found; run scripts\setup-deps.ps1 first." }
}

$env:PATH = "$llvmBin;$(Join-Path $Tools 'Scripts');$env:PATH"

if ($Clean -and (Test-Path $Build)) { Remove-Item -Recurse -Force $Build }

$testFlag = "ON"
if ($NoTests) { $testFlag = "OFF" }

# CMake wants forward slashes in cached paths (backslashes are read as escapes).
$clangFwd = $clang.Replace('\', '/')
$windresFwd = $windres.Replace('\', '/')
& $cmake -S $Root -B $Build -G Ninja "-DCMAKE_BUILD_TYPE=$Config" "-DBUILD_TESTING=$testFlag" `
    "-DCMAKE_C_COMPILER=$clangFwd" "-DCMAKE_RC_COMPILER=$windresFwd"
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed (exit $LASTEXITCODE)" }

& $cmake --build $Build
if ($LASTEXITCODE -ne 0) { throw "Build failed (exit $LASTEXITCODE)" }

if (-not $NoTests) {
    & $ctest --test-dir $Build --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Tests failed (exit $LASTEXITCODE)" }
}

Write-Host "Built: $(Join-Path $Build 'obs-mpv.dll')" -ForegroundColor Green
