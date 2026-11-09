# Prepares everything needed to build obs-mpv on Windows. No Visual Studio
# required: the toolchain is llvm-mingw (clang), downloaded into .tools.
#
#   .tools/Scripts/    Python venv with cmake and ninja
#   .tools/7zr.exe     standalone 7-Zip extractor (for the libmpv archive)
#   .tools/llvm-mingw/ clang/lld toolchain targeting x86_64 Windows (UCRT)
#   deps/obs-studio/   libobs headers (sparse clone at the installed OBS version)
#   deps/include/      generated obsconfig.h
#   deps/lib/          obs.lib (import library made from the installed obs.dll), mpv.lib
#   deps/libmpv/       libmpv headers + libmpv-2.dll (shinchiro build)
#
# Usage: powershell -ExecutionPolicy Bypass -File scripts\setup-deps.ps1 [-ObsDir "C:\Program Files\obs-studio"] [-ObsVersion 32.2.2]
param(
    [string]$ObsDir = "C:\Program Files\obs-studio",
    [string]$ObsVersion = "",
    [string]$MpvAssetUrl = "",
    [string]$LlvmMingwUrl = ""
)

$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$Root = Split-Path -Parent $PSScriptRoot
$Deps = Join-Path $Root "deps"
$Tools = Join-Path $Root ".tools"
$LibDir = Join-Path $Deps "lib"
$IncDir = Join-Path $Deps "include"
$DlDir = Join-Path $Deps "dl"
foreach ($d in @($Deps, $LibDir, $IncDir, $DlDir, $Tools)) { New-Item -ItemType Directory -Force $d | Out-Null }
$Headers = @{ "User-Agent" = "obs-mpv-setup" }

function Step($msg) { Write-Host "==> $msg" -ForegroundColor Cyan }

function Get-LatestAsset([string]$Repo, [string]$Pattern) {
    $rel = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/releases/latest" -Headers $Headers
    $asset = $rel.assets | Where-Object { $_.name -match $Pattern } | Select-Object -First 1
    if (-not $asset) { throw "No asset matching $Pattern in latest release of $Repo ($($rel.tag_name))" }
    return $asset.browser_download_url
}

function Download([string]$Url) {
    $file = Join-Path $DlDir (Split-Path -Leaf $Url)
    if (-not (Test-Path $file)) {
        Write-Host "    downloading $Url"
        Invoke-WebRequest -Uri $Url -OutFile $file -UseBasicParsing -Headers $Headers
    }
    return $file
}

# ---------------------------------------------------------------- Python tools
Step "Python venv with cmake and ninja"
$venvPy = Join-Path $Tools "Scripts\python.exe"
if (-not (Test-Path $venvPy)) {
    python -m venv $Tools
    if ($LASTEXITCODE -ne 0) { throw "python -m venv failed (is Python 3 on PATH?)" }
}
if (-not (Test-Path (Join-Path $Tools "Scripts\cmake.exe")) -or -not (Test-Path (Join-Path $Tools "Scripts\ninja.exe"))) {
    & $venvPy -m pip install --quiet --disable-pip-version-check cmake ninja
    if ($LASTEXITCODE -ne 0) { throw "pip install failed" }
}
Write-Host "    $(& (Join-Path $Tools 'Scripts\cmake.exe') --version | Select-Object -First 1)"

# ---------------------------------------------------------------- llvm-mingw toolchain
Step "llvm-mingw toolchain"
$llvmDir = Join-Path $Tools "llvm-mingw"
$clang = Join-Path $llvmDir "bin\x86_64-w64-mingw32-clang.exe"
if (-not (Test-Path $clang)) {
    if (-not $LlvmMingwUrl) { $LlvmMingwUrl = Get-LatestAsset "mstorsjo/llvm-mingw" '^llvm-mingw-\d{8}-ucrt-x86_64\.zip$' }
    $zip = Download $LlvmMingwUrl
    Write-Host "    extracting $(Split-Path -Leaf $zip)"
    $tmp = Join-Path $Tools "llvm-mingw-extract"
    if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
    Expand-Archive -Path $zip -DestinationPath $tmp -Force
    $inner = Get-ChildItem -Directory $tmp | Select-Object -First 1
    if (Test-Path $llvmDir) { Remove-Item -Recurse -Force $llvmDir }
    Move-Item $inner.FullName $llvmDir
    Remove-Item -Recurse -Force $tmp
}
$readobj = Join-Path $llvmDir "bin\llvm-readobj.exe"
$dlltool = Join-Path $llvmDir "bin\llvm-dlltool.exe"
Write-Host "    $(& $clang --version | Select-Object -First 1)"

