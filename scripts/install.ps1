# Installs the built plugin into the per-user OBS plugin folder (no admin needed):
#   %APPDATA%\obs-studio\plugins\obs-mpv\bin\64bit\obs-mpv.dll
#   %APPDATA%\obs-studio\plugins\obs-mpv\bin\64bit\libmpv-2.dll
#   %APPDATA%\obs-studio\plugins\obs-mpv\data\locale\en-US.ini
# With -WithYtDlp it also downloads the latest yt-dlp.exe next to the plugin,
# which the plugin finds automatically (needed for YouTube URLs).
#
# Usage: powershell -ExecutionPolicy Bypass -File scripts\install.ps1 [-WithYtDlp] [-Uninstall]
param(
    [switch]$WithYtDlp,
    [switch]$Uninstall,
    [string]$PluginDir = (Join-Path $env:APPDATA "obs-studio\plugins\obs-mpv")
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot

if (Get-Process -Name obs64 -ErrorAction SilentlyContinue) {
    throw "OBS Studio is running. Close it first, then run this script again."
}

if ($Uninstall) {
    if (Test-Path $PluginDir) { Remove-Item -Recurse -Force $PluginDir }
    Write-Host "Removed $PluginDir"
    exit 0
}

$dll = Join-Path $Root "build\obs-mpv.dll"
$mpv = Join-Path $Root "deps\libmpv\libmpv-2.dll"
$locale = Join-Path $Root "data\locale\en-US.ini"
foreach ($f in @($dll, $mpv, $locale)) {
    if (-not (Test-Path $f)) { throw "$f not found. Run scripts\setup-deps.ps1 and scripts\build.ps1 first." }
}

$bin = Join-Path $PluginDir "bin\64bit"
$data = Join-Path $PluginDir "data\locale"
New-Item -ItemType Directory -Force $bin | Out-Null
New-Item -ItemType Directory -Force $data | Out-Null

Copy-Item $dll (Join-Path $bin "obs-mpv.dll") -Force
Copy-Item $mpv (Join-Path $bin "libmpv-2.dll") -Force
Copy-Item $locale (Join-Path $data "en-US.ini") -Force
Write-Host "Installed plugin to $PluginDir"

$target = Join-Path $bin "yt-dlp.exe"
$bundled = Join-Path $Root "deps\yt-dlp\yt-dlp.exe"
if ($WithYtDlp) {
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Write-Host "Downloading latest yt-dlp.exe ..."
    Invoke-WebRequest -Uri "https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe" -OutFile $target -UseBasicParsing
    Write-Host "Installed $target"
} elseif ((Test-Path $bundled) -and -not (Test-Path $target)) {
    Copy-Item $bundled $target -Force
    Write-Host "Installed $target (from deps\yt-dlp, fetched by setup-deps.ps1)"
}

$ytdlp = Join-Path $bin "yt-dlp.exe"
if (-not (Test-Path $ytdlp) -and -not (Get-Command yt-dlp.exe -ErrorAction SilentlyContinue)) {
    Write-Host "Note: yt-dlp.exe was not found next to the plugin or on PATH; YouTube URLs need it." -ForegroundColor Yellow
    Write-Host "      Re-run with -WithYtDlp, or set the path in the source properties." -ForegroundColor Yellow
}
Write-Host "Start OBS and add an 'mpv Media' source."
