cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version} LANGUAGES C)

set(
  OBS_MPV_LOCAL_DEPS
  ""
  CACHE PATH
  "deps/ layout prepared by scripts/setup-deps.ps1; bypasses the obs-deps bootstrap (Windows without Visual Studio)"
)

include(compilerconfig)
if(OS_LINUX)
  # libmpv is dlopen'ed, so shlibdeps cannot see it; declare it (and yt-dlp) by hand.
  # Must precede include(defaults), which includes CPack.
  set(CPACK_DEBIAN_PACKAGE_DEPENDS "libmpv2")
  set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "yt-dlp")
endif()
if(OBS_MPV_LOCAL_DEPS)
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/local-deps.cmake")
else()
  include(defaults)
endif()
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

if(NOT TARGET OBS::libobs)
  find_package(libobs REQUIRED)
endif()
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs)
if(NOT WIN32)
  find_package(Threads REQUIRED)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
endif()

target_sources(
  ${CMAKE_PROJECT_NAME}
  PRIVATE
    src/plugin-main.c
    src/options.c
    src/mpv-api.c
    src/mpv-audio.c
    src/mpv-player.c
    src/mpv-source.c
    src/stop-gate.c
    src/platform-win32.c
    src/platform-posix.c
    src/audio-pipe-win32.c
    src/audio-pipe-posix.c
)
if(WIN32 AND NOT MSVC)
  # libobs marks MODULE_EXPORT as dllexport only for MSVC; with mingw the .def file lists the entry points.
  target_sources(${CMAKE_PROJECT_NAME} PRIVATE src/obs-mpv.def)
endif()
target_include_directories(
  ${CMAKE_PROJECT_NAME}
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE OBS_MPV_VERSION="${PROJECT_VERSION}")

if(OS_WINDOWS)
  # Pinned libmpv DLL and yt-dlp that ship inside the Windows package.
  include(libmpv)
endif()

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

# PREFIX "": mingw and macOS would otherwise name the module lib${_name}.
set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name} PREFIX "")