function New-ImportLib([string]$DllPath, [string]$OutLib) {
    $dllName = Split-Path -Leaf $DllPath
    $def = [System.IO.Path]::ChangeExtension($OutLib, ".def")
    $lines = & $readobj --coff-exports $DllPath
    $names = @()
    foreach ($l in $lines) {
        if ($l -match '^\s*Name:\s+(\S+)') { $names += $Matches[1] }
    }
    if ($names.Count -eq 0) { throw "No exports found in $DllPath" }
    Set-Content -Path $def -Value (@("LIBRARY $dllName", "EXPORTS") + $names) -Encoding Ascii
    & $dlltool -m i386:x86-64 -D $dllName -d $def -l $OutLib
    if ($LASTEXITCODE -ne 0) { throw "llvm-dlltool failed for $DllPath" }
    Write-Host "    $OutLib ($($names.Count) exports)"
}

# ---------------------------------------------------------------- OBS version + headers
Step "OBS headers"
$obsDll = Join-Path $ObsDir "bin\64bit\obs.dll"
if (-not (Test-Path $obsDll)) { throw "obs.dll not found under $ObsDir; pass -ObsDir." }
if (-not $ObsVersion) {
    $ObsVersion = (Get-Item $obsDll).VersionInfo.FileVersion.Trim()
    if ($ObsVersion -match '^(\d+)\.(\d+)\.(\d+)') { $ObsVersion = "$($Matches[1]).$($Matches[2]).$($Matches[3])" }
}
Write-Host "    OBS $ObsVersion"
$obsSrc = Join-Path $Deps "obs-studio"
if (-not (Test-Path (Join-Path $obsSrc "libobs\obs.h"))) {
    if (Test-Path $obsSrc) { Remove-Item -Recurse -Force $obsSrc }
    git -c advice.detachedHead=false clone --quiet --depth 1 --filter=blob:none --sparse --branch $ObsVersion https://github.com/obsproject/obs-studio.git $obsSrc
    if ($LASTEXITCODE -ne 0) { throw "git clone of obs-studio $ObsVersion failed" }
    git -C $obsSrc sparse-checkout set libobs
    if ($LASTEXITCODE -ne 0) { throw "git sparse-checkout failed" }
}
Write-Host "    $obsSrc"

