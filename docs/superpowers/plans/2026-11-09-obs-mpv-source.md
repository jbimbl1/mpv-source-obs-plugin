# obs-mpv Source Plugin Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A native OBS Studio plugin "mpv Media" that plays a playlist of files or URLs (YouTube videos and playlists included) through libmpv, with VLC-source-style options and OBS media controls.

**Architecture:** One OBS async video+audio source. A player module owns a libmpv handle, renders frames with the software render API on a render thread and forwards them as `obs_source_frame`s; an audio module reads raw PCM that mpv writes to a Windows named pipe and forwards it as `obs_source_audio`. A pure-C options module turns OBS settings into mpv options and is unit tested.

**Tech Stack:** C17, CMake + Ninja, MSVC (VS 2026), libobs 32.x headers from obs-studio sources, libmpv 2 (shinchiro Windows build), Win32 named pipes and threads via libobs `util/threading.h` (pthreads).

**Spec:** `docs/superpowers/specs/2026-11-09-obs-mpv-source-design.md`

**Status (2026-11-09):** Tasks 1–5 implemented and built (toolchain changed to
llvm-mingw, see spec §4; Win32 threads instead of pthreads). Unit tests pass;
`tests/smoke_player.c` verified the libmpv pipeline headlessly with a YouTube
URL, a local MKV and an audio-only WAV. Task 6 steps 2–3 (install into OBS and
the manual checklist) were deliberately left to the user.

## Global Constraints

- Windows x64 only is built and tested; OBS Studio 30+ (installed: 32.2.2).
- Source id `obs_mpv_source`, display name from locale key `MpvSource` = "mpv Media". Module name `obs-mpv`.
- All OBS log lines are prefixed `[obs-mpv]`.
- libmpv is linked with `/DELAYLOAD:libmpv-2.dll` and loaded explicitly from the plugin's own directory.
- Audio format fixed to float, 48000 Hz, stereo. Video format fixed to `VIDEO_FORMAT_BGRX` (mpv `bgr0`).
- mpv fixed options: `vo=libmpv ytdl=yes osc=no osd-level=0 idle=yes keep-open=no input-default-bindings=no terminal=no`, `script-opts-append=ytdl_hook-try_ytdl_first=yes`, audio options above, `ao=pcm ao-pcm-waveheader=no ao-pcm-file=<pipe>`.
- Settings keys and defaults exactly as the spec table: `playlist`, `loop`=true, `shuffle`=false, `playback_behavior`="stop_restart" (values `stop_restart`, `pause_unpause`, `always_play`), `hw_decode`=false, `yt_quality`="1080" (values `best`, `1080`, `720`, `480`), `ytdlp_path`="", `subtitles`=false, `extra_options`="".
- Install target: `%ProgramData%\obs-studio\plugins\obs-mpv\bin\64bit\` and `...\obs-mpv\data\locale\en-US.ini` (OBS 31+ on Windows no longer scans `%APPDATA%`; corrected after the first install attempt).
- Commit after each task. No pushing.

## Review Focus

1. A playlist entry with spaces, quotes or `#` (local path) must reach mpv unchanged: tested in Task 2 (`extra_options` parser leaves values intact; `loadfile` passes the string as a command argument, never a parsed string).
2. Extra options lines like `--hwdec=auto`, `hwdec = auto`, blank lines and `# comments` must parse or be skipped, never crash: Task 2.
3. mpv reconnecting to the audio pipe between files (AO re-init) must keep audio flowing: Task 3 test connects, writes, disconnects, reconnects, writes again.
4. Destroying a source that never got a video frame, or while mpv is still loading a URL, must not hang or crash: Task 4 teardown order, Task 6 manual check 6.
5. Resolution change mid-playlist (720p entry after 1080p entry) must reallocate the frame buffer and never write past it: Task 4 reallocation on `dwidth`/`dheight` change before each render.

---

### Task 1: Toolchain, dependencies, buildable empty plugin

**Files:**
- Create: `scripts/setup-deps.ps1`, `scripts/build.ps1`, `CMakeLists.txt`, `src/plugin-main.c`, `data/locale/en-US.ini`, `.gitignore` (exists), `README.md` (stub, finished in Task 6)

**Interfaces:**
- Produces: CMake target `obs-mpv` (MODULE library) with include dirs for libobs, w32-pthreads, libmpv; CMake variable `OBS_MPV_DEPS` = `${CMAKE_SOURCE_DIR}/deps`; test target support via `enable_testing()`; `plugin-main.c` exports `obs_module_load/unload` and `obs_mpv_load_libmpv(void) -> bool` which later tasks call before touching mpv.

