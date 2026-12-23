# SDL's OpenHarmony code, compiled on the host against fake headers of the OpenHarmony NDK.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

function(add_openharmony_regression_test NAME)
    add_sdl_regression_test(openharmony/${NAME}
        SOURCES regress_openharmony_${NAME}.c
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/ndk"
        ${ARGN}
    )
    # SDL_egl_c.h repeats typedefs of the EGL headers, and the wheel events are converted to float
    target_compile_options(regress_openharmony_${NAME} PRIVATE -Wno-typedef-redefinition -Wno-float-conversion)
endfunction()

add_openharmony_regression_test(events
    CASES
        touch_without_window
)

if(SDL_DUMMYAUDIO)
    add_openharmony_regression_test(audio
        CASES
            sound_after_error
            failed_restart_after_error
    )
endif()

if(SDL_CAMERA)
    add_openharmony_regression_test(camera
        CASES
            available_while_open
    )
endif()

# SDL_openharmony.c needs most of the NDK, so this test only gets the part with the paths.
set(core_source "${SDL3_SOURCE_DIR}/src/core/openharmony/SDL_openharmony.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${core_source}")
file(READ "${core_source}" core_text)
string(FIND "${core_text}" "typedef AbilityRuntime_ErrorCode (*GetOHPathFn)" core_begin)
string(FIND "${core_text}" "// Filesystem stuff..." core_end)
if(core_begin EQUAL -1 OR core_end LESS core_begin)
    message(FATAL_ERROR "Didn't find the paths in ${core_source}")
endif()
math(EXPR core_length "${core_end} - ${core_begin}")
string(SUBSTRING "${core_text}" ${core_begin} ${core_length} core_text)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/core/SDL_openharmony_paths.inc" CONTENT "${core_text}")

add_openharmony_regression_test(paths
    CASES
        pref_path_after_cache_path
        cache_path_after_pref_path
        long_paths
        failed_directory
)
target_include_directories(regress_openharmony_paths PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/core")