# obsconfig.h from obsconfig.h.in
$parts = $ObsVersion.Split('.')
$major = [int]$parts[0]; $minor = [int]$parts[1]; $patch = [int]$parts[2]
$subst = @{
    "OBS_VERSION" = $ObsVersion; "OBS_VERSION_CANONICAL" = $ObsVersion
    "OBS_RELEASE_CANDIDATE" = "0"; "OBS_BETA" = "0"
    "OBS_RELEASE_CANDIDATE_MAJOR" = "0"; "OBS_RELEASE_CANDIDATE_MINOR" = "0"; "OBS_RELEASE_CANDIDATE_PATCH" = "0"
    "OBS_BETA_MAJOR" = "0"; "OBS_BETA_MINOR" = "0"; "OBS_BETA_PATCH" = "0"
    "LIBOBS_API_MAJOR_VER" = "$major"; "LIBOBS_API_MINOR_VER" = "$minor"; "LIBOBS_API_PATCH_VER" = "$patch"
    "OBS_DATA_PATH" = "../../data"; "OBS_INSTALL_PREFIX" = ""; "OBS_RELATIVE_PREFIX" = "../../"
    "OBS_PLUGIN_DESTINATION" = "obs-plugins/64bit"; "OBS_PLUGIN_PATH" = "../../obs-plugins/64bit"
    "OBS_SCRIPT_PLUGIN_PATH" = "../../data/obs-scripting/64bit"; "OBS_QT_VERSION" = "6"
    "OBS_INSTALL_DATA_PATH" = "../../data"; "OBS_UNIX_STRUCTURE" = "0"
}
$in = Join-Path $obsSrc "libobs\obsconfig.h.in"
$outCfg = Join-Path $IncDir "obsconfig.h"
$outLines = @("/* generated by scripts/setup-deps.ps1 from obsconfig.h.in for OBS $ObsVersion */")
foreach ($line in (Get-Content $in)) {
    if ($line -match '^\s*#cmakedefine01\s+(\w+)') { $outLines += "#define $($Matches[1]) 0"; continue }
    if ($line -match '^\s*#cmakedefine\s+(\w+)') {
        $k = $Matches[1]
        if ($subst.ContainsKey($k)) { $outLines += "#define $k `"$($subst[$k])`"" } else { $outLines += "/* #undef $k */" }
        continue
    }
    $line = [regex]::Replace($line, '@(\w+)@', {
            param($m)
            $k = $m.Groups[1].Value
            if ($subst.ContainsKey($k)) { $subst[$k] } else { "" }
        })
    $outLines += $line
}
# obs-config.h composes OBS_INSTALL_DATA_PATH from these two; make sure both exist.
if (-not ($outLines -match '^#define OBS_INSTALL_PREFIX ')) { $outLines += "#define OBS_INSTALL_PREFIX `"`"" }
if (-not ($outLines -match '^#define OBS_DATA_PATH ')) { $outLines += "#define OBS_DATA_PATH `"../../data`"" }
Set-Content -Path $outCfg -Value $outLines -Encoding Ascii
Write-Host "    $outCfg"

# ---------------------------------------------------------------- OBS import lib
Step "Import library from the installed OBS"
New-ImportLib $obsDll (Join-Path $LibDir "obs.lib")

# ---------------------------------------------------------------- libmpv
Step "libmpv (shinchiro mpv-winbuild-cmake)"
$mpvDir = Join-Path $Deps "libmpv"
if (-not (Test-Path (Join-Path $mpvDir "libmpv-2.dll"))) {
    if (-not $MpvAssetUrl) { $MpvAssetUrl = Get-LatestAsset "shinchiro/mpv-winbuild-cmake" '^mpv-dev-x86_64-\d{8}-git-[0-9a-f]+\.7z$' }
    $archive = Download $MpvAssetUrl
    # The shinchiro archives use BCJ2, which needs real 7-Zip: standalone 7zr.exe from 7-zip.org.
    $sevenZr = Join-Path $Tools "7zr.exe"
    if (-not (Test-Path $sevenZr)) {
        Write-Host "    downloading https://www.7-zip.org/a/7zr.exe"
        Invoke-WebRequest -Uri "https://www.7-zip.org/a/7zr.exe" -OutFile $sevenZr -UseBasicParsing
    }
    Write-Host "    extracting $(Split-Path -Leaf $archive)"
    if (Test-Path $mpvDir) { Remove-Item -Recurse -Force $mpvDir }
    New-Item -ItemType Directory -Force $mpvDir | Out-Null
    & $sevenZr x -y "-o$mpvDir" $archive | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "7zr extraction failed" }
}
$mpvDll = Join-Path $mpvDir "libmpv-2.dll"
if (-not (Test-Path $mpvDll)) { throw "libmpv-2.dll missing after extraction; check $mpvDir" }
if (-not (Test-Path (Join-Path $mpvDir "include\mpv\render.h"))) { throw "libmpv headers missing under $mpvDir\include" }
New-ImportLib $mpvDll (Join-Path $LibDir "mpv.lib")

# ---------------------------------------------------------------- yt-dlp (runtime dependency for YouTube)
Step "yt-dlp"
$ytdlpDir = Join-Path $Deps "yt-dlp"
$ytdlp = Join-Path $ytdlpDir "yt-dlp.exe"
if (-not (Test-Path $ytdlp)) {
    New-Item -ItemType Directory -Force $ytdlpDir | Out-Null
    Write-Host "    downloading https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe"
    Invoke-WebRequest -Uri "https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe" -OutFile $ytdlp -UseBasicParsing -Headers $Headers
}
Write-Host "    $ytdlp"

Step "Done"
Write-Host "Next: powershell -ExecutionPolicy Bypass -File scripts\build.ps1"
