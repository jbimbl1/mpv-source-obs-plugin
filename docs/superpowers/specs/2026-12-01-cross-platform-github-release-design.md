# obs-mpv: cross-platform builds and GitHub releases

Date: 2026-12-01
Status: approved 2026-12-01
Builds on: `2026-11-09-obs-mpv-source-design.md` (the plugin itself)

## 1. Intent

Put obs-mpv on GitHub so that a person on Windows, macOS or Linux can open the
Releases page, download the package for their system, install it, and add an
"mpv Media" source to OBS without building anything. Every push builds on all
three systems; pushing a version tag produces the release packages.

Today the plugin is Windows-only, has no license file, no remote, and a build
that needs an installed OBS on the build machine (so it cannot run on a CI
runner).

## 2. Goals, non-goals, anti-goals

Goals

- One repository on GitHub with CI that builds Windows, macOS and Ubuntu on
  every push and attaches packages to a draft release on every version tag.
- Windows package works with nothing else installed: libmpv and yt-dlp ship
  inside it.
- macOS and Linux packages work after the user installs mpv and yt-dlp from
  Homebrew or their distro.
- The existing local build on this machine (llvm-mingw, no Visual Studio)
  keeps working, because that is how the plugin is tested in OBS here.
- Unit tests run in CI on all three systems.
- A README that starts with "download this, put it here" per system.

Non-goals

- Code signing or notarization on macOS (decided: skipped). Mac users
  right-click the .pkg and choose Open.
- Bundling libmpv on macOS or Linux.
- Flatpak or Snap builds of the plugin (those OBS builds cannot load host
  libraries anyway).
- Linux arm64 packages, 32-bit anything.
- A Windows installer .exe. The zip is extracted into the OBS plugin folder.
- Testing the plugin inside OBS on macOS or Linux: CI confirms it compiles and
  the unit tests pass; the first in-OBS run on those systems is a user's.
- A Linux binary tarball for non-Ubuntu distros, or a .deb that installs on
  stock Ubuntu's OBS 30 (see 5.2: the .deb targets the obsproject PPA).

Anti-goals (would make this a failure even if it "works")

- Breaking the Windows behaviour that already works (audio timing, media
  controls, yt-dlp lookup).
- A CI that only passes with repository secrets configured.
- Downloads in CI without hash checks (supply-chain exposure for every user
  who installs a release).

## 3. Constraints

- libobs is GPL-2.0; the Windows build ships a GPL libmpv. The repository
  license is **GPL-2.0-or-later** (LICENSE file, header note in `plugin-main.c`).
- The mpv client headers (`client.h`, `render.h`, `render_gl.h`,
  `stream_cb.h`) are ISC-licensed and are vendored into the repo so no
  platform needs mpv development files at build time.
- This machine has no usable MSVC. CI builds Windows with MSVC (template
  default); local builds use llvm-mingw. The code and CMake must compile
  under MSVC, clang (mingw and Apple) and GCC, with warnings as errors in CI.
- OBS loads third-party plugins from: Windows
  `%ProgramData%\obs-studio\plugins\<name>\bin\64bit`, macOS
  `~/Library/Application Support/obs-studio/plugins/<name>.plugin`, Linux
  `/usr/lib/<triplet>/obs-plugins/<name>.so` (deb) or
  `~/.config/obs-studio/plugins/<name>/bin/64bit/<name>.so` (manual).
- GUI apps on macOS get a minimal PATH (`/usr/bin:/bin:/usr/sbin:/sbin`), so
  Homebrew's `yt-dlp` and `libmpv` are not found by name; the plugin must look
  in Homebrew's prefixes explicitly.
- No GitHub CLI on this machine; the user creates the empty repository on
  github.com and gives its URL.

## 4. Approaches considered

