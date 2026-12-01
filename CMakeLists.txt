cmake_minimum_required(VERSION 3.21)
project(obs-mpv VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(OBS_MPV_DEPS "${CMAKE_SOURCE_DIR}/deps" CACHE PATH "Directory prepared by scripts/setup-deps.ps1")

if(NOT WIN32)
  message(FATAL_ERROR "obs-mpv currently builds on Windows only (see README).")
endif()

foreach(_req
    "${OBS_MPV_DEPS}/obs-studio/libobs/obs.h"
    "${OBS_MPV_DEPS}/include/obsconfig.h"
    "${OBS_MPV_DEPS}/lib/obs.lib"
    "${OBS_MPV_DEPS}/lib/mpv.lib"
    "${OBS_MPV_DEPS}/libmpv/include/mpv/render.h")
  if(NOT EXISTS "${_req}")
    message(FATAL_ERROR "Missing ${_req}. Run scripts/setup-deps.ps1 first.")
  endif()
endforeach()

# Common settings shared by the plugin and the test executables.
add_library(obs-mpv-common INTERFACE)
target_include_directories(obs-mpv-common INTERFACE
  "${OBS_MPV_DEPS}/obs-studio/libobs"
  "${OBS_MPV_DEPS}/include"
  "${OBS_MPV_DEPS}/libmpv/include"
  "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(obs-mpv-common INTERFACE
  UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00)
if(MSVC)
  target_compile_options(obs-mpv-common INTERFACE /W4 /wd4100 /wd4201 /utf-8)
else()
  target_compile_options(obs-mpv-common INTERFACE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
endif()
target_link_libraries(obs-mpv-common INTERFACE "${OBS_MPV_DEPS}/lib/obs.lib")

add_library(obs-mpv MODULE
  src/plugin-main.c
  src/options.c
  src/mpv-audio.c
  src/mpv-player.c
  src/mpv-source.c
  src/platform-win32.c
  src/platform-posix.c
  src/obs-mpv.def)
target_compile_definitions(obs-mpv PRIVATE OBS_MPV_VERSION="${PROJECT_VERSION}")
target_link_libraries(obs-mpv PRIVATE obs-mpv-common "${OBS_MPV_DEPS}/lib/mpv.lib")
# libmpv-2.dll is delay-loaded so plugin-main.c can load it explicitly from the
# plugin directory and log a clear error if it is missing.
if(MSVC)
  target_link_libraries(obs-mpv PRIVATE delayimp)
  target_link_options(obs-mpv PRIVATE "/DELAYLOAD:libmpv-2.dll")
else()
  target_link_libraries(obs-mpv PRIVATE delayimp)
  # Only the obs_module_* entry points (marked dllexport) are exported.
  target_link_options(obs-mpv PRIVATE "-Wl,--delayload=libmpv-2.dll" "-Wl,--exclude-all-symbols" -static)
endif()
set_target_properties(obs-mpv PROPERTIES PREFIX "" OUTPUT_NAME "obs-mpv")

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
