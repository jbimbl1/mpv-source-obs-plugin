set(_platform_sources ../src/platform-win32.c ../src/platform-posix.c)
set(_pipe_sources ../src/audio-pipe-win32.c ../src/audio-pipe-posix.c)

# Unit tests link neither libobs nor libmpv.
function(obs_mpv_add_test name)
  add_executable(${name} ${ARGN})
  target_include_directories(${name} PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/include")
  if(NOT WIN32)
    target_link_libraries(${name} PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
  endif()
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 60)
endfunction()

obs_mpv_add_test(test_platform test_platform.c ${_platform_sources})
obs_mpv_add_test(test_options test_options.c ../src/options.c ${_platform_sources})
obs_mpv_add_test(test_mpv_api test_mpv_api.c ../src/mpv-api.c ${_platform_sources})
obs_mpv_add_test(test_audio_pipe test_audio_pipe.c ../src/mpv-audio.c ${_pipe_sources} ${_platform_sources})
obs_mpv_add_test(test_stop_gate test_stop_gate.c ../src/stop-gate.c ${_platform_sources})

# One target CI can build before running ctest.
add_custom_target(
  obs-mpv-tests
  DEPENDS test_platform test_options test_mpv_api test_audio_pipe test_stop_gate
)

# Manual smoke test of the real libmpv pipeline (not part of ctest: needs
# network, yt-dlp and libobs at runtime). See tests/smoke_player.c.
add_executable(
  smoke_player
  smoke_player.c
  ../src/mpv-player.c
  ../src/mpv-audio.c
  ${_pipe_sources}
  ../src/options.c
  ../src/mpv-api.c
  ${_platform_sources}
)
target_include_directories(smoke_player PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/include")
target_link_libraries(smoke_player PRIVATE OBS::libobs)
if(NOT WIN32)
  target_link_libraries(smoke_player PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
endif()

# On Windows the libmpv DLL, the Vulkan loader it imports, and yt-dlp fetched by
# cmake/windows/libmpv.cmake go next to the executables that load them.
if(WIN32 AND OBS_MPV_LIBMPV_DLL)
  foreach(_t test_mpv_api smoke_player)
    add_custom_command(
      TARGET ${_t}
      POST_BUILD
      COMMAND
        "${CMAKE_COMMAND}" -E copy_if_different "${OBS_MPV_LIBMPV_DLL}" "${OBS_MPV_VULKAN_DLL}"
        "$<TARGET_FILE_DIR:${_t}>"
      VERBATIM
    )
  endforeach()
  if(OBS_MPV_YTDLP_EXE)
    add_custom_command(
      TARGET smoke_player
      POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${OBS_MPV_YTDLP_EXE}" "$<TARGET_FILE_DIR:smoke_player>"
      VERBATIM
    )
  endif()
endif()
