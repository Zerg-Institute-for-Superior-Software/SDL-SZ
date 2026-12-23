add_sdl_regression_test(surface_rotate
    SOURCES regress_surface_rotate.c
    DEFINITIONS "SDL_SURFACE_HEADER=\"${SDL3_SOURCE_DIR}/include/SDL3/SDL_surface.h\""
    CASES
        documented_background
)