- [ ] **Step 1: Write `scripts/setup-deps.ps1`** (PowerShell 5.1 compatible). It must: locate MSVC via vswhere; create `.tools` venv and `pip install cmake ninja py7zr`; read the OBS version from `obs.dll` file version; sparse-clone `obsproject/obs-studio` tag `<version>` into `deps/obs-studio` (paths `libobs`, `deps/w32-pthreads`); generate `deps/include/obsconfig.h` from `libobs/obsconfig.h.in` (`@OBS_VERSION@`/`@OBS_VERSION_CANONICAL@` = version, `LIBOBS_API_*_VER` from the version parts, `@OBS_QT_VERSION@` 6, `#cmakedefine X` → `/* #undef X */`, `#cmakedefine01 X` → `#define X 0`, other `@…@` strings → empty); generate `deps/lib/obs.lib` and `deps/lib/w32-pthreads.lib` from the installed DLLs with `dumpbin /exports` → `.def` → `lib /def /machine:x64`; download the latest `mpv-dev-x86_64-*.7z` (not `v3`) from the shinchiro/mpv-winbuild-cmake GitHub release into `deps/dl/`, extract with py7zr into `deps/libmpv/`, and generate `deps/lib/mpv.lib` from `libmpv-2.dll` the same way.
- [ ] **Step 2: Run it** — `powershell -ExecutionPolicy Bypass -File scripts/setup-deps.ps1`. Expected: `deps/obs-studio/libobs/obs.h`, `deps/include/obsconfig.h`, `deps/lib/{obs,w32-pthreads,mpv}.lib`, `deps/libmpv/include/mpv/render.h`, `deps/libmpv/libmpv-2.dll` all exist.
- [ ] **Step 3: Write `CMakeLists.txt`**: project `obs-mpv` C; `add_library(obs-mpv MODULE src/plugin-main.c ...)`; include dirs `deps/obs-studio/libobs`, `deps/obs-studio/deps/w32-pthreads`, `deps/include`, `deps/libmpv/include`; link `deps/lib/obs.lib w32-pthreads.lib mpv.lib delayimp`; link option `/DELAYLOAD:libmpv-2.dll`; define `UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS`; `/W4`; output name `obs-mpv`; `enable_testing()`; `add_subdirectory(tests)` guarded by `BUILD_TESTING`.
- [ ] **Step 4: Write `src/plugin-main.c`**: `OBS_DECLARE_MODULE()`, `OBS_MODULE_USE_DEFAULT_LOCALE("obs-mpv", "en-US")`, `MODULE_EXPORT const char *obs_module_description(void)`, `bool obs_mpv_load_libmpv(void)` (GetModuleHandleEx on own address → directory → `LoadLibraryExW(dir\libmpv-2.dll, NULL, LOAD_WITH_ALTERED_SEARCH_PATH)`; on failure log `[obs-mpv] libmpv-2.dll not found next to plugin` and return false), `obs_module_load` logs the version string and returns the result of loading libmpv (source registration added in Task 5).
- [ ] **Step 5: Write `data/locale/en-US.ini`** with keys: `MpvSource="mpv Media"`, `Playlist`, `LoopPlaylist`, `Shuffle`, `PlaybackBehavior` (+ `.StopRestart`, `.PauseUnpause`, `.AlwaysPlay`, same copy as the VLC source), `HardwareDecoding="Hardware decoding (GPU decode, CPU copy)"`, `YouTubeQuality="YouTube quality"` (+ `.Best`, `.1080`, `.720`, `.480`), `YtDlpPath="yt-dlp executable (leave empty to search next to the plugin and PATH)"`, `Subtitles="Enable subtitles"`, `ExtraOptions="Additional mpv options (one key=value per line)"`.
- [ ] **Step 6: Write `scripts/build.ps1`**: runs `vcvars64.bat` then `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo`, `cmake --build build`, `ctest --test-dir build --output-on-failure`, using `.tools\Scripts` cmake/ninja; `-Clean` switch deletes `build/`.
- [ ] **Step 7: Build** — `powershell -File scripts/build.ps1`. Expected: `build/obs-mpv.dll` exists, zero warnings about unresolved externals.
- [ ] **Step 8: Commit** — `build: toolchain, dependency setup and empty plugin module`.

### Task 2: Options helpers (pure C, unit tested)

**Files:**
- Create: `src/options.h`, `src/options.c`, `tests/CMakeLists.txt`, `tests/test_options.c`

