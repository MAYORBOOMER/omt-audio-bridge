# OMT Audio Bridge - OMT Receive (Chat 2).
# Static library with the processor, controller and editor of both Receive
# variants ("OMT Receive" insert and "OMT Receive Multi" multi-output).
# The VST3 module itself is plugins/bridge ("OMT Audio Bridge.vst3").

# Themes, widgets, languages and base of the editors, shared with OMT Send.
if(NOT TARGET omt_ui_common)
    add_subdirectory("${PROJECT_SOURCE_DIR}/plugins/common" "${PROJECT_BINARY_DIR}/plugins/common")
endif()

add_library(omt_receive STATIC
    include/omt_receive/register.h
    source/register.cpp
    source/receive_ids.h
    source/receive_state.h
    source/receive_state.cpp
    source/receive_processor.h
    source/receive_processor.cpp
    source/receive_controller.h
    source/receive_controller.cpp
    source/receive_editor.h
    source/receive_editor.cpp
)
target_include_directories(omt_receive
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/source)
target_link_libraries(omt_receive PUBLIC sdk vstgui_support omtaudio::core PRIVATE omt_ui_common)
target_compile_features(omt_receive PUBLIC cxx_std_20)
set_target_properties(omt_receive PROPERTIES POSITION_INDEPENDENT_CODE ON FOLDER "OMT Audio Bridge")
if(MSVC)
    target_compile_options(omt_receive PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(omt_receive PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------------------
# The module (plugins/bridge) is added from here because the root
# CMakeLists.txt (Chat 1) only adds plugins/receive and plugins/send. If the
# root later adds plugins/bridge itself (after plugins/send), this is skipped.
if(NOT TARGET omt_audio_bridge AND EXISTS "${PROJECT_SOURCE_DIR}/plugins/bridge/CMakeLists.txt")
    add_subdirectory("${PROJECT_SOURCE_DIR}/plugins/bridge" "${PROJECT_BINARY_DIR}/plugins/bridge")
endif()

# ---------------------------------------------------------------- tests ----
# Offscreen render of both editors to PNG (visual check / documentation):
#   omt_receive_snapshot <output folder>
# The functional test of the plugin (omt_receive_host_test) is defined in
# plugins/bridge because it loads the built module.
if(OMTAUDIO_BUILD_CORE_TESTS OR OMTAUDIO_BUILD_TESTS)
    # bridge_factory.cpp + pluginfactory.cpp: the VSTGUI glue references the module factory.
    add_executable(omt_receive_snapshot
        tests/receive_snapshot.cpp
        ${PROJECT_SOURCE_DIR}/plugins/bridge/source/bridge_factory.cpp
        ${PROJECT_SOURCE_DIR}/third_party/vst3sdk/public.sdk/source/main/pluginfactory.cpp)
    target_include_directories(omt_receive_snapshot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/source)
    target_link_libraries(omt_receive_snapshot PRIVATE omt_receive omt_ui_common sdk_hosting)
    set_target_properties(omt_receive_snapshot PROPERTIES FOLDER "OMT Audio Bridge")

    # Routing texts and display scale (no window): ctest -R omt_receive_editor_test
    add_executable(omt_receive_editor_test
        tests/receive_editor_test.cpp
        ${PROJECT_SOURCE_DIR}/plugins/bridge/source/bridge_factory.cpp
        ${PROJECT_SOURCE_DIR}/third_party/vst3sdk/public.sdk/source/main/pluginfactory.cpp)
    target_include_directories(omt_receive_editor_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/source)
    target_link_libraries(omt_receive_editor_test PRIVATE omt_receive omt_ui_common sdk_hosting)
    set_target_properties(omt_receive_editor_test PROPERTIES FOLDER "OMT Audio Bridge")
    if(MSVC)
        target_compile_options(omt_receive_editor_test PRIVATE /utf-8)
    endif()
    add_test(NAME omt_receive_editor_test COMMAND omt_receive_editor_test)
endif()
