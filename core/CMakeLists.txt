# OMT Audio Bridge - core library (Chat 1).
# Standard C++20 + libomt (loaded at runtime). No JUCE, no VST3 SDK.

add_library(omtaudio_core STATIC
    include/omtaudio/omtaudio.h
    include/omtaudio/types.h
    include/omtaudio/receiver.h
    include/omtaudio/sender.h
    include/omtaudio/mock.h
    include/omtaudio/host_time.h
    src/omtaudio.cpp
    src/receiver.cpp
    src/sender.cpp
    src/cycle_clock.h
    src/host_timeline.h
    src/planar_ring.h
    src/dsp/resampler.h
    src/dsp/resampler.cpp
    src/backend/backend.h
    src/backend/backend_mock.cpp
    src/backend/source_identity.h
    src/backend/source_identity.cpp
    src/backend/unicode_tables.inc
    src/backend/redirect_tracker.h
    src/backend/redirect_tracker.cpp
    src/platform/dynlib.h
    src/platform/dynlib.cpp
)
add_library(omtaudio::core ALIAS omtaudio_core)

target_compile_features(omtaudio_core PUBLIC cxx_std_20)
target_include_directories(omtaudio_core
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(omtaudio_core PRIVATE OMTAUDIO_VERSION_STRING="${PROJECT_VERSION}")
set_target_properties(omtaudio_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(OMTAUDIO_WITH_LIBOMT)
    target_sources(omtaudio_core PRIVATE src/backend/backend_libomt.cpp)
    target_include_directories(omtaudio_core PRIVATE ${OMTAUDIO_LIBOMT_INCLUDE_DIR})
    target_compile_definitions(omtaudio_core PRIVATE OMTAUDIO_HAS_LIBOMT=1)
else()
    target_compile_definitions(omtaudio_core PRIVATE OMTAUDIO_HAS_LIBOMT=0)
endif()

if(OMTAUDIO_DEFAULT_BACKEND_MOCK)
    target_compile_definitions(omtaudio_core PRIVATE OMTAUDIO_DEFAULT_MOCK=1)
endif()

if(WIN32)
    target_compile_definitions(omtaudio_core PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
endif()
if(MSVC)
    target_compile_options(omtaudio_core PRIVATE /W4 /permissive- /utf-8)
    # libomt.h contains "#pragma comment(lib, \"libomt.lib\")". We load the DLL
    # at runtime, so tell the linker not to look for the import library.
    target_link_options(omtaudio_core INTERFACE /NODEFAULTLIB:libomt.lib)
else()
    target_compile_options(omtaudio_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

find_package(Threads REQUIRED)
target_link_libraries(omtaudio_core PUBLIC Threads::Threads ${CMAKE_DL_LIBS})

if(OMTAUDIO_BUILD_CORE_TESTS)
    add_subdirectory(tests)
endif()
