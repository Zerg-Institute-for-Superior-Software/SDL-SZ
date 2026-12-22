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
    # SDL_egl_c.h repeats typedefs of the EGL headers
    target_compile_options(regress_openharmony_${NAME} PRIVATE -Wno-typedef-redefinition)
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
