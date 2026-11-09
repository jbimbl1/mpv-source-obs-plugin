add_executable(test_options test_options.c ../src/options.c)
target_link_libraries(test_options PRIVATE obs-mpv-common)
add_test(NAME options COMMAND test_options)

add_executable(test_audio_pipe test_audio_pipe.c ../src/mpv-audio.c)
target_link_libraries(test_audio_pipe PRIVATE obs-mpv-common)
add_test(NAME audio_pipe COMMAND test_audio_pipe)
set_tests_properties(audio_pipe PROPERTIES TIMEOUT 30)
