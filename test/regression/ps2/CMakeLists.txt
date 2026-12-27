# SDL's PS2 code, compiled on the host against a fake PS2 SDK.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

function(add_ps2_regression_test NAME)
    add_sdl_regression_test(ps2/${NAME}
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/ps2sdk"
        ${ARGN}
    )
endfunction()

if(SDL_FILESYSTEM_UNIX)
    # The PS2 has the same functions for files
    add_ps2_regression_test(filesystem
        SOURCES regress_ps2_filesystem.c
        CASES pref_path
    )
endif()

add_ps2_regression_test(semaphore
    SOURCES
        regress_ps2_semaphore.c
        fake_kernel.c
        "${SDL3_SOURCE_DIR}/src/thread/ps2/SDL_syssem.c"
    DEFINITIONS SDL_THREAD_PS2=1
    CASES
        take_semaphore
)

add_ps2_regression_test(thread
    SOURCES
        regress_ps2_thread.c
        fake_kernel.c
    CASES
        joined_threads
        failed_threads
        detached_threads
)
# The PS2 has 32-bit pointers
target_compile_options(regress_ps2_thread PRIVATE ${SDL_TEST_NO_POINTER_TO_INT_CAST} -Wno-int-to-pointer-cast)

if(SDL_RENDER AND SDL_DUMMYVIDEO)
    # The renderer is linked before the static library, so SDL_render.c isn't taken from there
    add_ps2_regression_test(render
        SOURCES
            regress_ps2_render.c
            fake_gskit.c
            fake_kernel.c
            "${SDL3_SOURCE_DIR}/src/render/SDL_render.c"
            "${SDL3_SOURCE_DIR}/src/render/ps2/SDL_render_ps2.c"
        DEFINITIONS SDL_VIDEO_RENDER_PS2=1
        CASES
            render_target
            viewport_and_clip_rect
            queued_viewports_and_clip_rects
            lock_texture_with_alpha
    )
endif()
