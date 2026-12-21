# Locates the libomt files in third_party/libomt and provides a helper that
# copies the runtime library next to a plugin binary.
#
# Variables set:
#   OMTAUDIO_LIBOMT_INCLUDE_DIR   folder with libomt.h
#   OMTAUDIO_LIBOMT_RUNTIME       libomt.dll / libomt.dylib for this platform (may be empty)
#
# Function:
#   omtaudio_bundle_libomt(<target>)
#     POST_BUILD copy of libomt next to the target's binary. For a VST3 built
#     with smtg_add_vst3plugin on Windows that is
#     <Name>.vst3/Contents/x86_64-win/, which is where the core looks first.

set(OMTAUDIO_LIBOMT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../third_party/libomt")
get_filename_component(OMTAUDIO_LIBOMT_ROOT "${OMTAUDIO_LIBOMT_ROOT}" ABSOLUTE)
set(OMTAUDIO_LIBOMT_INCLUDE_DIR "${OMTAUDIO_LIBOMT_ROOT}/include")

set(OMTAUDIO_LIBOMT_RUNTIME "")
if(WIN32)
    if(CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|arm64")
        set(OMTAUDIO_LIBOMT_RUNTIME "${OMTAUDIO_LIBOMT_ROOT}/win-x64/libomt.dll")
    endif()
elseif(APPLE)
    set(OMTAUDIO_LIBOMT_RUNTIME "${OMTAUDIO_LIBOMT_ROOT}/macos/libomt.dylib")
endif()

if(OMTAUDIO_LIBOMT_RUNTIME AND NOT EXISTS "${OMTAUDIO_LIBOMT_RUNTIME}")
    message(WARNING "libomt runtime not found at ${OMTAUDIO_LIBOMT_RUNTIME}. "
                    "Run: python third_party/libomt/fetch_libomt.py  (plugins will build but report 'libomt not found').")
    set(OMTAUDIO_LIBOMT_RUNTIME "")
endif()

function(omtaudio_bundle_libomt target)
    if(NOT OMTAUDIO_LIBOMT_RUNTIME)
        return()
    endif()
    if(APPLE)
        # Phase 2: inside the bundle, Contents/Frameworks (the core also looks there).
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${target}>/../Frameworks"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${OMTAUDIO_LIBOMT_RUNTIME}" "$<TARGET_FILE_DIR:${target}>/../Frameworks/"
            COMMENT "Copying libomt into ${target}")
    else()
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${OMTAUDIO_LIBOMT_RUNTIME}" "$<TARGET_FILE_DIR:${target}>/"
            COMMENT "Copying libomt next to ${target}")
    endif()
endfunction()
