# SDL's PSP code, compiled on the host against a fake PSP SDK.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

if(SDL_FILESYSTEM_UNIX)
    # The PSP has the same functions for files
    add_sdl_regression_test(psp/filesystem
        SOURCES regress_psp_filesystem.c
        CASES pref_path
    )
endif()

if(SDL_DUMMYVIDEO)
    add_sdl_regression_test(psp/video
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/pspsdk"
        SOURCES
            regress_psp_video.c
            fake_psp.c
        CASES
            message_box_buttons
            message_box_errors
            windows_free_memory
    )
endif()

if(SDL_RENDER AND SDL_DUMMYVIDEO)
    # The renderer is linked before the static library, so SDL_render.c isn't taken from there
    add_sdl_regression_test(psp/render
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/pspsdk"
        SOURCES
            regress_psp_render.c
            fake_psp.c
            "${SDL3_SOURCE_DIR}/src/render/SDL_render.c"
        DEFINITIONS SDL_VIDEO_RENDER_PSP=1
        CASES
            small_textures
            small_render_targets
            update_drawn_texture
            replace_drawn_texture
            move_drawn_render_target
            move_current_render_target
            untextured_geometry
            clip_rect
            remove_clip_rect
    )
    # size_t is an int on the PSP
    target_compile_options(regress_psp_render PRIVATE -Wno-format)
endif()
