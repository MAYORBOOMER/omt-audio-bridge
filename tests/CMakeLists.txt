# Test tools (Chat 4). Built by the root CMakeLists.txt when OMTAUDIO_BUILD_TESTS=ON.
#   omt_testgen   publishes a test source (tones + sync pulse)
#   omt_probe     receives a source and measures latency, dropouts and drift
find_package(Threads REQUIRED)

foreach(tool omt_testgen omt_probe)
    add_executable(${tool} tools/${tool}.cpp)
    target_include_directories(${tool} PRIVATE tools)
    target_link_libraries(${tool} PRIVATE omtaudio::core Threads::Threads)
    if(MSVC)
        target_compile_options(${tool} PRIVATE /W4 /utf-8)
    else()
        target_compile_options(${tool} PRIVATE -Wall -Wextra)
    endif()
    if(WIN32)
        target_link_libraries(${tool} PRIVATE winmm shell32)
    endif()
    set_target_properties(${tool} PROPERTIES
        FOLDER "tests"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/$<CONFIG>")
    omtaudio_bundle_libomt(${tool})   # libomt next to the .exe
endforeach()

if(WIN32)  # --peer talks to libomt directly
    target_include_directories(omt_probe PRIVATE ${PROJECT_SOURCE_DIR}/third_party/libomt/include)
endif()

# Accuracy of the pitch and latency measurements, also close to the sync pulse.
add_executable(omt_analyzer_test tools/analyzer_test.cpp)
target_include_directories(omt_analyzer_test PRIVATE tools ${PROJECT_SOURCE_DIR}/core/src)
target_link_libraries(omt_analyzer_test PRIVATE omtaudio::core Threads::Threads)
if(WIN32)
    target_link_libraries(omt_analyzer_test PRIVATE winmm shell32)
endif()
set_target_properties(omt_analyzer_test PROPERTIES FOLDER "tests")
add_test(NAME omt_analyzer_test COMMAND omt_analyzer_test)

# No network needed.
add_test(NAME omt_tools_selftest COMMAND omt_probe --self-test --seconds 6)
add_test(NAME omt_tools_reconnect COMMAND omt_probe --self-test --expect-drops --seconds 13)
set_tests_properties(omt_tools_selftest omt_tools_reconnect PROPERTIES RUN_SERIAL ON TIMEOUT 90)

# Real libomt over the loopback interface. Off by default because CI machines
# may block mDNS. Run with: ctest -C Release -R libomt (after enabling it).
option(OMTAUDIO_TEST_LIBOMT "Add tests that use the real libomt and the network" OFF)
if(OMTAUDIO_TEST_LIBOMT)
    add_test(NAME omt_tools_libomt_loopback COMMAND omt_probe --loopback --seconds 15)
    add_test(NAME omt_tools_libomt_reconnect COMMAND omt_probe --loopback --expect-drops --seconds 13)
    set_tests_properties(omt_tools_libomt_loopback omt_tools_libomt_reconnect
        PROPERTIES RUN_SERIAL ON TIMEOUT 120 LABELS network)
endif()
