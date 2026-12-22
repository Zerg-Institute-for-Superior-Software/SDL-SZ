add_sdl_regression_test(audio_device
    SOURCES regress_audio_device.c
    DEFINITIONS SDL_AUDIO_DRIVER_PRIVATE=1
    CASES
        default_change_post_open_fails
)
