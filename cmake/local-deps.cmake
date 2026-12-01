# Local developer path for Windows machines without Visual Studio.
#
# Instead of downloading obs-deps and building libobs (cmake/windows/buildspec.cmake),
# this uses the layout that scripts/setup-deps.ps1 prepares in OBS_MPV_LOCAL_DEPS:
#   obs-studio/libobs/   libobs headers (sparse clone at the installed OBS version)
#   include/obsconfig.h  generated from obsconfig.h.in
#   lib/obs.lib          import library made from the installed obs.dll

include_guard(GLOBAL)

set(_local "${OBS_MPV_LOCAL_DEPS}")
foreach(_req "${_local}/obs-studio/libobs/obs.h" "${_local}/include/obsconfig.h" "${_local}/lib/obs.lib")
  if(NOT EXISTS "${_req}")
    message(FATAL_ERROR "Missing ${_req}. Run scripts/setup-deps.ps1 first.")
  endif()
endforeach()

add_library(OBS::libobs UNKNOWN IMPORTED)
set_target_properties(
  OBS::libobs
  PROPERTIES
    IMPORTED_LOCATION "${_local}/lib/obs.lib"
    INTERFACE_INCLUDE_DIRECTORIES "${_local}/obs-studio/libobs;${_local}/include"
)

if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
  set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH "Local install tree" FORCE)
endif()

add_compile_definitions(_WIN32_WINNT=0x0A00)
unset(_local)
