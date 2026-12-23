# Media Foundation is a fake, so this doesn't use the cameras of the machine.
if(NOT SDL_CAMERA_DRIVER_MEDIAFOUNDATION)
    return()
endif()

add_sdl_regression_test(camera_mediafoundation
    SOURCES regress_camera_mediafoundation.c
    CASES
        bottom_up_buffer
        bottom_up_2d_buffer
        bottom_up_2d_buffer_with_size
        top_down_buffer
        rgb_channel_order
        planar_2d_buffer
        unusable_camera
        samples_without_time
)
