# obs-mpv: an mpv-backed media source for OBS Studio

Date: 2026-11-09
Status: implemented. Platform scope and packaging superseded by
`2026-12-01-cross-platform-github-release-design.md` (macOS/Linux, GitHub releases).

## 1. Goal

A native OBS Studio plugin that adds a source called **"mpv Media"**. It behaves
like the bundled **VLC Video** source (a playlist of files or URLs, loop,
shuffle, visibility behavior, media controls) but plays through **libmpv**.

The primary use case: paste a YouTube video or playlist URL into the playlist
and have it play inside OBS exactly as `mpv <url>` does on the desktop, with
no YouTube UI, end screens, cards or ads. Only the decoded video and audio
reach OBS.

### What the user said (requirements)

- Works "the same as the VLC source", but with the mpv core underneath.
- YouTube videos **and playlists** by URL, like launching mpv with the URL.
- One video at a time in OBS, no YouTube GUI or end screens.

### Assumptions (open to correction)

- Target platform is Windows 10/11 x64 with OBS Studio 30 or newer
  (this machine has OBS 32.2.2). The code is written portably where it is
  cheap, but only Windows is built and tested in this project.
- The project must build from a clean checkout with a single script.
- yt-dlp is required for YouTube (that is what mpv itself uses). The plugin
  looks for it in a configurable path, next to the plugin DLL, then on PATH.
- 1080p is the sensible default quality cap (see rendering trade-off below).

### Non-goals (v1)

- Audio/subtitle track pickers, playback speed, per-source volume (OBS has
  its own volume). Power users can set any mpv option through the
  "Additional mpv options" field.
- Linux and macOS builds.
- Bundling yt-dlp in the repository (the install script can fetch it on
  request).

## 2. Architecture

```
 OBS Studio (obs64.exe)
 └── obs-mpv.dll  (this plugin, C, links libobs + libmpv-2.dll)
      ├── plugin-main.c    module load/unload, locale, libmpv loading
      ├── mpv-source.c     obs_source_info: settings, properties, show/hide,
      │                    media controls, playlist -> mpv commands
      ├── mpv-player.c     owns the mpv_handle + render context, event thread,
      │                    render thread (software frames -> OBS async video)
      ├── mpv-audio.c      named-pipe PCM reader -> OBS async audio
      └── options.c        pure helpers: settings -> mpv options,
                           "extra options" parser, yt-dlp lookup (unit tested)
```

### 2.1 Video path: libmpv software render API

mpv renders into a CPU buffer via `MPV_RENDER_API_TYPE_SW` in `bgr0`, and the
plugin hands each frame to OBS with `obs_source_output_video()`
(asynchronous video source, format `VIDEO_FORMAT_BGRX`). Frame size follows
the video's own `dwidth`/`dheight` (fallback 1280x720 until known).

Why software rendering, not OpenGL: OBS on Windows renders with Direct3D 11;
libmpv's GPU path needs an OpenGL context plus D3D interop, which is the
largest source of bugs in existing mpv/OBS integrations. The software path
needs no graphics context and works on any thread. The cost is a CPU
YUV->RGB conversion per frame: fine for 1080p60 on this machine (4-core
i7-6820HQ), heavy at 4K. Hence the default YouTube quality cap of 1080p and a
"Hardware decoding" toggle that maps to mpv `hwdec=auto-copy`
(decode on GPU, copy back for the software renderer).

Frame pacing: `mpv_render_context_render()` is called from a dedicated render
thread whenever mpv's update callback reports `MPV_RENDER_UPDATE_FRAME`; mpv
blocks until the frame's display time, so the OBS timestamp
(`os_gettime_ns()` after render) is the real display time.

### 2.2 Audio path: mpv `pcm` output into a named pipe

libmpv has no audio callback API. The plugin therefore starts mpv with
`ao=pcm`, `ao-pcm-waveheader=no`, `ao-pcm-file=\\.\pipe\obs-mpv-<id>`,
`audio-format=float`, `audio-samplerate=48000`, `audio-channels=stereo`.
A reader thread owns the pipe server, accepts mpv's connection (mpv re-opens
the file whenever its audio output is re-initialised, so the thread loops on
connect/read/disconnect), and pushes blocks to `obs_source_output_audio()`
with wall-clock timestamps. OBS's async audio buffering smooths jitter and
re-syncs on jumps. Per-source sync offset in OBS covers any constant lead.

Known limitation: mpv's `pcm` output is "untimed". With a video track mpv
paces audio to the video clock, so A/V stays in sync. For an audio-only
file mpv would decode as fast as possible, so the reader applies
back-pressure (reads at real-time rate) when the current file has no video.

### 2.3 Playlist, properties and behavior (VLC-source parity)

Settings (obs_data):

| key | type | default | effect |
|---|---|---|---|
| `playlist` | editable list (files and URLs) | empty | `loadfile <entry> append`, in order |
| `loop` | bool | true | `loop-playlist=inf` |
| `shuffle` | bool | false | `shuffle=yes` before loading |
| `playback_behavior` | list | stop_restart | show/hide handling, same 3 options as VLC |
| `hw_decode` | bool | false | `hwdec=auto-copy` vs `no` |
| `yt_quality` | list | 1080 | `ytdl-format` preset (best / 1080 / 720 / 480) |
| `ytdlp_path` | file path | empty | `script-opts-append=ytdl_hook-ytdl_path=...` |
| `subtitles` | bool | false | `sid=auto` vs `sid=no` |
| `extra_options` | multiline text | empty | `key=value` per line, applied last |

