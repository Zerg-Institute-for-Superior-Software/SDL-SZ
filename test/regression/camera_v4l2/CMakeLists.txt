# The kernel is replaced by a fake one in this test, only its headers are needed.
if(NOT SDL_CAMERA_DRIVER_V4L2)
    return()
endif()

add_sdl_regression_test(camera_v4l2
    SOURCES regress_camera_v4l2.c
    CASES
        capture
        capture_large_descriptor
        capture_padded
        capture_padded_read
        capture_padded_userptr
        capture_read_without_size
        capture_mjpg_read
        replug_while_open
        replug_while_open_same_path
)
