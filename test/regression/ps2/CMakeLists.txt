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