**Interfaces:**
- Produces:
  - `struct mpv_opt { char *key; char *value; };`
  - `struct mpv_opt_list { struct mpv_opt *items; size_t count; };`
  - `int options_parse_extra(const char *text, struct mpv_opt_list *out)` — one `key=value` per line; strips surrounding whitespace, a leading `--`, and spaces around `=`; skips blank lines and lines starting with `#`; a line without `=` becomes `key` with value `"yes"`; returns number of options parsed. Caller frees with `options_list_free(struct mpv_opt_list *)`.
  - `const char *options_ytdl_format(const char *quality)` — `"best"` → `"bestvideo+bestaudio/best"`, `"1080"` → `"bestvideo[height<=?1080]+bestaudio/best[height<=?1080]"`, same shape for `720`, `480`; unknown → the 1080 string.
  - `bool options_find_ytdlp(const char *configured, const char *plugin_dir, char *out, size_t out_size)` — order: `configured` if non-empty and exists; `<plugin_dir>\yt-dlp.exe`; then search `PATH` for `yt-dlp.exe`; returns false when nothing found. Uses `os_file_exists` only through a `options_file_exists_fn` pointer that tests can replace (default: `fopen` check).
  - `void options_set_file_exists(bool (*fn)(const char *path))`.
- Consumes: nothing from OBS or mpv (tests link only `options.c`).

- [ ] **Step 1: Write `tests/test_options.c`** (plain `assert`-style, returns non-zero on failure) with tests: `parse_basic` (`"hwdec=auto\nvolume = 50\n"` → 2 items, keys/values trimmed), `parse_skips_blank_and_comments`, `parse_strips_double_dash` (`"--ytdl-raw-options=cookies=a.txt"` → key `ytdl-raw-options`, value `cookies=a.txt` — split at first `=` only), `parse_flag_without_value` → value `"yes"`, `parse_keeps_quotes_and_hash_in_value` (`"sub-file=C:\\My Clips\\#1 \"take\".srt"` unchanged), `ytdl_format_presets` (all four + unknown), `find_ytdlp_order` (fake exists function: configured wins, then plugin dir, then PATH entry set via `_putenv_s("PATH", ...)`, then false).
- [ ] **Step 2: Write `tests/CMakeLists.txt`**: `add_executable(test_options test_options.c ../src/options.c)`, `add_test(NAME options COMMAND test_options)`. Run `scripts/build.ps1`. Expected: compile error, `options.h` missing.
- [ ] **Step 3: Implement `src/options.h` / `src/options.c`** per the Interfaces block. PATH search: `getenv("PATH")`, split on `;`, join with `\\yt-dlp.exe`.
- [ ] **Step 4: Run `scripts/build.ps1`.** Expected: `ctest` reports `1/1 tests passed`.
- [ ] **Step 5: Commit** — `feat: options helpers for extra mpv options, ytdl format and yt-dlp lookup`.

### Task 3: Audio pipe reader

**Files:**
- Create: `src/mpv-audio.h`, `src/mpv-audio.c`, `tests/test_audio_pipe.c`; Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces:
  - `typedef void (*mpv_audio_cb)(void *userdata, const float *interleaved, size_t frames, uint64_t timestamp_ns);`
  - `struct mpv_audio *mpv_audio_create(mpv_audio_cb cb, void *userdata)` — creates the pipe server `\\.\pipe\obs-mpv-<pid>-<counter>` (PIPE_ACCESS_INBOUND, byte mode, 1 instance, 1 MiB in-buffer) and a reader thread; returns NULL on failure.
  - `const char *mpv_audio_pipe_path(const struct mpv_audio *)` — the string to pass as `ao-pcm-file`.
  - `void mpv_audio_set_paced(struct mpv_audio *, bool paced)` — when true the reader sleeps so that delivered frames never run ahead of wall clock (audio-only back-pressure).
  - `void mpv_audio_destroy(struct mpv_audio *)` — sets stop flag, connects a dummy client (`CreateFileW` on the pipe path) to unblock `ConnectNamedPipe`, `CancelIoEx`/closes the handle, joins the thread.
  - Reader loop: `ConnectNamedPipe` → `ReadFile` in 32 KiB chunks → deliver whole frames (8 bytes per stereo float frame; carry remainder) with `timestamp_ns = os_gettime_ns()` (tests pass a clock via `mpv_audio_set_clock(uint64_t (*now)(void))`) → on `ERROR_BROKEN_PIPE`/`ERROR_PIPE_NOT_CONNECTED`, `DisconnectNamedPipe` and loop until stopped.
- Consumes: nothing from libobs except `util/threading.h`, `util/platform.h` (`os_gettime_ns`, `os_sleep_ms`); tests build with the libobs include dir and link `obs.lib` for those two symbols.

