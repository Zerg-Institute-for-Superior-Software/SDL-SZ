if(NOT SDL_X11 OR NOT HAVE_X11 OR NOT SDL_VULKAN)
    return()
endif()

add_sdl_regression_test(x11_vulkan
    SOURCES regress_x11_vulkan.c
    CASES
        prime_run_badmatch_handled
)
