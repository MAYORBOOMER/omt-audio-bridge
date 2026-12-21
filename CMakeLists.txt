cmake_minimum_required(VERSION 3.25)

project(OMTAudioBridge
    VERSION 0.1.0
    DESCRIPTION "Send and receive audio over Open Media Transport (OMT) from a DAW"
    HOMEPAGE_URL "https://github.com/"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(OMTAUDIO_WITH_LIBOMT "Build the libomt backend (loaded at runtime; the mock backend is always built)" ON)
option(OMTAUDIO_DEFAULT_BACKEND_MOCK "Development builds: use the mock backend unless OMTAUDIO_BACKEND=libomt is set" OFF)
option(OMTAUDIO_BUILD_PLUGINS "Build the VST3 plugins (needs third_party/vst3sdk)" ON)
option(OMTAUDIO_BUILD_CORE_TESTS "Build core unit tests (core/tests)" ON)
option(OMTAUDIO_BUILD_TESTS "Build tools and tests in tests/ (Chat 4)" ON)

# Static MSVC runtime everywhere (core, VST3 SDK, plugins): users need no
# VC++ redistributable. libomt.dll itself only needs the Windows 10+ UCRT.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(cmake/OMTAudioLibomt.cmake)

if(OMTAUDIO_BUILD_CORE_TESTS OR OMTAUDIO_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(core)

# ------------------------------------------------------------------ VST3 ----
if(OMTAUDIO_BUILD_PLUGINS)
    set(vst3sdk_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3sdk")
    if(NOT EXISTS "${vst3sdk_SOURCE_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "VST3 SDK missing. Run: git submodule update --init --recursive\n"
                            "(or configure with -DOMTAUDIO_BUILD_PLUGINS=OFF to build only the core)")
    endif()
    # Keep the SDK build lean: no Steinberg examples, no symlink into
    # C:\Program Files\Common Files\VST3 (needs admin; the installer does that).
    set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SMTG_ENABLE_VSTGUI_SUPPORT ON CACHE BOOL "")
    set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "" FORCE)
    set(SMTG_USE_STATIC_CRT ON CACHE BOOL "" FORCE)
    set(SMTG_RUN_VST_VALIDATOR ON CACHE BOOL "")
    add_subdirectory(${vst3sdk_SOURCE_DIR} ${PROJECT_BINARY_DIR}/vst3sdk)
    smtg_enable_vst3_sdk()

    # Chat 2 and Chat 3 add their CMakeLists.txt; nothing to do until then.
    foreach(plugin_dir plugins/receive plugins/send)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${plugin_dir}/CMakeLists.txt")
            add_subdirectory(${plugin_dir})
        endif()
    endforeach()
endif()

# ---------------------------------------------------------------- tests -----
if(OMTAUDIO_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