- [ ] **Step 1: Write `tests/test_audio_pipe.c`**: `delivers_frames_and_carries_remainder` (client writes 100 frames as 2 writes of 401 and 399 bytes → callback totals 100 frames, never a partial frame), `survives_reconnect` (client opens, writes 48 frames, closes; reopens, writes 48 → total 96), `destroy_while_waiting_for_client` returns within 2 s. Add `add_executable(test_audio_pipe ...)` + `add_test`.
- [ ] **Step 2: Run `scripts/build.ps1`.** Expected: compile error, `mpv-audio.h` missing.
- [ ] **Step 3: Implement `src/mpv-audio.c`** per the Interfaces block.
- [ ] **Step 4: Run `scripts/build.ps1`.** Expected: `2/2 tests passed`.
- [ ] **Step 5: Commit** — `feat: named-pipe PCM reader for mpv audio`.

### Task 4: Player (libmpv handle, options, render thread, events)

**Files:**
- Create: `src/mpv-player.h`, `src/mpv-player.c`

**Interfaces:**
- Produces:
  - `struct mpv_player_callbacks { void *userdata; void (*on_frame)(void *ud, const uint8_t *bgr0, uint32_t width, uint32_t height, uint32_t linesize, uint64_t timestamp_ns); void (*on_media_started)(void *ud); void (*on_media_ended)(void *ud); void (*on_has_video)(void *ud, bool has_video); void (*on_log)(void *ud, int obs_log_level, const char *text); };`
  - `struct mpv_player_config { const struct mpv_opt_list *options; const char *audio_pipe_path; const char **playlist; size_t playlist_count; bool loop; bool shuffle; }` — `options` already contains everything from Task 2 plus the per-source choices (`hwdec`, `ytdl-format`, `sid`, `script-opts-append=ytdl_hook-ytdl_path=…`) assembled by Task 5.
  - `struct mpv_player *mpv_player_create(const struct mpv_player_config *, const struct mpv_player_callbacks *)` — `mpv_create`, fixed options, config options, `mpv_initialize`, `mpv_request_log_messages("warn")`, observe `dwidth`, `dheight`, `pause`, `idle-active`, `duration`, `time-pos`, `vid`; create SW render context with `MPV_RENDER_PARAM_ADVANCED_CONTROL=1`; start event thread and render thread; `loadfile <entry> append` for each entry, `set loop-playlist inf|no`, `shuffle` via option before load; `playlist-play-index 0`. Returns NULL and logs on any mpv error.
  - `void mpv_player_destroy(struct mpv_player *)` — order per spec §2.5.
  - Controls: `mpv_player_set_pause(p, bool)`, `mpv_player_toggle_pause(p)`, `mpv_player_stop(p)` (`stop` command, clears playlist), `mpv_player_restart(p)` (reload playlist from config, play index 0), `mpv_player_next(p)`, `mpv_player_prev(p)`, `int64_t mpv_player_duration_ms(p)`, `int64_t mpv_player_time_ms(p)`, `void mpv_player_seek_ms(p, int64_t)`, `enum obs_media_state mpv_player_state(p)` (`idle-active` → `OBS_MEDIA_STATE_ENDED` if a file has ended, `STOPPED` if never started; `pause` → `PAUSED`; `paused-for-cache` → `BUFFERING`; else `PLAYING`).
  - Render thread: on `MPV_RENDER_UPDATE_FRAME`, read latest observed `dwidth`/`dheight` (fallback 1280x720), reallocate the buffer when they change, `mpv_render_context_render` with `SW_SIZE/SW_FORMAT "bgr0"/SW_STRIDE/SW_POINTER`, then `on_frame(..., os_gettime_ns())`.
  - Event thread: `START_FILE` → `on_media_started`; `END_FILE` with reason `EOF` and `idle-active` true → `on_media_ended`; `PROPERTY_CHANGE vid` → `on_has_video`; `LOG_MESSAGE` → `on_log` (mpv `error`→`LOG_ERROR`, `warn`→`LOG_WARNING`).
- Consumes: `struct mpv_opt_list` (Task 2).

- [ ] **Step 1: Implement `src/mpv-player.h` / `src/mpv-player.c`** per the Interfaces block. Add to the `obs-mpv` target in `CMakeLists.txt`.
- [ ] **Step 2: Build with `scripts/build.ps1`.** Expected: compiles with no warnings about implicit declarations; tests still pass.
- [ ] **Step 3: Commit** — `feat: libmpv player with software rendering and event handling`.

### Task 5: OBS source glue

**Files:**
- Create: `src/mpv-source.c`, `src/mpv-source.h`; Modify: `src/plugin-main.c` (register source), `CMakeLists.txt`

