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

- OBS Studio **31 or newer**.
- Windows 10/11 x64, macOS 12 or newer (Apple Silicon or Intel), or Ubuntu 24.04
  x86_64 with OBS from the [obsproject PPA](https://launchpad.net/~obsproject/+archive/ubuntu/obs-studio).
- **yt-dlp** for YouTube and other sites (mpv itself uses it). The Windows
  package includes it; on macOS and Linux install it as shown below.

## Install

Download the package for your system from the
[latest release](https://github.com/jbimbl1/mpv-source-obs-plugin/releases/latest).

### Windows

1. Close OBS.
2. Download `obs-mpv-<version>-windows-x64.zip`.
3. Extract it into `C:\ProgramData\obs-studio\plugins\` so that this file exists:
   `C:\ProgramData\obs-studio\plugins\obs-mpv\bin\64bit\obs-mpv.dll`
   (the zip already contains the `obs-mpv` folder).
4. Start OBS and add an **mpv Media** source.

The zip contains libmpv, yt-dlp and the Vulkan loader (`vulkan-1.dll`) that
libmpv needs, so nothing else has to be installed.

### macOS

1. Install mpv and yt-dlp with [Homebrew](https://brew.sh):
   ```sh
   brew install mpv yt-dlp
   ```
2. Download `obs-mpv-<version>-macos-universal.pkg`.
3. The package is not signed with an Apple developer certificate, so macOS
   blocks it at first. On macOS 15 (Sequoia) and later: double-click the `.pkg`,
   dismiss the warning, open **System Settings > Privacy & Security**, scroll
   down and click **Open Anyway**, then confirm. On macOS 12 to 14: right-click
   the `.pkg`, choose **Open**, then **Open** again. Either way it installs
   `obs-mpv.plugin` into `~/Library/Application Support/obs-studio/plugins`.
   Terminal alternative that skips the dialogs:
   `installer -pkg obs-mpv-<version>-macos-universal.pkg -target CurrentUserHomeDirectory`
4. Start OBS and add an **mpv Media** source.

The plugin loads libmpv from Homebrew at runtime (`/opt/homebrew/lib` or
`/usr/local/lib`). If you installed mpv somewhere else, set the environment
variable `OBS_MPV_LIBMPV` to the full path of `libmpv.2.dylib` before starting OBS.

### Linux (Ubuntu 24.04)

```sh
sudo add-apt-repository ppa:obsproject/obs-studio
sudo apt update
sudo apt install obs-studio libmpv2 yt-dlp
sudo apt install ./obs-mpv-<version>-x86_64-linux-gnu.deb
```

Then start OBS and add an **mpv Media** source. Other distributions: build from
source (see below) against your distribution's libobs development package.
The Flatpak and Snap builds of OBS cannot load this plugin.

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

## Updating yt-dlp

YouTube changes often; updating yt-dlp fixes most "URL does not play" problems.

- **Windows**: download the newest `yt-dlp.exe` from
  [yt-dlp releases](https://github.com/yt-dlp/yt-dlp/releases/latest) and replace
  `C:\ProgramData\obs-studio\plugins\obs-mpv\bin\64bit\yt-dlp.exe`, or point the
  source's **yt-dlp executable** setting at a newer copy.
- **macOS**: `brew upgrade yt-dlp`
- **Linux**: your package manager, or `pipx upgrade yt-dlp` if installed that way.

## Building

The build uses the [OBS plugin template](https://github.com/obsproject/obs-plugintemplate):
CMake presets download the OBS sources and prebuilt dependencies, build libobs
and then the plugin. Requirements are the template's: Visual Studio 2022 on
Windows, Xcode 16 on macOS, `cmake ninja-build pkg-config build-essential` and
the obsproject PPA's `obs-studio` on Ubuntu 24.04.

```sh
cmake --preset windows-x64      # or: macos, ubuntu-x86_64
cmake --build --preset windows-x64
```

On Windows the configure step also downloads the pinned libmpv and yt-dlp from
`buildspec.json` into `.deps/`, checked against their SHA-256.

### Windows without Visual Studio

A developer path for Windows machines with no usable MSVC. It fetches CMake,
Ninja and the llvm-mingw clang toolchain into `.tools/` and takes libobs headers
and an import library from the OBS you have installed. Requirements: Git,
Python 3, OBS Studio installed.

```powershell
powershell -ExecutionPolicy Bypass -File scripts\setup-deps.ps1   # one time
powershell -ExecutionPolicy Bypass -File scripts\build.ps1        # build, unit tests, install tree in build_mingw\install
powershell -ExecutionPolicy Bypass -File scripts\install.ps1      # copy into C:\ProgramData\obs-studio\plugins (close OBS first)
```

`build_mingw\tests\smoke_player.exe <url-or-file> [seconds]` plays something
through the real libmpv pipeline without OBS and prints frame/audio statistics
(run it with `C:\Program Files\obs-studio\bin\64bit` on `PATH`, it needs
`obs.dll`). Useful to check that yt-dlp and a URL work before opening OBS.

### Releases

Pushing a version tag (`0.1.0`) builds all three packages on GitHub Actions and
creates a draft release. The Windows binaries that get bundled are mirrored into
a `deps-<date>` release of this repository by the manual **Mirror dependencies**
workflow, because the upstream daily builds are pruned after a few weeks.

## How it works

- libmpv is loaded at runtime through a small function table. Windows ships
  `libmpv-2.dll` from
  [shinchiro/mpv-winbuild-cmake](https://github.com/shinchiro/mpv-winbuild-cmake)
  release `20261111` (the source for that build is at that tag), together
  with the Vulkan loader from the LunarG runtime `1.4.363.0` (Apache-2.0,
  license file next to the DLL); macOS and Linux use the mpv installed on the
  system.
- Video: libmpv's software render API renders each frame into a BGRX buffer
  which is handed to OBS as an asynchronous video frame.
- Audio: libmpv has no audio callback, so mpv's `pcm` output writes raw
  48 kHz float stereo into a named pipe (Windows) or a FIFO (macOS, Linux)
  that the plugin reads and forwards to OBS. mpv paces that audio to the
  video clock.
- The design and implementation plans live in `docs/superpowers/`.

## Known limitations

- CPU rendering: 4K content is heavy. Use the quality cap.
- Audio-only files play, but mpv decodes them ahead of real time; the plugin
  throttles delivery to at most 2 s ahead, so the OBS media controls show a
  position a couple of seconds ahead of what you hear, and "ended" fires early.
- Settings changes restart playback, like the VLC source.
- The macOS and Linux builds compile and pass the unit tests in CI but have not
  yet been run inside OBS. Reports welcome.
- The macOS package is unsigned (see Install). Linux packages are x86_64 only.
  Flatpak and Snap OBS are not supported.

## Logs

Everything the plugin and mpv report is in the OBS log
(`Help → Log Files → View Current Log`) prefixed with `[obs-mpv]`.

## License

GPL-2.0-or-later, see `LICENSE`. The mpv client headers in `include/mpv` are
ISC licensed (see `include/mpv/LICENSE-ISC.txt`).

The Windows package bundles third-party binaries: libmpv (GPL-3.0, built by
shinchiro/mpv-winbuild-cmake), yt-dlp (Unlicense) and the LunarG Vulkan loader
(Apache-2.0). `licenses/THIRD-PARTY-LICENSES.txt` lists them with their
licenses and the location of the libmpv corresponding source; that file, the
GPL-3 text and this plugin's `LICENSE` are installed next to the DLLs. The
"Mirror dependencies" workflow keeps a copy of the libmpv source archives in
the `deps-<date>` release alongside the binaries.