1. **Rebase on the official obs-plugintemplate** (chosen). The template
   (obsproject/obs-plugintemplate, commit 3e7d7ac, 2025-12-09) provides
   CMake modules, presets, and GitHub Actions that build on windows-2022,
   macos-15 and ubuntu-24.04, build libobs from source with prebuilt
   obs-deps, and package zip / pkg / deb plus a draft release on tags. We add
   libmpv handling, our sources and tests, and a local-deps bypass. Cost:
   the template's CMake is heavier than ours and formatted by gersemi and
   clang-format checks that we keep.
2. **Hand-written GitHub Actions over the current CMake.** Smaller diff, but
   it re-creates the template's libobs bootstrap, the macOS bundle layout
   and pkg creation, and the deb packaging by hand, and then drifts from
   what OBS expects. Rejected.
3. **Windows-only release with "build it yourself" on other systems.**
   Does not meet the request. Rejected.

For libmpv on macOS/Linux: **load the system library at runtime** (chosen)
versus bundling it. Bundling on macOS means shipping ~60 Homebrew dylibs
rewired with install_name_tool, all unsigned; on Linux it fights the distro.
Rejected.

## 5. Design

### 5.1 Repository layout

Template files adopted as-is unless noted (they become ours to edit):

```
.github/            workflows (push, pr-pull, dispatch, build-project,
                    check-format), actions, scripts
cmake/              common/, windows/, macos/, linux/ modules
build-aux/          format helpers
buildspec.json      name, version, author, website, email, bundleId,
                    dependency versions + sha256 (obs-studio, obs-deps, qt6
                    untouched) plus two new entries: libmpv (Windows) and
                    yt-dlp (Windows)
CMakeLists.txt      ours, written against the template's helpers
CMakePresets.json   template presets plus a "windows-mingw" preset for the
                    local path
.clang-format, .gersemirc, .gitignore (whitelist extended with tests/,
scripts/, docs/, include/), LICENSE (GPL-2.0-or-later), README.md
include/mpv/        vendored mpv client headers (ISC)
src/                plugin sources (see 5.3)
data/locale/en-US.ini
tests/              unit tests + smoke_player
scripts/            local Windows path: setup-deps.ps1, build.ps1, install.ps1
docs/superpowers/   specs and plans
```

`buildspec.json`: name `obs-mpv`, displayName `obs-mpv`, version `0.1.0`,
bundleId `com.jbimbl1.obs-mpv`, author `Jorgel Bimbli`, website
`https://github.com/jbimbl1/mpv-source-obs-plugin`, email
`144051022+jbimbl1@users.noreply.github.com` (user-supplied 2026-12-01).
The repository is `jbimbl1/mpv-source-obs-plugin`; the plugin, its binaries
and its install folder keep the name `obs-mpv`.

### 5.2 Build system

`CMakeLists.txt` (shape, not literal):

- bootstrap, project, then either the template path
  (`compilerconfig`, `defaults`, `helpers`, `find_package(libobs)`) or, when
  `OBS_MPV_LOCAL_DEPS=<dir>` is set, a `cmake/local-deps.cmake` that creates
  an imported `OBS::libobs` from the `deps/` layout `setup-deps.ps1`
  produces (headers from the sparse obs-studio clone, generated
  `obsconfig.h`, `obs.lib` import library) and skips the obs-deps download.
  The Windows `compilerconfig.cmake` MSVC-only flags and the Windows SDK
  version check are guarded with `if(MSVC)` so the mingw preset configures.
- `add_library(obs-mpv MODULE)` with the sources in 5.3, include
  `include/` (vendored mpv headers), `set_target_properties_plugin`.
