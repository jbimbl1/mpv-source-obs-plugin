# Windows: fetch the libmpv DLL and yt-dlp that ship inside the plugin package.
#
# Both are pinned in buildspec.json (version, file, upstreamUrl, sha256). Each
# file is tried first from this repository's own dependency mirror release
# (mirrorBaseUrl, maintained by .github/workflows/mirror-deps.yaml) and then
# from upstream; either way the sha256 must match. The mirror exists because
# shinchiro/mpv-winbuild-cmake keeps only its newest ~30 daily releases.
#
# Sets the cache variables OBS_MPV_LIBMPV_DLL and OBS_MPV_YTDLP_EXE and adds
# install rules that put both next to the plugin DLL.

include_guard(GLOBAL)

set(_deps_dir "${CMAKE_CURRENT_SOURCE_DIR}/.deps")
file(MAKE_DIRECTORY "${_deps_dir}")

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/buildspec.json" _buildspec)
string(JSON _mirror_base GET ${_buildspec} mirrorBaseUrl)

# _obs_mpv_fetch(<dependency key> <output variable>): downloads the pinned file into .deps/
function(_obs_mpv_fetch key out_var)
  string(JSON data GET ${_buildspec} dependencies ${key})
  string(JSON version GET ${data} version)
  string(JSON label GET ${data} label)
  string(JSON file GET ${data} file)
  string(JSON upstream GET ${data} upstreamUrl)
  string(JSON hash GET ${data} hashes windows-x64)

  set(destination "${_deps_dir}/${file}")
  set(${out_var} "${destination}" PARENT_SCOPE)

  if(EXISTS "${destination}")
    file(SHA256 "${destination}" existing_hash)
    if(existing_hash STREQUAL hash)
      message(STATUS "Setting up ${label} ${version} - already present")
      return()
    endif()
    file(REMOVE "${destination}")
  endif()

  # No EXPECTED_HASH here: a failed download combined with EXPECTED_HASH is a
  # CMake error even with STATUS, and the mirror is allowed to be missing.
  set(urls "${_mirror_base}/${file}" "${upstream}")
  foreach(url IN LISTS urls)
    message(STATUS "Downloading ${url}")
    file(DOWNLOAD "${url}" "${destination}" STATUS status INACTIVITY_TIMEOUT 60)
    list(GET status 0 code)
    list(GET status 1 msg)
    if(code EQUAL 0)
      file(SHA256 "${destination}" actual)
      if(actual STREQUAL hash)
        message(STATUS "Downloading ${url} - done")
        return()
      endif()
      set(msg "sha256 mismatch: expected ${hash}, got ${actual}")
    endif()
    message(STATUS "Downloading ${url} - failed (${msg})")
    file(REMOVE "${destination}")
  endforeach()

  message(
    FATAL_ERROR
    "Could not fetch ${label} ${version} (${file}) from the mirror or upstream:\n  ${_mirror_base}/${file}\n  ${upstream}\n"
    "If the upstream release was pruned, run the 'Mirror dependencies' workflow or update buildspec.json."
  )
endfunction()

# ---------------------------------------------------------------- libmpv
_obs_mpv_fetch(libmpv _libmpv_archive)
string(JSON _libmpv_version GET ${_buildspec} dependencies libmpv version)
set(_libmpv_dir "${_deps_dir}/libmpv-${_libmpv_version}")
set(_libmpv_dll "${_libmpv_dir}/libmpv-2.dll")

if(NOT EXISTS "${_libmpv_dll}")
  file(REMOVE_RECURSE "${_libmpv_dir}")
  file(MAKE_DIRECTORY "${_libmpv_dir}")
  message(STATUS "Extracting ${_libmpv_archive}")
  file(ARCHIVE_EXTRACT INPUT "${_libmpv_archive}" DESTINATION "${_libmpv_dir}" PATTERNS "libmpv-2.dll")
  if(NOT EXISTS "${_libmpv_dll}")
    # CMake's libarchive could not read this 7z: fall back to a 7-Zip executable.
    find_program(
      _7z
      NAMES 7z 7za 7zr
      HINTS "${CMAKE_CURRENT_SOURCE_DIR}/.tools" "C:/Program Files/7-Zip" "C:/Program Files (x86)/7-Zip"
    )
    if(NOT _7z)
      message(FATAL_ERROR "Could not extract ${_libmpv_archive} and no 7z executable was found.")
    endif()
    execute_process(
      COMMAND "${_7z}" e -y "-o${_libmpv_dir}" "${_libmpv_archive}" libmpv-2.dll -r
      RESULT_VARIABLE _rc
      OUTPUT_QUIET
    )
    if(NOT _rc EQUAL 0 OR NOT EXISTS "${_libmpv_dll}")
      message(FATAL_ERROR "7z failed to extract libmpv-2.dll from ${_libmpv_archive}")
    endif()
  endif()
