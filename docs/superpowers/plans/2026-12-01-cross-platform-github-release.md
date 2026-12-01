# Cross-platform builds and GitHub releases: Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make obs-mpv build and package for Windows, macOS and Ubuntu from GitHub Actions, with a Releases page a user can install from, while the local llvm-mingw build on this machine keeps working.

**Architecture:** First the C sources lose their Win32 dependency behind a small platform layer (threads, events, dlopen, plugin dir) and a libmpv function table resolved at runtime; the audio pipe gets a POSIX FIFO transport next to the Win32 named-pipe one. Then the build system is replaced by the official obs-plugintemplate (CMake modules, presets, workflows) with a `windows-mingw` preset that bypasses the template's MSVC-only dependency bootstrap. Finally CI gets a test step and a dependency-mirror workflow, the README is rewritten around installing from Releases, and the repository is pushed and tagged.

**Tech Stack:** C17, CMake 3.28+, obs-plugintemplate (commit 3e7d7ac), GitHub Actions (windows-2022 / macos-15 / ubuntu-24.04), libmpv client API ≥ 2.0 via dlopen, llvm-mingw locally.

**Spec:** `docs/superpowers/specs/2026-12-01-cross-platform-github-release-design.md` (read it first; this plan argues from it).

## Global Constraints

- License: GPL-2.0-or-later. Vendored mpv headers keep their ISC notice.
- Minimum OBS: 31 (template pins obs-studio 31.1.1 for Windows/macOS; keep).
- Minimum libmpv client API: `MPV_MAKE_VERSION(2, 0)`; older libraries are refused with a log message.
- Only `src/platform-win32.c`, `src/audio-pipe-win32.c` and the test files' writer helpers may include `<windows.h>`; only `src/platform-posix.c` and `src/audio-pipe-posix.c` may include `<pthread.h>`, `<dlfcn.h>`, `<poll.h>`.
- `src/mpv-audio.c`, `src/audio-pipe-*.c`, `src/options.c`, `src/platform-*.c` must not include libobs or libmpv headers (unit tests link neither).
- Code must compile warning-free under MSVC `/W3`, clang (mingw and Apple) and GCC with the template's flags, because CI sets `CMAKE_COMPILE_WARNING_AS_ERROR`.
- Every download in CMake or CI is pinned by version and verified by sha256 from `buildspec.json`.
- Plugin name, binary name and install folder stay `obs-mpv`; the GitHub repository is `jbimbl1/mpv-source-obs-plugin`.
- `buildspec.json` identity: author `Jorgel Bimbli`, website `https://github.com/jbimbl1/mpv-source-obs-plugin`, email `144051022+jbimbl1@users.noreply.github.com`, bundleId `com.jbimbl1.obs-mpv`, version `0.1.0`.
- Commit messages: imperative, prefixed `feat:` / `fix:` / `build:` / `ci:` / `docs:` / `refactor:` / `test:`, ending with the line `Co-Authored-By: Claude Fable 5.1 <noreply@anthropic.com>`.
- Local builds and tests run through `powershell -ExecutionPolicy Bypass -File scripts\build.ps1` (llvm-mingw). There is no usable MSVC on this machine; MSVC, Apple clang and GCC are exercised only by CI.

## Review Focus

Failure modes the spec implies that no task's tests fully exercise; each line names the test added to the owning task.

