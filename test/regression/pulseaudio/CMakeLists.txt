if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_AUDIO)
    return()
endif()

# The driver is built against the fake libpulse in this directory, so this doesn't need PulseAudio.
add_sdl_regression_test(pulseaudio
    SOURCES regress_pulseaudio.c fakepulse.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        remove_source_with_index_of_sink
        close_suspended_sink
        close_suspended_source
        replugged_device_becomes_default
        unplugged_device_becomes_default
        overlapping_default_changes
        server_without_defaults
        server_info_error
        stream_fails_with_larger_buffer
        playback_uses_mainloop_lock
        mainloop_thread_cleans_up_tls
        failed_add_device_frees_handle
)
