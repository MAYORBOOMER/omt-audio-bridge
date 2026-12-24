# OMT Audio Bridge - the single VST3 module "OMT Audio Bridge.vst3".
# One module = one copy of the core and one libomt per DAW process, so Send
# and Receive instances of a session see each other (coordinator decision 1).
#
# Classes in the factory:
#   - OMT Receive, OMT Receive Multi  (plugins/receive, Chat 2)
#   - OMT Send                        (plugins/send, Chat 3) -> see below
#
# HOW CHAT 3 REGISTERS "OMT Send" (nothing to edit in this file):
#   1. plugins/send/CMakeLists.txt defines a STATIC library target named
#      `omt_send` whose PUBLIC include dir contains "omt_send/register.h".
#   2. That header declares, in namespace omtsend:
#        void registerClasses(Steinberg::CPluginFactory& factory, const char* version);
#      (same signature as omtreceive::registerClasses).
#   3. That's all: when the target exists (at the end of configuration), this
#      file links it and defines OMTAUDIO_BRIDGE_HAS_SEND=1, and
#      source/bridge_factory.cpp calls omtsend::registerClasses().

if(TARGET omt_audio_bridge)
    return()
endif()

set(bridge_sources
    source/bridge_factory.cpp
)

smtg_add_vst3plugin(omt_audio_bridge
    PACKAGE_NAME "OMT Audio Bridge"
    SOURCES_LIST ${bridge_sources})

target_compile_definitions(omt_audio_bridge PRIVATE OMTAUDIO_BRIDGE_VERSION="${PROJECT_VERSION}")
target_link_libraries(omt_audio_bridge PRIVATE sdk vstgui_support omtaudio::core omt_receive)
set_target_properties(omt_audio_bridge PROPERTIES FOLDER "OMT Audio Bridge")

# plugins/send is configured after this directory (root CMakeLists order), so
# the link to omt_send is resolved at the end of the root directory.
function(omtaudio_bridge_link_send)
    if(TARGET omt_send)
        target_link_libraries(omt_audio_bridge PRIVATE omt_send)
        target_compile_definitions(omt_audio_bridge PRIVATE OMTAUDIO_BRIDGE_HAS_SEND=1)
        message(STATUS "OMT Audio Bridge: OMT Receive + OMT Send")
    else()
        message(STATUS "OMT Audio Bridge: OMT Receive only (no omt_send target yet)")
    endif()
endfunction()
if(TARGET omt_send)
    omtaudio_bridge_link_send()
else()
    cmake_language(DEFER DIRECTORY "${PROJECT_SOURCE_DIR}" CALL omtaudio_bridge_link_send)
endif()

# libomt.dll next to the binary: OMT Audio Bridge.vst3/Contents/x86_64-win/
omtaudio_bundle_libomt(omt_audio_bridge)

if(SMTG_MAC)
    # Phase 2 (macOS): Info.plist / bundle identifier, signing of libomt.dylib.
    smtg_target_set_bundle(omt_audio_bridge
        BUNDLE_IDENTIFIER "io.github.omtaudiobridge.vst3"
        COMPANY_NAME "Mayor Boomer's Plugins")
endif()

# ---------------------------------------------------------------- tests ----
# Functional test of OMT Receive inside the module with a minimal VST3 host and
# the mock backend (runs ~4 s in real time). ctest -R omt_receive_host_test
if(OMTAUDIO_BUILD_CORE_TESTS OR OMTAUDIO_BUILD_TESTS)
    set(vst3_src "${PROJECT_SOURCE_DIR}/third_party/vst3sdk/public.sdk/source")
    set(host_test_sources
        ${PROJECT_SOURCE_DIR}/plugins/receive/tests/receive_host_test.cpp
        ${vst3_src}/common/memorystream.cpp)
    if(SMTG_WIN)
        list(APPEND host_test_sources ${vst3_src}/vst/hosting/module_win32.cpp)
    elseif(SMTG_MAC)
        list(APPEND host_test_sources ${vst3_src}/vst/hosting/module_mac.mm)
    else()
        list(APPEND host_test_sources ${vst3_src}/vst/hosting/module_linux.cpp)
    endif()
    add_executable(omt_receive_host_test ${host_test_sources})
    target_link_libraries(omt_receive_host_test PRIVATE sdk_hosting)
    if(SMTG_WIN)
        target_link_libraries(omt_receive_host_test PRIVATE winmm)  # timeBeginPeriod
    endif()
    if(SMTG_LINUX)
        target_link_libraries(omt_receive_host_test PRIVATE ${CMAKE_DL_LIBS} stdc++fs)
    endif()
    if(SMTG_MAC)
        target_link_libraries(omt_receive_host_test PRIVATE "-framework CoreFoundation")
    endif()
    set_target_properties(omt_receive_host_test PROPERTIES FOLDER "OMT Audio Bridge")
    add_dependencies(omt_receive_host_test omt_audio_bridge)
    get_target_property(OMTAUDIO_BRIDGE_PACKAGE omt_audio_bridge SMTG_PLUGIN_PACKAGE_PATH)
    add_test(NAME omt_receive_host_test COMMAND omt_receive_host_test "${OMTAUDIO_BRIDGE_PACKAGE}")
    set_tests_properties(omt_receive_host_test PROPERTIES TIMEOUT 60 ENVIRONMENT "OMTAUDIO_BACKEND=mock")
endif()