endif()
set(OBS_MPV_LIBMPV_DLL "${_libmpv_dll}" CACHE FILEPATH "libmpv DLL shipped with the plugin" FORCE)

# ---------------------------------------------------------------- yt-dlp
_obs_mpv_fetch(yt-dlp _ytdlp_exe)
set(OBS_MPV_YTDLP_EXE "${_ytdlp_exe}" CACHE FILEPATH "yt-dlp executable shipped with the plugin" FORCE)

# ---------------------------------------------------------------- Vulkan loader
# libmpv-2.dll imports vulkan-1.dll; machines without a Vulkan-capable graphics
# driver (VMs, servers, remote desktops) have none, so the LunarG loader ships
# next to libmpv. Its license travels with it.
_obs_mpv_fetch(vulkan-runtime _vulkan_archive)
string(JSON _vulkan_version GET ${_buildspec} dependencies vulkan-runtime version)
set(_vulkan_dir "${_deps_dir}/vulkan-runtime-${_vulkan_version}")
set(_vulkan_dll "${_vulkan_dir}/vulkan-1.dll")
set(_vulkan_license "${_vulkan_dir}/LICENSE-vulkan-runtime.txt")

if(NOT EXISTS "${_vulkan_dll}" OR NOT EXISTS "${_vulkan_license}")
  file(REMOVE_RECURSE "${_vulkan_dir}")
  file(MAKE_DIRECTORY "${_vulkan_dir}")
  message(STATUS "Extracting ${_vulkan_archive}")
  file(
    ARCHIVE_EXTRACT
    INPUT "${_vulkan_archive}"
    DESTINATION "${_vulkan_dir}/extract"
    PATTERNS "*/x64/vulkan-1.dll" "*/VulkanRT-License.txt"
  )
  file(GLOB_RECURSE _found_dll "${_vulkan_dir}/extract/*/x64/vulkan-1.dll")
  file(GLOB_RECURSE _found_license "${_vulkan_dir}/extract/*/VulkanRT-License.txt")
  if(NOT _found_dll OR NOT _found_license)
    message(FATAL_ERROR "x64/vulkan-1.dll or VulkanRT-License.txt not found inside ${_vulkan_archive}")
  endif()
  list(GET _found_dll 0 _found_dll)
  list(GET _found_license 0 _found_license)
  file(COPY_FILE "${_found_dll}" "${_vulkan_dll}")
  file(COPY_FILE "${_found_license}" "${_vulkan_license}")
  file(REMOVE_RECURSE "${_vulkan_dir}/extract")
endif()
set(OBS_MPV_VULKAN_DLL "${_vulkan_dll}" CACHE FILEPATH "Vulkan loader shipped with the plugin" FORCE)
set(OBS_MPV_VULKAN_LICENSE "${_vulkan_license}" CACHE FILEPATH "License of the shipped Vulkan loader" FORCE)

# ---------------------------------------------------------------- install + rundir
# License notices travel with the bundled binaries: the plugin's own LICENSE, the third-party
# component list and the GPL-3 text that covers the libmpv build.
set(
  OBS_MPV_NOTICE_FILES
  "${CMAKE_SOURCE_DIR}/LICENSE"
  "${CMAKE_SOURCE_DIR}/licenses/THIRD-PARTY-LICENSES.txt"
  "${CMAKE_SOURCE_DIR}/licenses/GPL-3.0.txt"
)

install(
  FILES
    "${OBS_MPV_LIBMPV_DLL}"
    "${OBS_MPV_YTDLP_EXE}"
    "${OBS_MPV_VULKAN_DLL}"
    "${OBS_MPV_VULKAN_LICENSE}"
    ${OBS_MPV_NOTICE_FILES}
  DESTINATION "${CMAKE_PROJECT_NAME}/bin/64bit"
)

add_custom_command(
  TARGET ${CMAKE_PROJECT_NAME}
  POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/rundir/$<CONFIG>"
  COMMAND
    "${CMAKE_COMMAND}" -E copy_if_different "${OBS_MPV_LIBMPV_DLL}" "${OBS_MPV_YTDLP_EXE}" "${OBS_MPV_VULKAN_DLL}"
    "${OBS_MPV_VULKAN_LICENSE}" ${OBS_MPV_NOTICE_FILES} "${CMAKE_CURRENT_BINARY_DIR}/rundir/$<CONFIG>"
  COMMENT "Copy libmpv, yt-dlp, the Vulkan loader and license notices to rundir"
  VERBATIM
)

unset(_deps_dir)
unset(_buildspec)
