add_executable(omtaudio_core_tests core_tests.cpp)
target_link_libraries(omtaudio_core_tests PRIVATE omtaudio_core)
# Tests also exercise internal classes (resampler, cycle clock).
target_include_directories(omtaudio_core_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
add_test(NAME omtaudio_core_tests COMMAND omtaudio_core_tests quick)
set_tests_properties(omtaudio_core_tests PROPERTIES TIMEOUT 120)
