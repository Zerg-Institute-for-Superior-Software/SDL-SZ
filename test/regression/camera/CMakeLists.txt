if(NOT SDL_CAMERA)
    return()
endif()

add_sdl_regression_test(camera
    SOURCES regress_camera.c
    CASES
        failed_open_before_backend
        failed_open_in_backend
        failed_open_without_surfaces
        failed_open_without_thread
        failed_open_with_callback_thread
        close_during_callback
        close_waits_for_callback_thread
        open_during_close
        open_during_close_unplugged
        lookup_during_unplug
        lookup_before_removal
        lookup_and_release_before_removal
        unplug_reported_twice
        unplug_reported_during_quit
        unplugged_camera_is_not_listed
        unplug_during_quit
        properties_after_reopen
        blank_frames
        blank_frames_packed_yuv
        blank_frames_p010
        blank_frames_odd_size
        blank_frames_mjpg
        blank_frames_mjpg_converted
        blank_frames_without_framerate
)
