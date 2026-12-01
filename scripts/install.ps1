# Installs the locally built plugin where OBS Studio (31+) looks for third-party
# plugins on Windows:
#   %ProgramData%\obs-studio\plugins\obs-mpv\bin\64bit\obs-mpv.dll
#   %ProgramData%\obs-studio\plugins\obs-mpv\bin\64bit\libmpv-2.dll
#   %ProgramData%\obs-studio\plugins\obs-mpv\bin\64bit\yt-dlp.exe
#   %ProgramData%\obs-studio\plugins\obs-mpv\data\locale\en-US.ini
# The files come from the install tree scripts\build.ps1 produces
# (build_mingw\install\obs-mpv), which has exactly this layout.
# (OBS no longer scans %APPDATA%\obs-studio\plugins on Windows.)
#
# OBS normally grants ordinary users write access to %ProgramData%\obs-studio.
# If that is not the case, the script re-launches itself elevated (UAC prompt).
#
# Usage: powershell -ExecutionPolicy Bypass -File scripts\install.ps1 [-WithYtDlp] [-Uninstall]
param(
    [switch]$WithYtDlp,
    [switch]$Uninstall,
    [string]$PluginDir = (Join-Path $env:ProgramData "obs-studio\plugins\obs-mpv"),
    [switch]$NoElevate
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$Source = Join-Path $Root "build_mingw\install\obs-mpv"

if (Get-Process -Name obs64 -ErrorAction SilentlyContinue) {
    throw "OBS Studio is running. Close it first, then run this script again."
}

function Test-CanWrite([string]$Dir) {
    try {
        $parent = $Dir
        while ($parent -and -not (Test-Path $parent)) { $parent = Split-Path -Parent $parent }
        if (-not $parent) { return $false }
        $probe = Join-Path $parent ("." + [System.IO.Path]::GetRandomFileName())
        New-Item -ItemType Directory -Path $probe -ErrorAction Stop | Out-Null
        Remove-Item -Recurse -Force $probe
        return $true
    } catch { return $false }
}

if (-not (Test-CanWrite $PluginDir)) {
    if ($NoElevate) { throw "No write access to $PluginDir. Run this script as administrator." }
    Write-Host "No write access to $PluginDir; requesting administrator rights ..." -ForegroundColor Yellow
    $args = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "`"$PSCommandPath`"", "-NoElevate", "-PluginDir", "`"$PluginDir`"")
    if ($WithYtDlp) { $args += "-WithYtDlp" }
    if ($Uninstall) { $args += "-Uninstall" }
    $p = Start-Process -FilePath "powershell.exe" -ArgumentList $args -Verb RunAs -Wait -PassThru
    exit $p.ExitCode
}

# Clean up the pre-31 per-user location, which OBS ignores now.
$legacy = Join-Path $env:APPDATA "obs-studio\plugins\obs-mpv"
if (Test-Path $legacy) {
    Remove-Item -Recurse -Force $legacy
    Write-Host "Removed stale copy at $legacy (OBS does not load plugins from there)"
}

if ($Uninstall) {
    if (Test-Path $PluginDir) { Remove-Item -Recurse -Force $PluginDir }
    Write-Host "Removed $PluginDir"
    exit 0
}

foreach ($f in @("bin\64bit\obs-mpv.dll", "bin\64bit\libmpv-2.dll", "bin\64bit\yt-dlp.exe", "data\locale\en-US.ini")) {
    if (-not (Test-Path (Join-Path $Source $f))) { throw "$Source\$f not found. Run scripts\build.ps1 first." }
}

New-Item -ItemType Directory -Force $PluginDir | Out-Null
Copy-Item -Path (Join-Path $Source "*") -Destination $PluginDir -Recurse -Force
Write-Host "Installed plugin to $PluginDir"

if ($WithYtDlp) {
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $target = Join-Path $PluginDir "bin\64bit\yt-dlp.exe"
    Write-Host "Downloading latest yt-dlp.exe ..."
    Invoke-WebRequest -Uri "https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe" -OutFile $target -UseBasicParsing
    Write-Host "Installed $target"
}
Write-Host "Start OBS and add an 'mpv Media' source."
