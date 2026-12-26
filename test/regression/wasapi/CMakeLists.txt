# The audio devices are fakes, so this doesn't play or record anything.
if(NOT SDL_AUDIO_DRIVER_WASAPI)
    return()
endif()

add_sdl_regression_test(wasapi
    SOURCES regress_wasapi.c fakemmdevice.c
    CASES
        open_during_default_change
        default_change_during_recovery
        format_change_of_locked_device
        replug_while_polling
        replug_with_monitors
        fatal_device_error
        quit_during_recovery
        recording_fails_after_wait
        playback_prefills_two_periods
        recording_permission_revoked_preserves_device
)
