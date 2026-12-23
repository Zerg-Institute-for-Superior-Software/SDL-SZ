# SDL's QNX code, compiled on the host against fake QNX headers and libraries.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

if(SDL_DUMMYVIDEO AND HAVE_OPENGL_EGL)
    add_sdl_regression_test(qnx/video
        SOURCES
            regress_qnx_video.c
            "${SDL3_SOURCE_DIR}/src/video/qnx/SDL_qnxgl.c"
            "${SDL3_SOURCE_DIR}/src/video/qnx/SDL_qnxkeyboard.c"
            "${SDL3_SOURCE_DIR}/src/video/qnx/SDL_qnxmodes.c"
            "${SDL3_SOURCE_DIR}/src/video/qnx/SDL_qnxmouse.c"
            "${SDL3_SOURCE_DIR}/src/video/qnx/SDL_qnxpointer.c"
            "${SDL3_SOURCE_DIR}/src/video/qnx/SDL_qnxvideo.c"
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
        DEFINITIONS QNX_bootstrap=DUMMY_bootstrap # Take the place of the dummy driver
        CASES
            resize_window
            failed_resize
            fullscreen_window
            failed_fullscreen
            focus_changes
            focus_of_new_window
            focus_between_windows
            update_leak
            update_rects
            window_leak
            key_events
            mode_leak
    )
    # SDL_egl_c.h repeats typedefs of the EGL headers
    target_compile_options(regress_qnx_video PRIVATE -Wno-typedef-redefinition)
endif()

if(SDL_DUMMYAUDIO)
    add_sdl_regression_test(qnx/audio
        SOURCES regress_qnx_audio.c
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
        CASES
            partial_writes
            busy_device
            first_device
            default_recording_device
    )
endif()

add_sdl_regression_script(qnx/compile
    SCRIPT regress_qnx_compile.py
    ENVIRONMENT
        "REGRESSION_CC=${CMAKE_C_COMPILER}"
        "REGRESSION_CFLAGS=${CMAKE_C_FLAGS}"
        "REGRESSION_INCLUDE_DIRS=$<JOIN:$<TARGET_PROPERTY:SDL3-static,INCLUDE_DIRECTORIES>,:>"
    CASES
        audio
)
