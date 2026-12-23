# OMT Audio Bridge - OMT Send (Chat 3).
# Static library with the processor, controller and editor of OMT Send. The
# VST3 module is plugins/bridge ("OMT Audio Bridge.vst3"), which links this
# target by name and calls omtsend::registerClasses().

# Themes, widgets, languages and base of the editors, shared with OMT Receive.
if(NOT TARGET omt_ui_common)
    add_subdirectory("${PROJECT_SOURCE_DIR}/plugins/common" "${PROJECT_BINARY_DIR}/plugins/common")
endif()

add_library(omt_send STATIC
    include/omt_send/register.h
    source/register.cpp
    source/send_ids.h
    source/send_state.h
    source/send_state.cpp
    source/send_processor.h
    source/send_processor.cpp
    source/send_controller.h
    source/send_controller.cpp
    source/send_editor.h
    source/send_editor.cpp
)
target_include_directories(omt_send
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/source)
target_link_libraries(omt_send PUBLIC sdk vstgui_support omtaudio::core PRIVATE omt_ui_common)
target_compile_features(omt_send PUBLIC cxx_std_20)
set_target_properties(omt_send PROPERTIES POSITION_INDEPENDENT_CODE ON FOLDER "OMT Audio Bridge")
if(MSVC)
    target_compile_options(omt_send PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(omt_send PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- tests ----
if((OMTAUDIO_BUILD_CORE_TESTS OR OMTAUDIO_BUILD_TESTS) AND TARGET omt_audio_bridge)
    set(vst3_src "${PROJECT_SOURCE_DIR}/third_party/vst3sdk/public.sdk/source")

    # Functional test: loads the built module, sends with OMT Send and receives
    # with OMT Receive through the mock backend.   ctest -R omt_send_host_test
    set(send_test_sources tests/send_host_test.cpp ${vst3_src}/common/memorystream.cpp)
    if(SMTG_WIN)
        list(APPEND send_test_sources ${vst3_src}/vst/hosting/module_win32.cpp)
    elseif(SMTG_MAC)
        list(APPEND send_test_sources ${vst3_src}/vst/hosting/module_mac.mm)
    else()
        list(APPEND send_test_sources ${vst3_src}/vst/hosting/module_linux.cpp)
    endif()
    add_executable(omt_send_host_test ${send_test_sources})
    target_link_libraries(omt_send_host_test PRIVATE sdk_hosting)
    if(SMTG_LINUX)
        target_link_libraries(omt_send_host_test PRIVATE ${CMAKE_DL_LIBS} stdc++fs)
    elseif(SMTG_MAC)
        target_link_libraries(omt_send_host_test PRIVATE "-framework CoreFoundation")
    endif()
    set_target_properties(omt_send_host_test PROPERTIES FOLDER "OMT Audio Bridge")
    add_dependencies(omt_send_host_test omt_audio_bridge)
    get_target_property(omt_bridge_package omt_audio_bridge SMTG_PLUGIN_PACKAGE_PATH)
    add_test(NAME omt_send_host_test COMMAND omt_send_host_test "${omt_bridge_package}")
    set_tests_properties(omt_send_host_test PROPERTIES TIMEOUT 90 ENVIRONMENT "OMTAUDIO_BACKEND=mock")

    # Offscreen render of the editor to PNG:   omt_send_snapshot <output folder>
    add_executable(omt_send_snapshot
        tests/send_snapshot.cpp
        ${PROJECT_SOURCE_DIR}/plugins/bridge/source/bridge_factory.cpp
        ${vst3_src}/main/pluginfactory.cpp)
    target_include_directories(omt_send_snapshot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/source)
    target_link_libraries(omt_send_snapshot PRIVATE omt_send omt_receive omt_ui_common sdk_hosting)
    set_target_properties(omt_send_snapshot PROPERTIES FOLDER "OMT Audio Bridge")
    if(MSVC)  # sources are UTF-8
        target_compile_options(omt_send_host_test PRIVATE /utf-8)
        target_compile_options(omt_send_snapshot PRIVATE /utf-8)
    endif()
endif()
