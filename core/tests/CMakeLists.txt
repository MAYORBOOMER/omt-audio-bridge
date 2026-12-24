add_executable(omtaudio_core_tests core_tests.cpp)
target_link_libraries(omtaudio_core_tests PRIVATE omtaudio_core)
# Tests also exercise internal classes (resampler, cycle clock).
target_include_directories(omtaudio_core_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(WIN32)
    target_link_libraries(omtaudio_core_tests PRIVATE winmm)  # timeBeginPeriod
endif()
add_test(NAME omtaudio_core_tests COMMAND omtaudio_core_tests quick)
set_tests_properties(omtaudio_core_tests PROPERTIES TIMEOUT 300)

# OMT routing against the real libomt. Built, but not run by ctest: it needs
# libomt and discovery (see the header of the file).
if(OMTAUDIO_WITH_LIBOMT)
    add_executable(omtaudio_redirect_check redirect_libomt_check.cpp)
    target_link_libraries(omtaudio_redirect_check PRIVATE omtaudio_core)
    target_include_directories(omtaudio_redirect_check PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../src ${OMTAUDIO_LIBOMT_INCLUDE_DIR})
    omtaudio_bundle_libomt(omtaudio_redirect_check)
endif()