**Interfaces:**
- Produces: `void obs_mpv_register_source(void)`; `struct obs_source_info` with id `obs_mpv_source`, type `OBS_SOURCE_TYPE_INPUT`, flags `OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE | OBS_SOURCE_CONTROLLABLE_MEDIA`, `icon_type OBS_ICON_TYPE_MEDIA`.
- Consumes: Tasks 2–4 and `obs_mpv_load_libmpv` (Task 1).

- [ ] **Step 1: Implement settings → player**: `get_defaults` per Global Constraints; `get_properties`: editable list `playlist` (`OBS_EDITABLE_LIST_TYPE_FILES_AND_URLS`, filter `Media Files (*.mp4 *.mkv *.webm *.mov *.avi *.mp3 *.flac *.m4a *.wav);;All Files (*.*)`), bools `loop`, `shuffle`, list `playback_behavior`, bool `hw_decode`, list `yt_quality`, path `ytdlp_path` (`OBS_PATH_FILE`, filter `yt-dlp.exe`), bool `subtitles`, multiline text `extra_options`. `update`: build `struct mpv_opt_list` (hwdec `auto-copy`/`no`, `ytdl-format` via `options_ytdl_format`, `sid` `auto`/`no`, `script-opts-append=ytdl_hook-ytdl_path=<path>` when `options_find_ytdlp` succeeds, then extra options), create `mpv_audio` then `mpv_player`; destroy old ones first.
- [ ] **Step 2: Implement callbacks**: `on_frame` → `obs_source_frame` with `format VIDEO_FORMAT_BGRX`, `data[0]`, `linesize[0]`, `width/height`, `timestamp`, `full_range true`, `obs_source_output_video`; `on_audio` → `obs_source_audio` with `format AUDIO_FORMAT_FLOAT`, `speakers SPEAKERS_STEREO`, `samples_per_sec 48000`, `obs_source_output_audio`; `on_media_started/ended` → `obs_source_media_started/ended`; ended with loop off → `obs_source_output_video(source, NULL)`; `on_has_video` → `mpv_audio_set_paced(!has_video)`; `on_log` → `blog(level, "[obs-mpv] '%s': %s", name, text)`.
- [ ] **Step 3: Implement visibility and media controls**: `show`/`hide` per spec §2.3 (`stop_restart`: hide → `mpv_player_stop` + NULL frame, show → `mpv_player_restart`; `pause_unpause`: `set_pause(true/false)`; `always_play`: nothing); `media_play_pause`, `media_restart`, `media_stop`, `media_next`, `media_previous`, `media_get_duration`, `media_get_time`, `media_set_time`, `media_get_state` delegating to the player. `create` only starts playback immediately when `playback_behavior` is `always_play` or the source is already showing (`obs_source_showing`).
- [ ] **Step 4: Register** in `obs_module_load` after libmpv loads; build. Expected: `build/obs-mpv.dll` builds, tests pass.
- [ ] **Step 5: Commit** — `feat: mpv Media OBS source with VLC-style options and media controls`.

### Task 6: Install, verify in OBS, document

**Files:**
- Create: `scripts/install.ps1`; Modify: `README.md`

- [ ] **Step 1: Write `scripts/install.ps1`**: copies `build/obs-mpv.dll` (+ `.pdb`) and `deps/libmpv/libmpv-2.dll` to `%APPDATA%\obs-studio\plugins\obs-mpv\bin\64bit\`, `data/locale/en-US.ini` to `...\obs-mpv\data\locale\`; `-WithYtDlp` downloads `https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe` into `bin\64bit\`; refuses to run while `obs64.exe` is running.
- [ ] **Step 2: Run it** (with `-WithYtDlp`, approved by the user), start OBS, add an "mpv Media" source, and walk the spec §5 manual list: local file; YouTube URL; YouTube playlist URL with loop + shuffle; the three visibility behaviors; media controls; remove source while playing and quit OBS while playing. Check `%APPDATA%\obs-studio\logs` latest log for `[obs-mpv]` errors.
- [ ] **Step 3: Fix anything found**, re-run `scripts/build.ps1` + `scripts/install.ps1`, repeat.
- [ ] **Step 4: Write `README.md`**: what it is, requirements (OBS 30+, Windows x64, yt-dlp), build (`setup-deps.ps1`, `build.ps1`), install (`install.ps1 [-WithYtDlp]`), usage (paste URL; playlist URLs; quality cap; A/V sync offset tip; extra options examples such as `ytdl-raw-options=cookies-from-browser=firefox`), known limitations (CPU rendering, audio-only pacing, Windows only).
- [ ] **Step 5: Commit** — `docs: README, install script`.
