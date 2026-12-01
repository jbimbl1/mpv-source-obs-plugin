add_executable(test_platform test_platform.c ../src/platform-win32.c ../src/platform-posix.c)
target_link_libraries(test_platform PRIVATE obs-mpv-common)
add_test(NAME platform COMMAND test_platform)
set_tests_properties(platform PROPERTIES TIMEOUT 30)

add_executable(test_mpv_api test_mpv_api.c ../src/mpv-api.c ../src/platform-win32.c ../src/platform-posix.c)
target_link_libraries(test_mpv_api PRIVATE obs-mpv-common)
add_test(NAME mpv_api COMMAND test_mpv_api)
add_custom_command(TARGET test_mpv_api POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${OBS_MPV_DEPS}/libmpv/libmpv-2.dll" "$<TARGET_FILE_DIR:test_mpv_api>")

add_executable(test_options test_options.c ../src/options.c ../src/platform-win32.c ../src/platform-posix.c)
target_link_libraries(test_options PRIVATE obs-mpv-common)
add_test(NAME options COMMAND test_options)

add_executable(test_audio_pipe test_audio_pipe.c ../src/mpv-audio.c ../src/audio-pipe-win32.c ../src/audio-pipe-posix.c ../src/platform-win32.c ../src/platform-posix.c)
target_link_libraries(test_audio_pipe PRIVATE obs-mpv-common)
add_test(NAME audio_pipe COMMAND test_audio_pipe)
set_tests_properties(audio_pipe PROPERTIES TIMEOUT 30)

# Manual smoke test of the real libmpv pipeline (not part of ctest: needs
# network, yt-dlp and obs.dll on PATH). See tests/smoke_player.c.
add_executable(smoke_player smoke_player.c ../src/mpv-player.c ../src/mpv-audio.c ../src/audio-pipe-win32.c ../src/audio-pipe-posix.c ../src/options.c ../src/mpv-api.c ../src/platform-win32.c ../src/platform-posix.c)
target_link_libraries(smoke_player PRIVATE obs-mpv-common)
add_custom_command(TARGET smoke_player POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${OBS_MPV_DEPS}/libmpv/libmpv-2.dll" "$<TARGET_FILE_DIR:smoke_player>")
if(EXISTS "${OBS_MPV_DEPS}/yt-dlp/yt-dlp.exe")
  add_custom_command(TARGET smoke_player POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${OBS_MPV_DEPS}/yt-dlp/yt-dlp.exe" "$<TARGET_FILE_DIR:smoke_player>")
endif()