- Windows only: `cmake/windows/libmpv.cmake` reads the `libmpv` and
  `yt-dlp` entries of `buildspec.json`. Each entry has a `version`, a
  `sha256`, a `mirrorUrl` (a release of *this* repository, tag
  `deps-<version>`) and an `upstreamUrl` (the shinchiro
  `mpv-winbuild-cmake` asset, or the yt-dlp release asset). The download
  tries the mirror first and falls back to upstream; both are checked
  against the same hash with `file(DOWNLOAD ... EXPECTED_HASH)`. It then
  extracts the `mpv-dev-x86_64-*.7z` (CMake's `file(ARCHIVE_EXTRACT)`; if
  that cannot read the archive, `7z` from PATH, which GitHub runners have)
  and adds `install(FILES libmpv-2.dll yt-dlp.exe DESTINATION
  obs-mpv/bin/64bit)`. No import library is needed anywhere (see 5.3,
  function table).

  Why a mirror: shinchiro keeps only the newest ~30 daily releases, so a
  pinned upstream asset disappears about a month after it is published and
  every later Windows CI run would fail. A workflow
  `.github/workflows/mirror-deps.yaml` (manual "Run workflow" button)
  reads `buildspec.json`, downloads the upstream assets, verifies the
  hashes and creates or updates the `deps-<version>` release holding them.
  The release notes name the exact upstream shinchiro tag, which is where
  the corresponding source for the redistributed GPL libmpv build lives;
  the README repeats that link. `scripts/setup-deps.ps1` reads the same
  pinned entries so the locally installed DLL is the one the release ships.
