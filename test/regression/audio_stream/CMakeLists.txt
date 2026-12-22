add_sdl_regression_test(audio_stream
    SOURCES regress_audio_stream.c
    CASES
        close_device_while_destroying
)