1. Homebrew/distro libmpv absent or too old on macOS/Linux: the module must refuse to load with a log line naming the paths tried and the install command. Pinned by `test_mpv_api.c: load_missing_path_reports_error`, `version_gate` and `missing_hint_names_install_command` (Task 3).
2. A stale FIFO from a crashed OBS with a reused pid: `audio_pipe_create` must `unlink` before `mkfifo`. Pinned by `test_audio_pipe.c: create_replaces_stale_fifo` (Task 4, POSIX only).
3. yt-dlp installed by Homebrew/pipx but not on OBS's minimal PATH: platform directories are searched before PATH. Pinned by `test_options.c: find_ytdlp_checks_platform_dirs_before_path` (Task 5).
4. `os_plugin_dir()` on a path with spaces or non-ASCII (this repo's own path has a space): pinned by `test_platform.c: plugin_dir_contains_running_binary` (Task 1), which runs from the space-containing checkout.
5. Loading a 32-bit or wrong-architecture libmpv (Intel Homebrew under arm64 OBS): dlopen fails; the plugin logs `os_dlerror` text for every candidate. Pinned by `test_mpv_api.c: load_missing_path_reports_error` asserting the error text contains the attempted path and the loader's reason string (Task 3).

---

### Task 1: Platform layer

**Files:**
- Create: `src/platform.h`, `src/platform-win32.c`, `src/platform-posix.c`
- Create: `tests/test_platform.c`
- Modify: `CMakeLists.txt` (current, Windows-only one: add `src/platform-win32.c` to `obs-mpv` and to the test executables), `tests/CMakeLists.txt` (add `test_platform`)

**Interfaces:**
- Produces (`src/platform.h`, all C linkage, all implemented in both `.c` files):
  ```c
  typedef struct os_thread os_thread_t;
  typedef struct os_mutex os_mutex_t;
  typedef struct os_event os_event_t;
  os_thread_t *os_thread_create(void (*fn)(void *arg), void *arg);   /* NULL on failure */
  void os_thread_join(os_thread_t *t);                                 /* joins and frees; NULL ok */
  os_mutex_t *os_mutex_create(void);
  void os_mutex_lock(os_mutex_t *m);
  void os_mutex_unlock(os_mutex_t *m);
  void os_mutex_destroy(os_mutex_t *m);                                /* NULL ok */
  os_event_t *os_event_create(bool manual_reset);
  void os_event_set(os_event_t *e);
  void os_event_reset(os_event_t *e);
  bool os_event_wait(os_event_t *e, int timeout_ms);                   /* -1 = forever; true = signaled */
  void os_event_destroy(os_event_t *e);                                /* NULL ok */
  long os_atomic_add(volatile long *v, long delta);                    /* returns new value */
  uint64_t os_monotonic_ns(void);
  void os_sleep_ms(unsigned ms);
  uint32_t os_pid(void);
  bool os_plugin_dir(char *out, size_t out_size);  /* UTF-8 dir of the module containing this function; no trailing separator */
  void *os_dlopen(const char *path);               /* path may be a bare library name */
  void *os_dlsym(void *lib, const char *name);
  void os_dlclose(void *lib);
  const char *os_dlerror(char *buf, size_t buf_size); /* last dlopen/dlsym error text, copied into buf */
  bool os_file_exists(const char *path);
  const char *os_getenv(const char *name);         /* NULL if unset or empty */
  #define OS_PATH_MAX 1024
  #ifdef _WIN32
  #define OS_PATH_SEP '\\'
  #define OS_PATH_LIST_SEP ';'
  #define OS_YTDLP_EXE "yt-dlp.exe"
  #else
  #define OS_PATH_SEP '/'
  #define OS_PATH_LIST_SEP ':'
  #define OS_YTDLP_EXE "yt-dlp"
  #endif
  ```
- Win32 implementation notes: threads via `CreateThread`; events via `CreateEventW`; mutex via `CRITICAL_SECTION`; `os_atomic_add` via `InterlockedAdd`; `os_monotonic_ns` via QPC (move `default_now` from `mpv-audio.c`); `os_plugin_dir` via `GetModuleHandleExW(FROM_ADDRESS)` + `GetModuleFileNameW` + UTF-8 conversion (move from `plugin-main.c`); `os_dlopen` via `LoadLibraryExW(LOAD_WITH_ALTERED_SEARCH_PATH)` for absolute paths and `LoadLibraryW` otherwise; `os_dlerror` via `FormatMessageA` of `GetLastError`.
- POSIX implementation notes: `pthread_create/join`; mutex `pthread_mutex_t`; event = mutex + condvar + flag; `os_atomic_add` via `__atomic_add_fetch`; `clock_gettime(CLOCK_MONOTONIC)`; `os_plugin_dir` via `dladdr((void *)os_plugin_dir)` + `dirname` copy (define `_GNU_SOURCE` at top of file); `dlopen(path, RTLD_NOW | RTLD_LOCAL)`; `os_dlerror` copies `dlerror()`; `os_file_exists` via `access(path, F_OK)`.

- [ ] **Step 1: Write the failing test `tests/test_platform.c`**

Same `CHECK` macro style as `tests/test_options.c`; `main` runs:

```c
static void thread_runs_and_joins(void);      /* fn sets a flag; after join flag == 1 */
static void atomic_add_from_two_threads(void); /* two threads each add 1, 10000 times → 20000 */
static void auto_reset_event_fires_once(void); /* set; wait(-1) true; wait(10) false */
static void manual_reset_event_stays_set(void);/* set; wait(0) true twice; reset; wait(10) false */
static void event_wait_times_out(void);        /* unset event: wait(30) false, elapsed via os_monotonic_ns >= 25 ms */
static void monotonic_clock_advances(void);    /* t0; os_sleep_ms(20); t1 - t0 >= 15 ms */
static void plugin_dir_contains_running_binary(void);
/* os_plugin_dir(dir) true; dir non-empty; dir has no trailing OS_PATH_SEP;
 * os_file_exists(dir + OS_PATH_SEP + basename(argv[0])) true (argv[0] via a global; on Windows append ".exe" when missing) */
static void dlopen_missing_library_fails(void); /* os_dlopen("no-such-lib-obsmpv") NULL; os_dlerror(buf) non-empty */
static void file_exists_checks(void);          /* os_file_exists("definitely/not/here") false; fopen a temp file in dir from os_plugin_dir → true */
static void getenv_empty_is_null(void);        /* set OBS_MPV_T="" (via _putenv_s / setenv) → os_getenv NULL; set "x" → "x" */
```

- [ ] **Step 2: Add `test_platform` to `tests/CMakeLists.txt` and `src/platform-win32.c` to the plugin and test sources in `CMakeLists.txt`; run `scripts\build.ps1` and verify it fails**

Run: `powershell -ExecutionPolicy Bypass -File scripts\build.ps1`
Expected: build failure, `platform.h` not found.

- [ ] **Step 3: Implement `src/platform.h`, `src/platform-win32.c`, `src/platform-posix.c`**

The POSIX file cannot be compiled here; write it carefully against the interface, it is compiled by CI in Task 11. Guard each file with `#ifdef _WIN32` / `#ifndef _WIN32` so both can be listed unconditionally in CMake.

- [ ] **Step 4: Build and run the tests**

Run: `powershell -ExecutionPolicy Bypass -File scripts\build.ps1`
Expected: `test_platform: all checks passed`, `options` and `audio_pipe` still pass.

- [ ] **Step 5: Commit**

```bash
git add src/platform.h src/platform-win32.c src/platform-posix.c tests/test_platform.c tests/CMakeLists.txt CMakeLists.txt
git commit -m "feat: platform layer for threads, events, dlopen and plugin dir"
```

---

### Task 2: Player and source on the platform layer

**Files:**
- Modify: `src/mpv-player.c` (struct fields, `on_render_update`, `render_thread_fn`, `event_thread_fn`, `mpv_player_create`, `mpv_player_destroy`, every `EnterCriticalSection/LeaveCriticalSection`)
- Modify: `src/mpv-source.c` (remove `<windows.h>`, `CRITICAL_SECTION lock` → `os_mutex_t *lock`)
- Modify: `tests/smoke_player.c` (remove `<windows.h>`: counters via `os_atomic_add`, timing via `os_monotonic_ns`, `os_sleep_ms`, exe dir via `os_plugin_dir`)

**Interfaces:**
- Consumes: Task 1 `platform.h`.
- Produces: no public signature changes. Thread entry points become `static void render_thread_fn(void *arg)` / `static void event_thread_fn(void *arg)`; the player's `render_event` is an auto-reset `os_event_t *`; `lock` fields are `os_mutex_t *`.

- [ ] **Step 1: Replace the Win32 primitives in `mpv-player.c` and `mpv-source.c`; keep logic identical**

Behavioural invariants to preserve: `render_thread_fn` waits with a 100 ms timeout and re-checks `p->stop`; `mpv_player_destroy` sets the event before joining the render thread and calls `mpv_wakeup` before joining the event thread; `stop_player_locked` releases the source mutex while joining the player.

- [ ] **Step 2: Build, run unit tests**

Run: `powershell -ExecutionPolicy Bypass -File scripts\build.ps1`
Expected: all tests pass; no `windows.h` left in `src/mpv-player.c`, `src/mpv-source.c`, `tests/smoke_player.c` (`grep -l windows.h src tests` lists only `platform-win32.c`, `mpv-audio.c`, `test_audio_pipe.c`).

- [ ] **Step 3: Smoke test playback (needs network or a local media file)**

Run with `C:\Program Files\obs-studio\bin\64bit` on PATH: `build\tests\smoke_player.exe <file-or-youtube-url> 8`
Expected: output ends with `SMOKE OK`. If no network and no local file is available, note that in the commit message and rely on the in-OBS check in Task 13.

- [ ] **Step 4: Commit**

```bash
git add src/mpv-player.c src/mpv-source.c tests/smoke_player.c
git commit -m "refactor: player and source use the platform layer instead of Win32"
```

---

### Task 3: libmpv function table and vendored headers

**Files:**
- Create: `include/mpv/client.h`, `include/mpv/render.h`, `include/mpv/render_gl.h`, `include/mpv/stream_cb.h` (copied verbatim from `deps/libmpv/include/mpv/`), `include/mpv/LICENSE-ISC.txt` (the ISC notice text from the top of `client.h`)
- Create: `src/mpv-api.h`, `src/mpv-api.c`
- Create: `tests/test_mpv_api.c`
- Modify: `src/mpv-player.c` (every `mpv_*` libmpv call goes through the table), `src/plugin-main.c`, `src/mpv-source.h` (drop `obs_mpv_load_libmpv`), `tests/smoke_player.c` (call `mpv_api_load` before creating the player), `tests/CMakeLists.txt` (add `test_mpv_api`; copy `libmpv-2.dll` next to it as done for `smoke_player`), `CMakeLists.txt` (include dir `include/`; stop linking `mpv.lib`; remove `delayimp`, `--delayload`, `-static`, `--exclude-all-symbols` and `src/obs-mpv.def`)
- Delete: `src/obs-mpv.def`

**Interfaces:**
- Consumes: Task 1 `os_dlopen/os_dlsym/os_dlclose/os_dlerror/os_getenv/os_plugin_dir`.
- Produces (`src/mpv-api.h`):
  ```c
  #include <mpv/client.h>
  #include <mpv/render.h>
  struct mpv_api {
      unsigned long (*client_api_version)(void);
      mpv_handle *(*create)(void);
      int (*initialize)(mpv_handle *);
      int (*set_option_string)(mpv_handle *, const char *, const char *);
      int (*set_property)(mpv_handle *, const char *, mpv_format, void *);
      int (*command)(mpv_handle *, const char **);
      int (*observe_property)(mpv_handle *, uint64_t, const char *, mpv_format);
      mpv_event *(*wait_event)(mpv_handle *, double);
      void (*wakeup)(mpv_handle *);
      void (*terminate_destroy)(mpv_handle *);
      const char *(*error_string)(int);
      int (*request_log_messages)(mpv_handle *, const char *);
      int (*render_context_create)(mpv_render_context **, mpv_handle *, mpv_render_param *);
      void (*render_context_free)(mpv_render_context *);
      int (*render_context_render)(mpv_render_context *, mpv_render_param *);
      uint64_t (*render_context_update)(mpv_render_context *);
      void (*render_context_set_update_callback)(mpv_render_context *, mpv_render_update_fn, void *);
  };
  extern struct mpv_api mpvapi;                       /* zeroed until loaded */
  #define MPV_API_MIN_VERSION MPV_MAKE_VERSION(2, 0)
  #define MPV_API_MAX_CANDIDATES 8
  struct mpv_api_candidates { char path[MPV_API_MAX_CANDIDATES][OS_PATH_MAX]; size_t count; };
  /* Platform search list, in order (see spec 5.3): Windows "<plugin_dir>\libmpv-2.dll", "libmpv-2.dll";
   * macOS env_override, /opt/homebrew/lib/libmpv.2.dylib, /usr/local/lib/libmpv.2.dylib, /opt/local/lib/libmpv.2.dylib, libmpv.2.dylib;
   * Linux env_override, libmpv.so.2. env_override NULL → skipped. */
  void mpv_api_candidates(const char *plugin_dir, const char *env_override, struct mpv_api_candidates *out);
  bool mpv_api_version_ok(unsigned long v);          /* v >= MPV_API_MIN_VERSION */
  /* Loads one library file, resolves every member (symbol "mpv_" + member name via a name/offsetof table),
   * checks the version. On failure err holds "<path>: <reason>" and the table stays unloaded. */
  bool mpv_api_load_path(const char *path, char *err, size_t err_size);
  /* Tries mpv_api_candidates(plugin_dir, os_getenv("OBS_MPV_LIBMPV")) in order; err accumulates one line per failed candidate. */
  bool mpv_api_load(const char *plugin_dir, char *err, size_t err_size);
  void mpv_api_unload(void);
  /* Platform install hint for log messages: Windows "libmpv-2.dll belongs next to obs-mpv.dll",
   * macOS "install mpv with: brew install mpv", Linux "install libmpv with your package manager (Debian/Ubuntu: sudo apt install libmpv2)". */
  const char *mpv_api_missing_hint(void);
  ```
- Call syntax in player code: `mpvapi.create()`, `mpvapi.command(p->mpv, cmd)`, etc. (no macros shadowing the header names).

- [ ] **Step 1: Copy headers into `include/mpv/` and write the failing `tests/test_mpv_api.c`**

```c
static void candidates_follow_platform_order(void);
/* Windows: plugin_dir "C:\\p" → count 2, [0] "C:\\p\\libmpv-2.dll", [1] "libmpv-2.dll"; env ignored.
 * macOS: env "/x/libmpv.dylib" → count 5, [0] env, [1] "/opt/homebrew/lib/libmpv.2.dylib", ..., [4] "libmpv.2.dylib"; env NULL → count 4.
 * Linux: env NULL → count 1 "libmpv.so.2"; env "/x.so" → count 2. */
static void version_gate(void);
/* mpv_api_version_ok(MPV_MAKE_VERSION(1,109)) false; (2,0) true; (2,5) true */
static void load_missing_path_reports_error(void);
/* mpv_api_load_path("./no-such-dir/libmpv-nope", err, sizeof err) false; err contains "no-such-dir/libmpv-nope"; strlen(err) > strlen(path) + 2 (a reason follows); mpvapi.create == NULL */
static void missing_hint_names_install_command(void);
/* Windows: strstr(hint, "libmpv-2.dll"); macOS: strstr(hint, "brew install mpv"); Linux: strstr(hint, "libmpv2") */
static void load_real_library_when_present(void);
/* path = <os_plugin_dir()> + OS_PATH_SEP + ("libmpv-2.dll" on Windows). If !os_file_exists(path) → printf("SKIP ...") and return (CI on macOS/Linux has no libmpv).
 * Else mpv_api_load_path(path) true; mpvapi.client_api_version() >= MPV_API_MIN_VERSION; mpvapi.error_string(0) non-NULL; mpv_api_unload(); mpvapi.create == NULL. */
```

- [ ] **Step 2: Register `test_mpv_api` (sources: `test_mpv_api.c ../src/mpv-api.c ../src/platform-win32.c ../src/platform-posix.c`, POST_BUILD copy of `libmpv-2.dll` next to it on Windows) and run the build; verify it fails**

Run: `powershell -ExecutionPolicy Bypass -File scripts\build.ps1`
Expected: FAIL, `mpv-api.h` not found.

- [ ] **Step 3: Implement `src/mpv-api.c`; route `mpv-player.c` and `smoke_player.c` through `mpvapi`; rewrite `plugin-main.c`**

`plugin-main.c`: GPL-2.0-or-later header block (template style, `obs-mpv`, `Copyright (C) 2026 Jorgel Bimbli`); `obs_module_load` resolves `os_plugin_dir` into a static buffer returned by `obs_mpv_plugin_dir()`, calls `mpv_api_load`, on failure `blog(LOG_ERROR, "[obs-mpv] libmpv not found. %s\n%s", mpv_api_missing_hint(), err)` and returns false; on success logs `[obs-mpv] plugin version %s loading (OBS %s, libmpv client API %lu.%lu)`. `obs_module_unload` calls `mpv_api_unload`.

`CMakeLists.txt` (old one, still in use): add `include/` and `src/mpv-api.c`, `src/platform-win32.c` to the plugin; drop `mpv.lib`, delay-load flags, `-static`, `--exclude-all-symbols`, the `.def`. Keep `-Wl,--exclude-all-symbols` only if the built DLL exports more than the `obs_module_*` symbols (check with `llvm-readobj --coff-exports build\obs-mpv.dll`).

- [ ] **Step 4: Build and run tests; check exports**

Run: `powershell -ExecutionPolicy Bypass -File scripts\build.ps1` then `.tools\llvm-mingw\bin\llvm-readobj.exe --coff-exports build\obs-mpv.dll | findstr Name:`
Expected: all tests pass including `load_real_library_when_present` (not skipped on this machine); exports are exactly the `obs_module_*` set plus `obs_current_module`.

- [ ] **Step 5: Smoke test as in Task 2 step 3, then commit**

```bash
git add include src/mpv-api.h src/mpv-api.c src/mpv-player.c src/plugin-main.c src/mpv-source.h tests/test_mpv_api.c tests/smoke_player.c tests/CMakeLists.txt CMakeLists.txt
git rm src/obs-mpv.def
git commit -m "feat: load libmpv at runtime through a function table; vendor the ISC client headers"
```

---

### Task 4: Audio pipe with Win32 and POSIX transports

**Files:**
- Create: `src/audio-pipe.h` (internal transport interface), `src/audio-pipe-win32.c`, `src/audio-pipe-posix.c`
- Modify: `src/mpv-audio.c` (keeps stamper, throttle, reader loop, public API; uses the transport and `platform.h`), `src/mpv-audio.h` (comment: FIFO path on POSIX)
- Modify: `tests/test_audio_pipe.c`, `tests/CMakeLists.txt`, `CMakeLists.txt` (add the two transport files and `platform-posix.c` to plugin, `test_audio_pipe`, `smoke_player`)

**Interfaces:**
- Consumes: Task 1 (`os_thread_*`, `os_atomic_add`, `os_monotonic_ns`, `os_sleep_ms`, `os_pid`).
- Produces (`src/audio-pipe.h`, internal):
  ```c
  struct audio_pipe;
  /* Creates the server endpoint and writes its path (Windows "\\.\pipe\obs-mpv-<pid>-<n>", POSIX "<TMPDIR or /tmp>/obs-mpv-<pid>-<n>.fifo"; <n> from a process-wide os_atomic_add counter). POSIX: unlink(path) before mkfifo(path, 0600). */
  struct audio_pipe *audio_pipe_create(char *path, size_t path_size);
  bool audio_pipe_connect(struct audio_pipe *p);   /* blocks until a writer is connected; false on stop or error */
  bool audio_pipe_read(struct audio_pipe *p, void *buf, size_t len, size_t *got); /* false on writer disconnect (EOF), stop or error */
  void audio_pipe_disconnect(struct audio_pipe *p); /* ready for the next connect */
  void audio_pipe_stop(struct audio_pipe *p);       /* makes blocked and future connect/read return false promptly */
  bool audio_pipe_stopped(const struct audio_pipe *p);
  void audio_pipe_destroy(struct audio_pipe *p);    /* closes handles; POSIX unlinks the FIFO */
  ```
- Win32 transport: today's `CreateNamedPipeA` / overlapped `ConnectNamedPipe` / `ReadFile` / `CancelIoEx` code moved from `mpv-audio.c` unchanged in behaviour.
- POSIX transport: `connect` = blocking `open(path, O_RDONLY)`; `read` = `poll()` on `{fifo_fd, stop_pipe_rd}` then `read()`, `0` bytes → false; `stop` = set flag, write a byte to the self-pipe, then `open(path, O_WRONLY | O_NONBLOCK)` + `close` once to release a blocked `open` (ignore `ENXIO`); `disconnect` = `close(fifo_fd)`.
- `mpv-audio.c` public API unchanged: `mpv_audio_create`, `mpv_audio_pipe_path`, `mpv_audio_set_clock`, `mpv_audio_destroy`; reader thread via `os_thread_create`; `stop_requested` → `audio_pipe_stopped`; `default_now` → `os_monotonic_ns`; destroy = `audio_pipe_stop`, `os_thread_join`, `audio_pipe_destroy`.

- [ ] **Step 1: Make `tests/test_audio_pipe.c` cross-platform and add the new checks (failing first)**

Keep the five existing tests and their assertions. Replace Win32 calls: `open_client(path)` returns an `int`-like handle wrapper: on Windows `CreateFileA` retry loop as today; on POSIX `open(path, O_WRONLY)` (blocks until the reader has connected; retry on `ENOENT` up to 200×10 ms). `write_all`, `close_client` likewise. Counters via `os_atomic_add`; `Sleep` → `os_sleep_ms`; `GetTickCount` → `os_monotonic_ns` (limits in ns). `pipe_paths_are_unique`: on Windows prefix `\\.\pipe\obs-mpv-`; on POSIX the basename starts with `obs-mpv-` and ends with `.fifo`, and `stat()` reports `S_ISFIFO`. Add:

```c
static void create_replaces_stale_fifo(void);   /* POSIX only; on Windows the function is a no-op */
/* path = "<TMPDIR or /tmp>/obs-mpv-stale-test.fifo"; fopen(path, "w") + fclose (a stale regular file);
 * audio_pipe_make_fifo(path) true; stat(path) S_ISFIFO; unlink(path). */
static void fifo_removed_after_destroy(void);   /* POSIX only: path exists while alive, stat fails after mpv_audio_destroy */
```

Add to `audio-pipe.h` for POSIX: `bool audio_pipe_make_fifo(const char *path);` (unlink + mkfifo, used by `audio_pipe_create`).

- [ ] **Step 2: Build; verify failure**

Run: `powershell -ExecutionPolicy Bypass -File scripts\build.ps1`
Expected: FAIL (missing `audio-pipe.h`).

- [ ] **Step 3: Implement the transports and slim `mpv-audio.c` down to the shared logic**

- [ ] **Step 4: Build, run tests, smoke test**

Run: `powershell -ExecutionPolicy Bypass -File scripts\build.ps1`, then `smoke_player` as in Task 2 step 3.
Expected: `test_audio_pipe: all checks passed`; smoke `SMOKE OK` with `audio_frames` growing and `first audio - first video` within a few hundred ms as before.

- [ ] **Step 5: Commit**

```bash
git add src/audio-pipe.h src/audio-pipe-win32.c src/audio-pipe-posix.c src/mpv-audio.c src/mpv-audio.h tests/test_audio_pipe.c tests/CMakeLists.txt CMakeLists.txt
git commit -m "feat: audio pipe transport for POSIX FIFOs next to the Win32 named pipe"
```

---

### Task 5: Portable yt-dlp lookup and strings

**Files:**
- Modify: `src/options.c`, `src/options.h` (doc comment), `tests/test_options.c`
- Modify: `src/mpv-source.c` (log text and file filter), `data/locale/en-US.ini` (`YtDlpPath.Tooltip`)

**Interfaces:**
- Consumes: `OS_PATH_SEP`, `OS_PATH_LIST_SEP`, `OS_YTDLP_EXE`, `os_getenv` from Task 1.
- Produces: `options_find_ytdlp` keeps its signature. Search order: `configured` (if exists) → `plugin_dir` → platform dirs → each `PATH` entry. New pure helper for tests: `size_t options_ytdlp_extra_dirs(const char **out, size_t max)` returning, in order, macOS `/opt/homebrew/bin`, `/usr/local/bin`; Linux `$HOME/.local/bin` (only when `HOME` set; store in a static buffer), `/usr/local/bin`; Windows none. Quote stripping of PATH entries stays Windows-only.

- [ ] **Step 1: Update `tests/test_options.c` (failing first)**

Make fixtures platform-specific with one macro block at the top (`P("C:\\plugin")` style helpers are fine): Windows keeps the current strings; POSIX uses `/bin/yt-dlp`-style paths, PATH `/nowhere:/tools:/also/`, `setenv` instead of `_putenv_s`, `strcmp` instead of `_stricmp` (case-sensitive filesystems). Add:

```c
static void find_ytdlp_checks_platform_dirs_before_path(void);
/* POSIX: PATH="/tools"; existing = {"/tools/yt-dlp", <extra_dirs()[0]>/yt-dlp}; find(NULL, "/plugin") → extra dir hit wins.
 * Windows: options_ytdlp_extra_dirs returns 0 and PATH hit is used. */
static void extra_dirs_match_platform(void);
/* Windows 0; macOS 2 with [0]=="/opt/homebrew/bin"; Linux 2 with [0] ending "/.local/bin" when HOME is set. */
```

- [ ] **Step 2: Build; verify `test_options` fails to compile (missing `options_ytdlp_extra_dirs`)**

- [ ] **Step 3: Implement; update strings**

`mpv-source.c`: warning text `"%s not found (setting, plugin folder, PATH); YouTube URLs will not play until it is installed"` with `OS_YTDLP_EXE`; path filter `"yt-dlp (yt-dlp.exe yt-dlp);;All Files (*.*)"`. Locale `YtDlpPath.Tooltip="Path to the yt-dlp executable, needed for YouTube URLs. Leave empty to use the copy next to the plugin, one installed by Homebrew or your package manager, or one found on PATH."`

- [ ] **Step 4: Build and run tests; commit**

```bash
git add src/options.c src/options.h tests/test_options.c src/mpv-source.c data/locale/en-US.ini
git commit -m "feat: yt-dlp lookup knows Homebrew and ~/.local/bin; platform-neutral strings"
```

---

### Task 6: Template import and new CMake build (local mingw path)

**Files:**
- Create (copied from obs-plugintemplate commit 3e7d7ac: `git clone https://github.com/obsproject/obs-plugintemplate` into the scratchpad, `git checkout 3e7d7ac`): `.github/` (whole tree), `cmake/` (whole tree), `build-aux/` (whole tree), `.clang-format`, `.gersemirc`, `CMakePresets.json`, `buildspec.json`, `LICENSE`
- Create: `cmake/local-deps.cmake`
- Modify (template files, now ours): `cmake/windows/compilerconfig.cmake`, `cmake/windows/helpers.cmake`, `CMakePresets.json`, `buildspec.json`, `.gitignore`
- Replace: `CMakeLists.txt`, `tests/CMakeLists.txt`
- Modify: `scripts/build.ps1`

**Interfaces:**
- Consumes: sources from Tasks 1–5.
- Produces: CMake option `OBS_MPV_LOCAL_DEPS` (path; empty = template path); preset `windows-mingw` (binaryDir `${sourceDir}/build_mingw`, generator Ninja, `CMAKE_BUILD_TYPE=RelWithDebInfo`, `BUILD_TESTING=ON`, `OBS_MPV_LOCAL_DEPS=${sourceDir}/deps`, `CMAKE_C_COMPILER=${sourceDir}/.tools/llvm-mingw/bin/x86_64-w64-mingw32-clang.exe`, `CMAKE_RC_COMPILER=${sourceDir}/.tools/llvm-mingw/bin/x86_64-w64-mingw32-windres.exe`); custom target `obs-mpv-tests` depending on `test_options test_audio_pipe test_platform test_mpv_api` (Task 10's CI step builds it).
- `buildspec.json`: template content with name/displayName `obs-mpv`, version `0.1.0`, author/website/email/bundleId from Global Constraints; obs-studio/prebuilt/qt6 entries untouched. (`libmpv` and `yt-dlp` entries come in Task 7.)
- `.gitignore`: template's whitelist plus `!/tests`, `!/scripts`, `!/docs`, `!/include`, `!/data`; everything else at root stays ignored (`deps/`, `.tools/`, `build*/`, `.deps/`, `release/`).

- [ ] **Step 1: Copy the template files listed above; set `buildspec.json` identity; write `.gitignore`**

- [ ] **Step 2: Write `CMakeLists.txt`**

```cmake
cmake_minimum_required(VERSION 3.28...3.30)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)
project(${_name} VERSION ${_version} LANGUAGES C)
set(OBS_MPV_LOCAL_DEPS "" CACHE PATH "deps/ layout prepared by scripts/setup-deps.ps1; bypasses the obs-deps bootstrap")
include(compilerconfig)
if(OBS_MPV_LOCAL_DEPS)
  include(local-deps)        # cmake/local-deps.cmake
else()
  include(defaults)
endif()
include(helpers)
add_library(${CMAKE_PROJECT_NAME} MODULE)
if(NOT TARGET OBS::libobs)
  find_package(libobs REQUIRED)
endif()
target_sources(... src/plugin-main.c src/options.c src/mpv-api.c src/mpv-audio.c src/mpv-player.c src/mpv-source.c
               src/platform-win32.c src/platform-posix.c src/audio-pipe-win32.c src/audio-pipe-posix.c)
target_include_directories(... PRIVATE include src)
target_compile_definitions(... PRIVATE OBS_MPV_VERSION="${PROJECT_VERSION}")
target_link_libraries(... PRIVATE OBS::libobs)
if(NOT WIN32)
  find_package(Threads REQUIRED)
  target_link_libraries(... PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
endif()
if(OS_WINDOWS) include(libmpv) endif()            # Task 7
include(CTest)
if(BUILD_TESTING) add_subdirectory(tests) endif()
set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
```

`cmake/local-deps.cmake`: `add_library(OBS::libobs UNKNOWN IMPORTED)` with `IMPORTED_LOCATION ${OBS_MPV_LOCAL_DEPS}/lib/obs.lib` and `INTERFACE_INCLUDE_DIRECTORIES ${OBS_MPV_LOCAL_DEPS}/obs-studio/libobs;${OBS_MPV_LOCAL_DEPS}/include`; fatal error naming `scripts/setup-deps.ps1` if `obs.lib` or `libobs/obs.h` is missing; default `CMAKE_INSTALL_PREFIX` to `${CMAKE_BINARY_DIR}/install`; `add_compile_definitions(_WIN32_WINNT=0x0A00)`.

`tests/CMakeLists.txt`: four test executables (sources as in Tasks 1–4, all four `platform-*.c`/`audio-pipe-*.c` files listed; the `#ifdef` guards make the foreign-OS files empty), `add_test` for each (`audio_pipe` TIMEOUT 30), `add_custom_target(obs-mpv-tests DEPENDS ...)`, `smoke_player` linking `OBS::libobs` (not a test), POST_BUILD copy of `libmpv-2.dll` on Windows from `${OBS_MPV_LIBMPV_DLL}` when that variable is set (Task 7 sets it). Non-Windows tests link `Threads::Threads` and `${CMAKE_DL_LIBS}`.

- [ ] **Step 3: Guard the Windows template modules for clang/mingw**

`cmake/windows/compilerconfig.cmake`: wrap the SDK-version check in `if(CMAKE_GENERATOR MATCHES "Visual Studio")`; wrap the MSVC `add_compile_options`, `add_compile_definitions(... $<CONFIG>...)` and `add_link_options` blocks in `if(MSVC)`; in the `else()` branch add `add_compile_options(${_obs_clang_c_options})` and `add_compile_definitions(UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)`. `cmake/windows/helpers.cmake`: wrap `$<TARGET_PDB_FILE:...>` install and copy in `if(MSVC)`; keep the `.rc` for MSVC; if windres rejects the generated `.rc`, wrap the `configure_file` and `target_sources` lines for it in `if(MSVC)`.

- [ ] **Step 4: Rewrite `scripts/build.ps1`**

Same parameters (`-Clean`, `-Config`, `-NoTests`); puts `.tools\Scripts` and llvm-mingw `bin` on PATH; runs `cmake --preset windows-mingw -DCMAKE_BUILD_TYPE=$Config -DBUILD_TESTING=...`, `cmake --build build_mingw`, `ctest --test-dir build_mingw --output-on-failure`, then `cmake --install build_mingw` (prefix defaults to `build_mingw\install`) and prints the install dir. Remove the old `build/` directory handling (`-Clean` removes `build_mingw`).

- [ ] **Step 5: Configure, build, test, install locally**

Run: `powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean`
Expected: configure succeeds without downloading obs-deps; all four tests pass; `build_mingw\install\obs-mpv\bin\64bit\obs-mpv.dll` and `build_mingw\install\obs-mpv\data\locale\en-US.ini` exist.

- [ ] **Step 6: Commit**

```bash
git add .github cmake build-aux .clang-format .gersemirc CMakePresets.json buildspec.json LICENSE .gitignore CMakeLists.txt tests/CMakeLists.txt scripts/build.ps1
git commit -m "build: adopt obs-plugintemplate with a windows-mingw preset for local builds"
```

---

### Task 7: libmpv and yt-dlp for the Windows package

**Files:**
- Create: `cmake/windows/libmpv.cmake`
- Modify: `buildspec.json` (new entries), `tests/CMakeLists.txt` (uses `OBS_MPV_LIBMPV_DLL`), `scripts/setup-deps.ps1`, `scripts/install.ps1`

**Interfaces:**
- Consumes: Task 6 build.
- Produces: cache variables `OBS_MPV_LIBMPV_DLL` and `OBS_MPV_YTDLP_EXE` (absolute paths inside `.deps/`); install rules placing both in `obs-mpv/bin/64bit`.
- `buildspec.json` additions (top level `"mirrorBaseUrl": "https://github.com/jbimbl1/mpv-source-obs-plugin/releases/download/deps-<YYYYMMDD>"` and under `dependencies`):
  ```json
  "libmpv": {
    "version": "<shinchiro release tag, e.g. 20261130>",
    "label": "libmpv (shinchiro/mpv-winbuild-cmake)",
    "file": "mpv-dev-x86_64-<tag>-git-<hash>.7z",
    "upstreamUrl": "https://github.com/shinchiro/mpv-winbuild-cmake/releases/download/<tag>/<file>",
    "hashes": { "windows-x64": "<sha256 of the 7z>" }
  },
  "yt-dlp": {
    "version": "<yt-dlp release tag>",
    "label": "yt-dlp",
    "file": "yt-dlp.exe",
    "upstreamUrl": "https://github.com/yt-dlp/yt-dlp/releases/download/<tag>/yt-dlp.exe",
    "hashes": { "windows-x64": "<sha256 from that release's SHA2-256SUMS>" }
  }
  ```
  Pick the newest shinchiro release and the newest yt-dlp release at execution time; compute the 7z hash with `Get-FileHash` after downloading; `mirrorBaseUrl` date = today.
- `libmpv.cmake`: for each entry, download `${mirrorBaseUrl}/${file}` then `${upstreamUrl}` into `.deps/<file>` with `file(DOWNLOAD ... EXPECTED_HASH SHA256=... STATUS ...)`, stopping at the first success; fatal error listing both URLs otherwise. Extract the 7z into `.deps/libmpv-<version>/` with `file(ARCHIVE_EXTRACT)`; if `libmpv-2.dll` is not present afterwards, `find_program(_7z NAMES 7z 7za 7zr HINTS "${CMAKE_SOURCE_DIR}/.tools" "C:/Program Files/7-Zip")` and `execute_process(${_7z} x -y -o<dir> <archive>)`. Set the two cache variables; `install(FILES ... DESTINATION ${CMAKE_PROJECT_NAME}/bin/64bit)`; also copy both into `rundir/$<CONFIG>` next to the DLL (same POST_BUILD pattern the template uses).
- `scripts/setup-deps.ps1`: drops the libmpv and yt-dlp sections and `New-ImportLib` for mpv; keeps venv, llvm-mingw, obs-studio sparse clone, `obsconfig.h`, `obs.lib`. Header comment updated.
- `scripts/install.ps1`: copies `build_mingw\install\obs-mpv\*` recursively to `%ProgramData%\obs-studio\plugins\obs-mpv` (keeps elevation, `-Uninstall`, legacy cleanup); `-WithYtDlp` still downloads the newest yt-dlp over the installed copy.

- [ ] **Step 1: Fill `buildspec.json`; write `cmake/windows/libmpv.cmake`; wire `tests/CMakeLists.txt`; update the two scripts**

- [ ] **Step 2: Verify the hash check rejects a tampered hash**

Temporarily change one hex digit of the yt-dlp hash, run `scripts\build.ps1 -Clean`.
Expected: configure fails naming both URLs. Restore the hash.

- [ ] **Step 3: Full local build**

Run: `powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean`
Expected: `.deps/` holds the 7z and the exe; `build_mingw\install\obs-mpv\bin\64bit\` holds `obs-mpv.dll`, `libmpv-2.dll`, `yt-dlp.exe`; `test_mpv_api` runs `load_real_library_when_present` (not skipped).

- [ ] **Step 4: Install into OBS and check once (user's machine, OBS closed)**

Run: `powershell -ExecutionPolicy Bypass -File scripts\install.ps1`, start OBS, add an "mpv Media" source with a YouTube URL.
Expected: plays with audio; OBS log has `[obs-mpv] plugin version 0.1.0 loading (OBS 32.2.2, libmpv client API 2.x)`.

- [ ] **Step 5: Commit**

```bash
git add buildspec.json cmake/windows/libmpv.cmake tests/CMakeLists.txt scripts/setup-deps.ps1 scripts/install.ps1
git commit -m "build: pinned, hash-checked libmpv and yt-dlp for the Windows package"
```

---

### Task 8: Formatting to the template's checks

**Files:**
- Modify: every file under `src/`, `tests/` (clang-format 19.1.x with the template `.clang-format`), every `CMakeLists.txt` and `cmake/*.cmake` we wrote (gersemi, `.gersemirc`)

- [ ] **Step 1: Install the tools into the venv**

Run: `.tools\Scripts\python.exe -m pip install "clang-format==19.1.*" gersemi`
Expected: `.tools\Scripts\clang-format.exe --version` prints 19.1.x.

- [ ] **Step 2: Format and verify no behaviour change**

Run: `.tools\Scripts\clang-format.exe -i src\*.c src\*.h tests\*.c` (the vendored `include/mpv/*.h` are excluded; add `include/` to `.clang-format-ignore`), `.tools\Scripts\gersemi.exe -i CMakeLists.txt tests\CMakeLists.txt cmake\local-deps.cmake cmake\windows\libmpv.cmake`, then `scripts\build.ps1`.
Expected: build and tests pass; `clang-format --dry-run --Werror` over the same files prints nothing.

- [ ] **Step 3: Commit**

```bash
git add -A src tests CMakeLists.txt cmake .clang-format-ignore
git commit -m "style: apply clang-format and gersemi from the plugin template"
```

---

### Task 9: README and docs

**Files:**
- Replace: `README.md`
- Modify: `docs/superpowers/specs/2026-11-09-obs-mpv-source-design.md` (one line at the top: superseded in part by the 2026-12-01 design for platforms and packaging)

- [ ] **Step 1: Write the README in the spec's order (5.5)**

Sections and exact facts: title and one-paragraph pitch (kept); **Requirements** (OBS 31+; Windows 10/11 x64, macOS 12+ Apple Silicon or Intel, Ubuntu 24.04 x86_64 with the obsproject PPA); **Install** with three subsections: Windows (download `obs-mpv-<version>-windows-x64.zip` from `https://github.com/jbimbl1/mpv-source-obs-plugin/releases/latest`, extract so that `C:\ProgramData\obs-studio\plugins\obs-mpv\bin\64bit\obs-mpv.dll` exists, restart OBS), macOS (`brew install mpv yt-dlp`; download the `.pkg`; the package is not signed, so right-click it and choose Open, then Open again; it installs `obs-mpv.plugin` into `~/Library/Application Support/obs-studio/plugins`), Linux (`sudo add-apt-repository ppa:obsproject/obs-studio && sudo apt update && sudo apt install obs-studio libmpv2 yt-dlp`, then `sudo apt install ./obs-mpv-<version>-x86_64-linux-gnu.deb`; other distros: build from source below; Flatpak/Snap OBS cannot load it); **Usage** and **Tips** (kept from today's README, minus Windows-only wording); **Updating yt-dlp** (Windows: replace `yt-dlp.exe` in the plugin folder or point the source's "yt-dlp executable" setting at a newer copy; macOS `brew upgrade yt-dlp`; Linux package manager or `pipx upgrade yt-dlp`); **Building** (prerequisites per OS as the template README lists; `cmake --preset windows-x64|macos|ubuntu-x86_64`, `cmake --build --preset ...`; "Windows without Visual Studio": `scripts\setup-deps.ps1` then `scripts\build.ps1`, then `scripts\install.ps1`); **How it works** (kept, plus: libmpv is loaded at runtime, bundled on Windows, Homebrew/distro elsewhere; Windows libmpv comes from shinchiro/mpv-winbuild-cmake release `<tag>`, whose source is at that tag); **Known limitations** (CPU rendering; audio-only lead; settings restart playback; macOS and Linux builds compile and pass unit tests in CI but have not yet been run inside OBS; Flatpak/Snap unsupported; Linux x86_64 only; macOS package unsigned); **Logs**; **License** (GPL-2.0-or-later; mpv headers ISC).

- [ ] **Step 2: Commit**

```bash
git add README.md docs/superpowers/specs/2026-11-09-obs-mpv-source-design.md
git commit -m "docs: install-from-releases README for Windows, macOS and Linux"
```

---

### Task 10: CI test step and dependency mirror workflow

**Files:**
- Modify: `.github/workflows/build-project.yaml`
- Create: `.github/workflows/mirror-deps.yaml`

**Interfaces:**
- Consumes: `obs-mpv-tests` target (Task 6), `buildspec.json` entries (Task 7).
- Produces: a step `Run Unit Tests 🧪` in each of the three jobs, placed after `Build Plugin 🧱`: builds the test target then runs ctest.
  - macOS (zsh): `cmake --build build_macos --config ${{ needs.check-event.outputs.config }} --target obs-mpv-tests && ctest --test-dir build_macos -C ${{ needs.check-event.outputs.config }} --output-on-failure`
  - Ubuntu (bash): `cmake --build build_x86_64 --target obs-mpv-tests && ctest --test-dir build_x86_64 --output-on-failure`
  - Windows (pwsh): `cmake --build build_x64 --config ${{ needs.check-event.outputs.config }} --target obs-mpv-tests; ctest --test-dir build_x64 -C ${{ needs.check-event.outputs.config }} --output-on-failure`
- `mirror-deps.yaml`: `on: workflow_dispatch`; `permissions: contents: write`; `runs-on: ubuntu-24.04`; steps: checkout; with `jq` read `mirrorBaseUrl` (tag = last path segment) and, for `libmpv` and `yt-dlp`, `file`, `upstreamUrl`, `hashes["windows-x64"]`; `curl -fL -o "$file" "$upstreamUrl"`; `echo "$hash  $file" | sha256sum -c`; `gh release view "$tag" || gh release create "$tag" --title "Dependencies $tag" --notes "<one line per file: name, version, upstream URL; note that the shinchiro tag is where the libmpv source lives>"`; `gh release upload "$tag" <files> --clobber` (env `GH_TOKEN: ${{ github.token }}`).

- [ ] **Step 1: Add the test steps and the workflow**

- [ ] **Step 2: Validate the YAML locally**

Run: `.tools\Scripts\python.exe -c "import yaml,sys;[yaml.safe_load(open(f)) for f in sys.argv[1:]]" .github\workflows\build-project.yaml .github\workflows\mirror-deps.yaml` (install `pyyaml` into the venv if missing).
Expected: no exception.

- [ ] **Step 3: Commit**

```bash
git add .github/workflows/build-project.yaml .github/workflows/mirror-deps.yaml
git commit -m "ci: run unit tests on all platforms; workflow to mirror pinned Windows dependencies"
```

---

### Task 11: First push and CI green on all three platforms

**Files:** whatever CI reveals (most likely `src/platform-posix.c`, `src/audio-pipe-posix.c`, warning fixes, `cmake/*`).

- [ ] **Step 1: Push**

Run: `git push -u origin main` (Git will prompt for GitHub credentials in a browser window; the user completes that). Then open `https://github.com/jbimbl1/mpv-source-obs-plugin/actions` in the built-in browser.

- [ ] **Step 2: Iterate until the `Push` workflow is green**

For each failing job, read the log in the browser, fix locally, run `scripts\build.ps1`, commit with a `fix:` message naming the platform, push. Typical items: POSIX compile errors (never compiled locally), `-Werror` warnings under GCC/Apple clang/MSVC, `check-format` findings, the macOS codesign step with no secrets (if it fails, add `if: ${{ secrets.MACOS_SIGNING_APPLICATION_IDENTITY != '' }}` to the codesign steps as the spec allows), 7z extraction on the Windows runner.
Expected: `check-format`, `Build for macOS`, `Build for Ubuntu`, `Build for Windows` all green, each with `Run Unit Tests` passing (`test_mpv_api` reports SKIP for the real-library case on macOS/Linux).

- [ ] **Step 3: Ask the user to run the mirror**

Tell the user to open Actions → `Mirror dependencies` → Run workflow. Afterwards verify `https://github.com/jbimbl1/mpv-source-obs-plugin/releases/tag/deps-<date>` lists the 7z and `yt-dlp.exe`, then re-run the Push workflow (Re-run all jobs) and confirm the Windows configure log says it downloaded from the mirror URL.

---

### Task 12: Verify the CI-built Windows package in OBS

- [ ] **Step 1: Download the Windows artifact from the latest green run**

From the run's Artifacts section, download `obs-mpv-0.1.0-windows-x64-<hash>`; it contains `obs-mpv-0.1.0-windows-x64.zip`.

- [ ] **Step 2: Install it the way a user would**

Close OBS. Remove `C:\ProgramData\obs-studio\plugins\obs-mpv`. Extract the zip so that `C:\ProgramData\obs-studio\plugins\obs-mpv\bin\64bit\obs-mpv.dll` exists. Start OBS, add an "mpv Media" source with a YouTube URL and with a local file.
Expected: both play with audio; media controls work; OBS log shows the version line from Task 3 and `using yt-dlp at C:\ProgramData\...\yt-dlp.exe`. If this fails while the mingw build works, the difference is MSVC-specific; fix, push, repeat Task 11 step 2.

---

### Task 13: Release 0.1.0

- [ ] **Step 1: Tag and push**

Run: `git tag 0.1.0 && git push origin 0.1.0`
Expected: the Push workflow runs for the tag with `config: Release`, then `Create Release` produces a draft at `https://github.com/jbimbl1/mpv-source-obs-plugin/releases` containing `obs-mpv-0.1.0-windows-x64.zip`, `obs-mpv-0.1.0-macos-universal.pkg`, `obs-mpv-0.1.0-x86_64-linux-gnu.deb`, its `.ddeb`, `obs-mpv-0.1.0-source.tar.xz`, and a checksums body.

- [ ] **Step 2: Hand over**

Tell the user: the draft is ready for review; publishing it is their click; macOS and Linux packages are untested inside OBS and the release notes should say so (suggest a short notes text: what it is, the three install lines, the two caveats).

---

## Self-review notes

- Spec coverage: 5.1 → Task 6; 5.2 build → Tasks 6, 7, 10; 5.3 platform/api/audio/options/plugin-main/locale/tests → Tasks 1–5; 5.4 scripts → Tasks 6, 7; 5.5 README → Task 9; 5.6 publishing → Tasks 11–13; formatting → Task 8; mirror → Tasks 7, 10, 11.
- Names used consistently: `mpvapi`, `mpv_api_load/_path/_unload/_candidates/_version_ok/_missing_hint`, `audio_pipe_*`, `os_*`, `OBS_MPV_LOCAL_DEPS`, `OBS_MPV_LIBMPV_DLL`, `OBS_MPV_YTDLP_EXE`, `obs-mpv-tests`, preset `windows-mingw`, build dir `build_mingw`.
- Review Focus items 1–5 each have a named test in Tasks 1, 3, 4, 5.