Fixed mpv options: `vo=libmpv`, `ytdl=yes`, `osc=no`, `osd-level=0`,
`idle=yes`, `keep-open=no`, `input-default-bindings=no`, `terminal=no`,
`config=no` (libmpv default), `script-opts-append=ytdl_hook-try_ytdl_first=yes`.

A YouTube playlist URL is expanded by mpv's built-in `ytdl_hook` into
individual entries, so loop/shuffle apply across the whole playlist.

Any settings change tears the player down and recreates it with the new
option set (simple and matches how the VLC source behaves).

Visibility behavior (`show`/`hide` callbacks):
- Stop/restart: hide -> `stop` and clear the frame; show -> reload playlist.
- Pause/unpause: hide -> `pause=yes`; show -> `pause=no`.
- Always play: no-op.

Media controls (`OBS_SOURCE_CONTROLLABLE_MEDIA`): play/pause, restart, stop,
next, previous, get/set time, duration, state. State is derived from mpv
properties (`pause`, `idle-active`, `paused-for-cache`) and mpv
events (`START_FILE`, `END_FILE`) drive `obs_source_media_started/ended`.
At the end of a non-looping playlist the last frame is cleared so nothing
like an end screen lingers.

### 2.4 Module lifecycle

`obs_module_load` locates `libmpv-2.dll` next to the plugin DLL and loads it
explicitly (the plugin links libmpv with `/DELAYLOAD`), so a missing DLL
produces a clear log line instead of OBS refusing to load the module. It then
registers the source. `obs_module_unload` does nothing special; sources free
their own players.

### 2.5 Threads and shutdown

Per source: event thread (`mpv_wait_event`), render thread (waits on an
update event), audio pipe thread. Destroy order: set stop flag, `mpv_wakeup`,
join event thread; `mpv_render_context_free`, join render thread;
unblock and join the pipe thread (connect a dummy client if it is stuck in
`ConnectNamedPipe`); `mpv_terminate_destroy`; output a NULL video frame.

## 3. Error handling

- libmpv missing: log error, do not register the source, OBS keeps running.
- yt-dlp missing: mpv logs an error for the URL; the plugin forwards mpv log
  messages (level warn and above) to the OBS log with the `[obs-mpv]` prefix
  and the source name, so the OBS log explains what went wrong.
- Bad entry in a playlist: mpv skips to the next entry (`END_FILE` with error
  reason is logged).
- Pipe or render failures: logged once, source keeps running without that
  stream rather than crashing OBS.

## 4. Build, dependencies, install

- CMake + Ninja + clang from **llvm-mingw** (revised during implementation:
  the Visual Studio install on this machine has no C runtime headers and no
  Windows SDK, and fixing that needs an administrator-level install. llvm-mingw
  is a single zip, lives in `.tools/`, targets the UCRT like OBS itself, and
  produces a normal Windows DLL). CMake and Ninja come from a local Python venv
  in `.tools/`, the libmpv archive is unpacked with the standalone `7zr.exe`.
  Because of the toolchain, the plugin uses Win32 threads/critical sections
  and events directly instead of libobs's pthread-based `util/threading.h`
  (whose header needs MSVC intrinsics).
- `scripts/setup-deps.ps1` prepares `.tools/` and `deps/`:
  1. libobs headers via a sparse `git clone` of `obsproject/obs-studio`
     at the installed OBS tag (`libobs/`), plus a generated `obsconfig.h`.
  2. `obs.lib` generated from the installed `obs.dll`
     (`llvm-readobj --coff-exports` -> `.def` -> `llvm-dlltool`). The plugin
     therefore links against exactly the OBS build on this machine.
  3. libmpv dev package (shinchiro `mpv-dev-x86_64-*.7z` from GitHub
     releases): headers, `libmpv-2.dll`, and a generated `mpv.lib`.
  4. The latest `yt-dlp.exe`, which the install script copies next to the
     plugin.
- Exports are limited to the `obs_module_*` entry points through
  `src/obs-mpv.def`.
- `scripts/build.ps1` configures and builds `build/obs-mpv.dll`.
- `scripts/install.ps1` copies into the third-party plugin folder OBS 31+
  scans on Windows (found in `frontend/widgets/OBSBasic.cpp`,
  `AddExtraModulePaths`; the per-user `%APPDATA%` location is no longer
  searched):
  `%ProgramData%\obs-studio\plugins\obs-mpv\bin\64bit\{obs-mpv.dll,libmpv-2.dll,yt-dlp.exe}`
  and `...\obs-mpv\data\locale\en-US.ini`. OBS makes that folder writable for
  users; the script elevates only if it is not. With `-WithYtDlp` it downloads
  the latest `yt-dlp.exe` instead of using the one fetched by setup-deps.

## 5. Testing

- `options.c` is pure C with no OBS or mpv dependency and gets a small
  test executable (`tests/test_options.c`, run via `ctest`): extra-option
  parsing (blank lines, comments, `--key=value` and `key=value`, invalid
  lines), ytdl-format preset mapping, yt-dlp path resolution order.
- Everything that touches libobs or libmpv is verified manually in OBS:
  1. Local file plays with audio in sync.
  2. YouTube video URL plays, no UI, ends and clears the frame.
  3. YouTube playlist URL: entries advance, loop and shuffle work.
  4. Visibility behaviors: hide/show the source in all three modes.
  5. Media controls panel: play/pause, restart, next/previous, seek bar.
  6. Remove the source while playing, and quit OBS while playing: no crash.
