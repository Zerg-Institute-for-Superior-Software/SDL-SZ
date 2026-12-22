add_sdl_regression_test(audio_thread
    SOURCES regress_audio_thread.c
    DEFINITIONS SDL_AUDIO_DRIVER_PRIVATE=1
    CASES
        playback_change_in_callback
        playback_postmix_change_in_callback
        device_channel_count
        recording_gain
        recording_shared_device
)
