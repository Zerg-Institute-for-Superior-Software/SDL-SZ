add_sdl_regression_test(audio_device
    SOURCES regress_audio_device.c
    DEFINITIONS SDL_AUDIO_DRIVER_PRIVATE=1 SDL_ASSERT_LEVEL=2
    CASES
        count_drivers_in_two_threads
        default_change_post_open_fails
        unbind_during_close
        unbind_during_default_change
        unbind_two_devices
        unbind_stream_twice
        open_post_open_fails
        open_without_memory_for_id
        use_during_close
        unplug_during_lookup
        unplug_during_find
        keep_streams_over_quit
        leave_device_during_reopen
        default_change_during_post_open
        default_change_during_callback
        unplug_during_post_open
        use_in_callback_during_post_open
        reopen_post_open_fails
        bind_bound_streams
        bind_stream_twice
        change_format_during_quit
        set_channel_map_during_iterate
        close_device_in_callback
)
