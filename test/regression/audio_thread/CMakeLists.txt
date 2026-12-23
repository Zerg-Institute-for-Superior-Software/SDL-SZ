add_sdl_regression_test(audio_thread
    SOURCES regress_audio_thread.c
    DEFINITIONS SDL_AUDIO_DRIVER_PRIVATE=1
    CASES
        playback_change_in_callback
        playback_unbind_own_stream
        playback_format_change_in_callback
        playback_postmix_change_in_callback
        playback_channel_map
        playback_channel_map_new_hardware
        device_channel_count
        format_change_while_opening
        recording_gain
        recording_change_in_callback
        recording_unbind_own_stream
        stream_moves_to_older_device
        recording_shared_device
        recording_channel_map
)
