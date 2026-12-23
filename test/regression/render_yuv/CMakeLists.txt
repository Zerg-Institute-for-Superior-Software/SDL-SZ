if(NOT SDL_RENDER)
    return()
endif()

add_sdl_regression_test(render_yuv
    SOURCES regress_render_yuv.c
    ENVIRONMENT
        LIBGL_ALWAYS_SOFTWARE=1
    CASES
        software
        opengl
        opengles2
        direct3d
        direct3d11
        direct3d12
)
