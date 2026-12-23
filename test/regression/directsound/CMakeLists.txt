if(NOT SDL_AUDIO_DRIVER_DSOUND)
    return()
endif()

add_sdl_regression_test(directsound
    SOURCES regress_directsound.c
    CASES
        capture_buffer_start_fails
)