- Linux only: `CPACK_DEBIAN_PACKAGE_DEPENDS "libmpv2"`,
  `CPACK_DEBIAN_PACKAGE_RECOMMENDS "yt-dlp"` (shlibdeps cannot see a
  dlopen'ed library). shlibdeps stays on, so the .deb also depends on the
  `libobs0` the CI built against, which comes from the obsproject PPA. The
  supported Linux target is therefore **Ubuntu 24.04 with OBS from
  `ppa:obsproject/obs-studio`**; the README says so and tells stock-Ubuntu
  users to add the PPA. (A plugin compiled against newer libobs headers
  may be refused by an older OBS because `obs_source_info` grows between
  versions, so building against the PPA's OBS and depending on it is the
  honest choice.)
- Minimum OBS everywhere is 31: the template pins obs-studio 31.1.1 for
  the Windows and macOS builds and those pins are kept.
- `include(CTest)`; `tests/CMakeLists.txt` builds `test_options` and
  `test_audio_pipe` (no libobs, no libmpv) and registers them with ctest;
  `smoke_player` links `OBS::libobs` and is built but not registered.
- Presets: template's `windows-x64`, `macos`, `ubuntu-x86_64` and the `-ci`
  variants unchanged; new `windows-mingw` preset (Ninja, clang from
  `.tools/llvm-mingw`, `OBS_MPV_LOCAL_DEPS=${sourceDir}/deps`,
  `BUILD_TESTING=ON`) used by `scripts/build.ps1`.

CI (`.github/workflows/build-project.yaml`): template jobs unchanged except
one added step per job after "Build Plugin": run `ctest` on the build
directory (`--build-config` for the multi-config generators) with
`--output-on-failure`. The macOS codesign action must behave with no
secrets set (ad-hoc identity `-`); the builder verifies this on the first
CI run and, if it fails, makes the codesign steps conditional on the secret
being present.

Release: template's `push.yaml` as-is. Pushing tag `0.1.0` creates a draft
release named `obs-mpv 0.1.0` with
`obs-mpv-0.1.0-windows-x64.zip`, `obs-mpv-0.1.0-macos-universal.pkg`,
`obs-mpv-0.1.0-x86_64-linux-gnu.deb` (plus its `.ddeb` debug symbols), the
source `.tar.xz`, and a checksums list in the body. The template does not
produce a Linux binary tarball on tag pushes and we do not add one: other
distros build from source (see README). The user publishes the draft.

Formatting: sources are reformatted once with the template's
`.clang-format` (OBS style) and CMake files with gersemi, so `check-format`
passes.

### 5.3 Source changes

`src/platform.h` + `platform-win32.c` / `platform-posix.c`: the only files
that include `<windows.h>` or `<pthread.h>`. Provide:

- thread create/join; mutex; event (manual- and auto-reset, wait with
  timeout); atomic counter increment; monotonic nanoseconds; current pid;
  `os_plugin_dir()` (GetModuleFileName / `dladdr`); `os_dlopen`,
  `os_dlsym`, `os_dlclose`; `os_file_exists`; the executable name of
  yt-dlp (`yt-dlp.exe` / `yt-dlp`); path separator.

`src/mpv-api.h` + `mpv-api.c`: a function table of every libmpv entry point
the plugin uses (create, initialize, set_option_string, set_property,
get_property if needed, command, observe_property, wait_event, wakeup,
terminate_destroy, error_string, request_log_messages, client_api_version,
render_context_create/free/render/update/set_update_callback). An X-macro
lists the names once; `mpv_api_load()` opens the library and resolves each
name, failing with the first missing symbol in the log. Player code calls
through the table (the builder chooses the call syntax; a short macro per
function is fine). Library search order:

- Windows: `<plugin dir>\libmpv-2.dll`, then `libmpv-2.dll` on the normal
  search path (as today).
- macOS: `$OBS_MPV_LIBMPV` if set, `/opt/homebrew/lib/libmpv.2.dylib`,
  `/usr/local/lib/libmpv.2.dylib`, `/opt/local/lib/libmpv.2.dylib`,
  then `libmpv.2.dylib`.
- Linux: `$OBS_MPV_LIBMPV` if set, then `libmpv.so.2`.

After loading, `mpv_client_api_version()` must be >= 2.0 (mpv 0.35+); older
logs an error and the module fails to load. The log line on failure names
what to install (`brew install mpv` / `apt install libmpv2`) and the paths
tried. Delay-load flags and `obs-mpv.def` go away; exports rely on
`MODULE_EXPORT` plus hidden visibility.

`src/mpv-audio.c`: the Windows named-pipe server becomes a platform-split
implementation with the same contract (connect, read whole frames until the
writer disconnects, disconnect, repeat; stop at any time; sample-clock
timestamps anchored per connection; 2 s lead throttle). POSIX version:
`mkfifo` at `<tmpdir>/obs-mpv-<pid>-<n>.fifo`; "connect" is a blocking
`open(O_RDONLY)`; the read loop `poll()`s on the FIFO and a self-pipe so
stop is prompt; `read()==0` is the writer's disconnect; `destroy` sets the
stop flag, writes to the self-pipe, and opens the FIFO's write end
non-blocking once to release a blocked `open`, then joins and unlinks the
FIFO. `mpv_audio_pipe_path()` returns the FIFO path for `ao-pcm-file`.
Pure OS-API code with no libobs so `test_audio_pipe` keeps running without
OBS.

`src/mpv-player.c`, `src/mpv-source.c`: Win32 threads, events and
CRITICAL_SECTION replaced with the platform layer; no other logic changes.

`src/options.c`: yt-dlp lookup becomes: configured path, then next to the
plugin, then platform extra dirs (macOS `/opt/homebrew/bin`,
`/usr/local/bin`; Linux `~/.local/bin`, `/usr/local/bin`), then each PATH
entry; executable name and separator from the platform layer. Tests cover
the new order with the injectable file-exists hook.

`src/plugin-main.c`: template-style license header; loads the mpv API table
instead of `LoadLibrary`; logs plugin version, OBS version and libmpv
version.

`data/locale/en-US.ini`: strings that say `yt-dlp.exe` or mention Windows
paths become platform-neutral.

`tests/test_audio_pipe.c`: the writer side uses the platform layer (open the
pipe/FIFO for writing, write, close); same assertions. `smoke_player.c`
uses the platform layer and the API table so it builds everywhere; stays
manual.

### 5.4 Local Windows path (this machine)

`scripts/setup-deps.ps1` keeps fetching llvm-mingw, cmake/ninja, the sparse
obs-studio checkout, `obsconfig.h`, `obs.lib`, libmpv (for the DLL to
install) and yt-dlp; it no longer needs to generate `mpv.lib`.
`scripts/build.ps1` configures with the `windows-mingw` preset and runs
ctest. `scripts/install.ps1` copies from the build's install/rundir layout
(`obs-mpv/bin/64bit`, `obs-mpv/data`) instead of hard-coded files.

### 5.5 README

Order: what it is; Install (Windows: download zip, extract into
`%ProgramData%\obs-studio\plugins`; macOS: `brew install mpv yt-dlp`,
download pkg, right-click, Open; Linux: Ubuntu 24.04 with the obsproject PPA,
`sudo apt install libmpv2 yt-dlp`, `sudo apt install ./obs-mpv-*.deb`;
other distros build from source with the `ubuntu-x86_64` preset against
their `libobs` dev package); Usage and tips (kept); Updating yt-dlp per system; Building
(the three presets; the llvm-mingw path as "Windows without Visual
Studio"); How it works; Known limitations (now including: macOS/Linux
not yet tested in OBS, Flatpak OBS unsupported, Linux x86_64 only).

### 5.6 Publishing steps

Supplied by the user before the first push (they end up inside tagged
packages): repository `https://github.com/jbimbl1/mpv-source-obs-plugin.git`,
commits authored as `144051022+jbimbl1@users.noreply.github.com` (set as
this checkout's `user.email`), author name `Jorgel Bimbli`.

1. `buildspec.json` and README are filled in with the values above.
2. `git remote add origin`, push `main`; the push workflow runs (Windows
   fetches libmpv from upstream this first time); fix anything CI finds.
3. User presses "Run workflow" on `mirror-deps` once; the `deps-<version>`
   release appears. From now on CI pulls from the mirror.
4. Download the Windows CI zip, install it into this machine's OBS and
   check playback once: the release binary is the MSVC build, not the
   local mingw build.
5. Push tag `0.1.0`; a draft release appears with the packages; the user
   reviews and publishes it. README links point at `releases/latest`.

## 6. Decisions made in conversation

- Approach 1 (template), system mpv on macOS and Linux, no signing: user's.
- GPL-2.0-or-later license: my proposal, follows from libobs and libmpv;
  user did not object.

## 7. My calls (reviewable)

- Vendor the ISC mpv headers rather than depend on mpv dev packages.
- Function-table loading on all platforms (one mechanism; avoids the
  Homebrew prefix problem and import libraries).
- Pin libmpv (shinchiro release) and yt-dlp versions with sha256 in
  `buildspec.json`; bump before a release. Reproducible and hash-checked
  over "latest".
- Bundle yt-dlp.exe in the Windows zip; macOS/Linux get it from brew/apt.
- `OBS_MPV_LIBMPV` environment variable as the escape hatch for unusual
  library locations.
- Keep the template's format checks and reformat our code once.
- Ubuntu .deb depends on `libmpv2`, recommends `yt-dlp`, and (via
  shlibdeps) on the PPA's `libobs0`; supported Linux target is Ubuntu 24.04
  + obsproject PPA.
- Mirror the pinned Windows binaries into a `deps-<version>` release of
  this repository, with upstream as fallback (shinchiro prunes old
  releases).
- No Linux binary tarball; other distros build from source.
- Keep the template's obs-studio 31.1.1 pin; minimum OBS 31.

## 8. Left to the builder

- Exact call syntax for the function table and the X-macro.
- FIFO temp directory selection (`$TMPDIR` else `/tmp`) and cleanup on
  abnormal exit.
- How `file(ARCHIVE_EXTRACT)` copes with the 7z archive; fallback to `7z`.
- Whether `compilerconfig` guards are enough for the mingw preset or a
  separate minimal config file is cleaner.
- Any warning cleanups needed for `-Werror` under the three compilers.
- The CI ctest invocation details per generator.
- Guards needed in `cmake/windows` for the mingw preset beyond
  `compilerconfig` (e.g. `TARGET_PDB_FILE` in `helpers.cmake`).
- `check-format` wants clang-format 19.1.x; install it into the `.tools`
  venv for local formatting.
- Tests become path-separator and case-sensitivity aware.
