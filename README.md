# obs-mpv — mpv Media source for OBS Studio

An OBS Studio source that works like the built-in **VLC Video** source but plays
through **libmpv**. Paste a YouTube video or playlist URL (or any file, stream or
URL mpv can open) and it plays inside OBS with no YouTube interface, end screens
or cards — only the video and audio reach your scene.

- Playlist of files and URLs, loop, shuffle
- Same visibility behaviors as the VLC source (stop/restart, pause/unpause, always play)
- OBS media controls (play/pause, restart, stop, next, previous, seek)
- YouTube quality cap (best / 1080p / 720p / 480p), optional hardware decoding
- Any other mpv option through "Additional mpv options"

## Requirements

- Windows 10/11 x64, OBS Studio 30 or newer (built and tested against 32.2.2)
- **yt-dlp** for YouTube and other sites (mpv itself uses it). The plugin looks
  for `yt-dlp.exe` in the path you set in the source properties, then next to
  the plugin DLL, then on `PATH`. `scripts\install.ps1 -WithYtDlp` downloads it
  for you.

## Build

No Visual Studio needed. The toolchain (CMake, Ninja, llvm-mingw clang) and the
dependencies (libobs headers, libmpv, yt-dlp) are fetched into the project
folder (`.tools/` and `deps/`, about 300 MB in total). Requirements on the
machine: Git, Python 3, OBS Studio installed (its `obs.dll` is used to generate
the import library, so the plugin matches your OBS build).

```powershell
powershell -ExecutionPolicy Bypass -File scripts\setup-deps.ps1   # one time
powershell -ExecutionPolicy Bypass -File scripts\build.ps1        # builds build\obs-mpv.dll and runs the unit tests
```

`build\tests\smoke_player.exe <url-or-file> [seconds]` plays something through
the real libmpv pipeline without OBS and prints frame/audio statistics
(run it with `C:\Program Files\obs-studio\bin\64bit` on `PATH`, it needs
`obs.dll`). Useful to check that yt-dlp and a URL work before opening OBS.

## Install

Installs into `C:\ProgramData\obs-studio\plugins\obs-mpv`, the folder OBS 31+
scans for third-party plugins on Windows (OBS no longer loads plugins from
`%APPDATA%\obs-studio\plugins`). OBS normally lets ordinary users write there;
if not, the script asks for administrator rights. Close OBS first.

```powershell
powershell -ExecutionPolicy Bypass -File scripts\install.ps1
```

This copies `obs-mpv.dll`, `libmpv-2.dll`, the locale file and the `yt-dlp.exe`
fetched by `setup-deps.ps1`. Add `-WithYtDlp` to download the newest yt-dlp
instead (YouTube changes often; updating yt-dlp fixes most "URL does not play"
problems). Use `-Uninstall` to remove the plugin again.

## Usage

1. In OBS add a source: **mpv Media**.
2. In **Playlist** click **+** and add files, or paste URLs such as
   `https://www.youtube.com/watch?v=...` or
   `https://www.youtube.com/playlist?list=...`.
3. Done. A playlist URL is expanded into its videos, so **Loop Playlist** and
   **Shuffle Playlist** apply to the whole playlist.

Tips:

- **A/V sync**: if audio seems slightly early or late, use OBS's per-source
  *Sync Offset* (Advanced Audio Properties). The offset is constant.
- **CPU usage**: frames are converted on the CPU, so leave the quality cap at
  1080p unless you have a fast machine. **Hardware decoding** moves the decode
  step to the GPU (`hwdec=auto-copy`).
- **URLs with both `v=` and `list=`** play the whole playlist. To play only that
  video add `ytdl-raw-options=no-playlist=` to *Additional mpv options*.
- **Age-restricted or members-only videos**: add
  `ytdl-raw-options=cookies-from-browser=firefox` (or `chrome`, `edge`) to
  *Additional mpv options*.
- Anything mpv accepts on its command line can go into *Additional mpv options*,
  one per line, e.g. `volume=80`, `speed=1.25`, `aid=2`, `start=30`.

## How it works

- Video: libmpv's software render API renders each frame into a BGRX buffer
  which is handed to OBS as an asynchronous video frame.
- Audio: libmpv has no audio callback, so mpv's `pcm` output writes raw
  48 kHz float stereo into a named pipe that the plugin reads and forwards to
  OBS. mpv paces that audio to the video clock.
- The design and implementation plan live in `docs/superpowers/`.

## Known limitations

- Windows only (the audio pipe and the build scripts are Windows specific).
- CPU rendering: 4K content is heavy. Use the quality cap.
- Audio-only files play, but mpv decodes them ahead of real time; the plugin
  throttles delivery to at most 2 s ahead, so the OBS media controls show a
  position a couple of seconds ahead of what you hear, and "ended" fires early.
- Settings changes restart playback, like the VLC source.

## Logs

Everything the plugin and mpv report is in the OBS log
(`Help → Log Files → View Current Log`) prefixed with `[obs-mpv]`.
