add_sdl_regression_test(audio_thread
    SOURCES regress_audio_thread.c
    DEFINITIONS SDL_AUDIO_DRIVER_PRIVATE=1
    CASES
        recording_gain
        recording_shared_device
)
